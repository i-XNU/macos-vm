/*
 * Implements the main Mac machine initialization, model registration,
 * automatic board selection, device tree validation, memory layout,
 * NVRAM preparation, peripheral initialization and direct XNU kernel boot.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/*
 * Shared Mac machine initialization and kernel handoff. Board profiles
 * select the firmware layout and the devices visible to the guest.
 */

#include "qemu/osdep.h"
#include <zlib.h>
#include "exec/tb-flush.h"
#include "hw/arm/apple-silicon/a13.h"
#include "hw/arm/apple-silicon/boot.h"
#include "hw/arm/apple-silicon/mem.h"
#include "hw/arm/boot.h"
#include "hw/arm/machines-qom.h"
#include "hw/block/apple-silicon/ans.h"
#include "hw/char/apple_uart.h"
#include "hw/core/qdev-properties.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qemu/bswap.h"
#include "qemu/error-report.h"
#include "qemu/guest-random.h"
#include "qemu/module.h"
#include "qemu/units.h"
#include "qemu/uuid.h"
#include "system/address-spaces.h"
#include "system/block-backend-global-state.h"
#include "system/block-backend-io.h"
#include "system/memory_cached.h"
#include "system/reset.h"
#include "system/system.h"
#include "system/tcg.h"
#include "target/arm/arm-powerctl.h"
#include "target/arm/cpu-features.h"
#include "mac-devices.h"
#include "mac-machine.h"
#include "mac-sptm.h"

#define MAC_AMCC_BASE          0x200000000ULL
#define MAC_AMCC_PLANES        4
#define MAC_AMCC_PLANE_STRIDE  0x40000
#define MAC_AMCC_BOUNDS_OFFSET 0x680
#define MAC_IOA_BASE           0x201000000ULL
#define MAC_CPU_REGISTERS      0x210000000ULL
#define MAC_PAGE_SHIFT         14
#define MAC_PAGE_SIZE          (1U << MAC_PAGE_SHIFT)
#define MAC_ANS_CARVEOUT_SIZE  (18 * MiB)
/* The shared boot args helper selects revision 2 for build majors below 17. */
#define MAC_BOOT_ARGS_BUILD_VERSION (14U << 16)

enum {
    IOA_LOWER       = 0,
    IOA_UPPER       = 4,
    IOA_ENABLED     = 8,
    IOA_MASTER_LOCK = 12,
};

OBJECT_DECLARE_TYPE(MacMachineState, MacMachineClass, MAC_MACHINE)

struct MacMachineClass {
    MachineClass    parent_class;
    /* Chip name machines resolve the concrete SoC from the device tree. */
    const MacBoard* board;
};

struct MacMachineState {
    MachineState    parent_obj;
    const MacBoard* board;
    AppleDTNode*    tree;
    ARMCPU*         cpu;
    AppleA13Cluster cluster;
    MacCPURegisters cpu_registers;
    MacSPTM         sptm;
    Notifier        init_done;
    uint32_t        board_id;
    char*           trustcache_filename;
    /*
     * The drive ID names a QEMU block backend. Keep the ANS device
     * so the machine can start its I/O processor after a cold reset.
     */
    char*           internal_drive;
    SysBusDevice*   internal_ans;
    /* The UUID selects a volume. The name selects a snapshot on it. */
    char*           root_volume_uuid;
    char*           system_root_hash;
    char*           root_snapshot;
    bool            development_ramdisk;
};

hwaddr mac_mmio_address(const char* device,
                        hwaddr      io_base,
                        hwaddr      offset,
                        hwaddr      size) {
    if (!size                         ||
        offset > UINT64_MAX - io_base ||
        size   > UINT64_MAX - io_base - offset) {
        error_report("Invalid Mac %s register range (base 0x%" PRIx64
                     ", offset 0x%" PRIx64 ", size 0x%" PRIx64 ")",
                     device, io_base, offset, size);
        exit(1);
    }

    return io_base + offset;
}

AppleDTNode* mac_dt_node(AppleDTNode* tree, const char* path) {
    AppleDTNode* node = apple_dt_get_node(tree, path);

    if (!node) {
        error_report("Missing Mac device tree node '%s'", path);
        exit(1);
    }

    return node;
}

AppleDTProp* mac_dt_property(AppleDTNode* node,
                             const char*  name,
                             size_t       minimum_size) {
    AppleDTProp* prop = apple_dt_get_prop(node, name);

    if (!prop || prop->len < minimum_size) {
        error_report("Mac device tree property '%s' needs at least %zu bytes,"
                     " got %u", name, minimum_size, prop ? prop->len : 0);
        exit(1);
    }

    return prop;
}

void mac_dt_set_range(AppleDTNode* node,
                      const char*  name,
                      uint64_t     address,
                      uint64_t     size) {
    uint64_t cells[] = { cpu_to_le64(address), cpu_to_le64(size) };

    apple_dt_set_prop(node, name, sizeof(cells), cells);
}

uint32_t mac_dt_finalise(AppleDTNode* tree) {
    uint64_t size = apple_dt_finalise(tree);

    /* The boot arguments hold a 32-bit length, including any page padding. */
    if (size > QEMU_ALIGN_DOWN(UINT32_MAX, MAC_PAGE_SIZE)) {
        error_report("Mac device tree is too large for the boot arguments");
        exit(1);
    }

    return size;
}

typedef struct MacModel {
    const char*     model;
    const char*     target;
    const char*     chip;
    uint32_t        board_id;
    const MacBoard* board;
} MacModel;

/*
 * Stock device trees leave /chosen/board-id zero. Use the root model to
 * distinguish boards, including the two M3 Max SoCs with identical IDs.
 */
static const MacModel mac_models[] = {
    { "Macmini9,1",     "J274",  "m1",      0x22, &mac_t8103_board },
    { "MacBookPro17,1", "J293",  "m1",      0x24, &mac_t8103_board },
    { "MacBookAir10,1", "J313",  "m1",      0x26, &mac_t8103_board },
    { "MacBookPro18,3", "J314s", "m1pro",   0x08, &mac_t6000_board },
    { "MacBookPro18,1", "J316s", "m1pro",   0x0a, &mac_t6000_board },
    { "MacBookPro18,4", "J314c", "m1max",   0x08, &mac_t6001_board },
    { "MacBookPro18,2", "J316c", "m1max",   0x0a, &mac_t6001_board },
    { "Mac13,1",        "J375c", "m1max",   0x04, &mac_t6001_board },
    { "Mac13,2",        "J375d", "m1ultra", 0x0c, &mac_t6002_board },
    { "Mac14,2",        "J413",  "m2",      0x28, &mac_t8112_board },
    { "Mac14,7",        "J493",  "m2",      0x2a, &mac_t8112_board },
    { "Mac14,3",        "J473",  "m2",      0x24, &mac_t8112_board },
    { "Mac14,9",        "J414s", "m2pro",   0x04, &mac_t6020_board },
    { "Mac14,10",       "J416s", "m2pro",   0x06, &mac_t6020_board },
    { "Mac14,12",       "J474s", "m2pro",   0x02, &mac_t6020_board },
    { "Mac14,5",        "J414c", "m2max",   0x04, &mac_t6021_board },
    { "Mac14,6",        "J416c", "m2max",   0x06, &mac_t6021_board },
    { "Mac14,13",       "J475c", "m2max",   0x0a, &mac_t6021_board },
    { "Mac14,14",       "J475d", "m2ultra", 0x0a, &mac_t6022_board },
    { "Mac15,3",        "J504",  "m3",      0x22, &mac_t8122_board },
    { "Mac15,12",       "J613",  "m3",      0x30, &mac_t8122_board },
    { "Mac15,13",       "J615",  "m3",      0x32, &mac_t8122_board },
    { "Mac15,6",        "J514s", "m3pro",   0x04, &mac_t6030_board },
    { "Mac15,7",        "J516s", "m3pro",   0x06, &mac_t6030_board },
    { "Mac15,8",        "J514c", "m3max",   0x44, &mac_t6031_board },
    { "Mac15,9",        "J516c", "m3max",   0x46, &mac_t6031_board },
    { "Mac15,10",       "J514m", "m3max",   0x44, &mac_t6034_board },
    { "Mac15,11",       "J516m", "m3max",   0x46, &mac_t6034_board },
    { "Mac15,14",       "J575d", "m3ultra", 0x44, &mac_t6032_board },
    { "Mac16,10",       "J773g", "m4",      0x2a, &mac_t8132_board },
    { "Mac16,1",        "J604",  "m4",      0x22, &mac_t8132_board },
    { "Mac16,12",       "J713",  "m4",      0x2c, &mac_t8132_board },
    { "Mac16,13",       "J715",  "m4",      0x2e, &mac_t8132_board },
    { "Mac16,11",       "J773s", "m4pro",   0x02, &mac_t6040_board },
    { "Mac16,8",        "J614s", "m4pro",   0x04, &mac_t6040_board },
    { "Mac16,7",        "J616s", "m4pro",   0x06, &mac_t6040_board },
    { "Mac16,6",        "J614c", "m4max",   0x04, &mac_t6041_board },
    { "Mac16,5",        "J616c", "m4max",   0x06, &mac_t6041_board },
    { "Mac16,9",        "J575c", "m4max",   0x02, &mac_t6041_board },
    { "Mac17,2",        "J704",  "m5",      0x22, &mac_t8142_board },
    { "Mac17,3",        "J813",  "m5",      0x24, &mac_t8142_board },
    { "Mac17,4",        "J815",  "m5",      0x26, &mac_t8142_board },
    { "Mac17,16",       "J873s", "m5pro",   0x02, &mac_t6050_board },
    { "Mac17,9",        "J714s", "m5pro",   0x08, &mac_t6050_board },
    { "Mac17,8",        "J716s", "m5pro",   0x0c, &mac_t6050_board },
    { "Mac17,14",       "J775c", "m5max",   0x10, &mac_t6050_board },
    { "Mac17,7",        "J714c", "m5max",   0x0a, &mac_t6050_board },
    { "Mac17,6",        "J716c", "m5max",   0x0e, &mac_t6050_board },
    { "Mac17,15",       "J775d", "m5ultra", 0x12, &mac_t6050_board },
};

static void mac_check_identity(AppleDTNode* tree, const MacModel* model) {
    const char* subtype;

    const MacBoard* board = model->board;

    AppleDTNode* io     = mac_dt_node(tree, "arm-io");
    const char*  layout = apple_dt_get_prop_str(io,   "compatible",  &error_fatal);
    const char*  target = apple_dt_get_prop_str(tree, "target-type", &error_fatal);

    /* The first string in the root compatible list is the board code. */
    const char* code = apple_dt_get_prop_str(tree, "compatible", &error_fatal);

    g_autofree char* expected = g_strconcat(model->target, "AP", NULL);

    AppleDTNode* chosen   = mac_dt_node(tree, "chosen");
    uint32_t     chip_id  = apple_dt_get_prop_u32_or(chosen, "chip-id", 0,
                                                     &error_fatal);
    uint32_t     board_id = apple_dt_get_prop_u32_or(chosen, "board-id", 0,
                                                     &error_fatal);

    /* A populated /chosen must agree with the model before we rewrite it. */
    if ((chip_id  &&
         chip_id  != board->chip_id) ||
        (board_id && board_id != model->board_id)) {
        error_report("Conflicting /chosen IDs for %s (chip-id=0x%x, "
                     "board-id=0x%x, expected 0x%x and 0x%x)",
                     model->model, chip_id, board_id, board->chip_id,
                     model->board_id);
        exit(1);
    }

    if (!g_str_equal(layout, board->io_compatible)) {
        error_report("%s requires %s, got %s", model->model,
                     board->io_compatible, layout);
        exit(1);
    }

    /* Older trees can omit `target-sub-type` or leave off the AP suffix. */
    if (board->sptm_version || board == &mac_t6032_board)
        subtype = apple_dt_get_prop_str(tree, "target-sub-type", &error_fatal);
    else {
        subtype = apple_dt_get_prop_str_or(tree, "target-sub-type", NULL,
                                           &error_fatal);
        if (!subtype || g_str_equal(subtype, model->target))
            subtype = expected;
    }

    if (!g_str_equal(target,  model->target) ||
        !g_str_equal(code,    expected)      ||
        !g_str_equal(subtype, expected)) {
        error_report("Inconsistent device tree board for %s (expected %s)",
                     model->model, expected);
        exit(1);
    }
}

/* A legacy -M t... fixes the SoC. A chip name leaves the SoC to the tree. */
static const MacModel* mac_select_model(MachineState*   machine,
                                        const MacBoard* requested) {
    const char*      id;

    MacMachineState* s    = MAC_MACHINE(machine);
    const char*      name = MACHINE_GET_CLASS(machine)->name;

    if (!machine->kernel_filename || !machine->dtb) {
        error_report("Mac direct boot requires -kernel and -dtb");
        exit(1);
    }

    s->tree = apple_boot_load_dt_file(machine->dtb);
    if (!s->tree) {
        error_report("Cannot read Mac device tree");
        exit(1);
    }

    id = apple_dt_get_prop_str(s->tree, "model", &error_fatal);
    for (size_t i = 0; i < ARRAY_SIZE(mac_models); ++i) {
        const MacModel* model = &mac_models[i];

        if (!g_str_equal(id, model->model))
            continue;

        if (requested ? requested != model->board :
                        !g_str_equal(name, model->chip)) {
            error_report("-M %s does not match device tree model %s. "
                         "Use -M %s or -M %s,board-id=0x%02x.",
                         name, id, model->chip, model->board->platform,
                         model->board_id);
            exit(1);
        }

        if (s->board_id && s->board_id != model->board_id) {
            error_report("%s requires board-id=0x%02x, got 0x%02x. Use -M %s.",
                         id, model->board_id, s->board_id, model->chip);
            exit(1);
        }

        mac_check_identity(s->tree, model);
        return model;
    }

    error_report("Unsupported Mac device tree model '%s' for -M %s", id, name);
    exit(1);
}

static void mac_boot_write(hwaddr      addr,
                           const void* buf,
                           hwaddr      size,
                           const char* what) {
    if (address_space_write(&address_space_memory,
                            addr,
                            MEMTXATTRS_UNSPECIFIED,
                            buf,
                            size) != MEMTX_OK) {
        error_report("Cannot write Mac %s at 0x%" HWADDR_PRIx, what, addr);
        exit(1);
    }
}

static void mac_amcc_init(MacMachineState* s, hwaddr lower, hwaddr upper) {
    AppleDTNode* amcc = mac_dt_node(s->tree, "chosen/lock-regs/amcc");
    AppleDTNode* ctrr = mac_dt_node(amcc,    "amcc-ctrr-a");
    /* Boot firmware describes the inclusive protected range in DRAM pages. */
    uint32_t values[] = {
        cpu_to_le32(lower >> MAC_PAGE_SHIFT),
        cpu_to_le32(upper >> MAC_PAGE_SHIFT),
        cpu_to_le32(1),
        cpu_to_le32(1),
    };

    /* Point the guest at the synthetic register window and its plane layout. */
    apple_dt_set_prop_u64(amcc, "aperture-phys-addr",      MAC_AMCC_BASE);
    apple_dt_set_prop_u32(amcc, "aperture-count",          1);
    apple_dt_set_prop_u32(amcc, "aperture-size",           MiB);
    apple_dt_set_prop_u32(amcc, "plane-count",             MAC_AMCC_PLANES);
    apple_dt_set_prop_u32(amcc, "plane-stride",            MAC_AMCC_PLANE_STRIDE);
    apple_dt_set_prop_u32(amcc, "cache-status-reg-offset", 0x600);
    apple_dt_set_prop_u32(amcc, "cache-status-reg-mask",   0x1f);
    apple_dt_set_prop_u32(amcc, "cache-status-reg-value",  0);
    apple_dt_set_prop_u32(amcc, "broadcast-reg-offset",    0x100c0);
    apple_dt_set_prop_u32(amcc, "broadcast-reg-value",     1);
    apple_dt_set_prop_u32(ctrr, "page-size-shift",         MAC_PAGE_SHIFT);
    apple_dt_set_prop_u32(ctrr, "lower-limit-reg-offset",  MAC_AMCC_BOUNDS_OFFSET);
    apple_dt_set_prop_u32(ctrr, "lower-limit-reg-mask",    UINT32_MAX);
    apple_dt_set_prop_u32(ctrr, "upper-limit-reg-offset",  MAC_AMCC_BOUNDS_OFFSET + 4);
    apple_dt_set_prop_u32(ctrr, "upper-limit-reg-mask",    UINT32_MAX);
    apple_dt_set_prop_u32(ctrr, "enable-reg-offset",       MAC_AMCC_BOUNDS_OFFSET + 8);
    apple_dt_set_prop_u32(ctrr, "enable-reg-mask",         1);
    apple_dt_set_prop_u32(ctrr, "enable-reg-value",        1);
    apple_dt_set_prop_u32(ctrr, "lock-reg-offset",         MAC_AMCC_BOUNDS_OFFSET + 12);
    apple_dt_set_prop_u32(ctrr, "lock-reg-mask",           1);
    apple_dt_set_prop_u32(ctrr, "lock-reg-value",          1);

    /* The guest checks the same protection state on each plane. */
    for (unsigned plane = 0; plane < MAC_AMCC_PLANES; ++plane) {
        hwaddr addr = MAC_AMCC_BASE + MAC_AMCC_BOUNDS_OFFSET +
                      plane * MAC_AMCC_PLANE_STRIDE;

        mac_boot_write(addr, values, sizeof(values), "AMCC bounds");
    }
}

static void mac_ioa_init(MacMachineState* s, hwaddr lower, hwaddr upper) {
    uint8_t* data;

    AppleDTNode*  ioa       = mac_dt_node(s->tree, "chosen/lock-regs/ioa");
    AppleDTNode*  ctrr      = mac_dt_node(ioa, "ioa-ctrr-a");
    MemoryRegion* registers = g_new(MemoryRegion, 1);
    /* The board profile selects absolute or DRAM relative page numbers. */
    hwaddr   bounds_base = s->board->ioa_physical_bounds ? s->board->dram_base : 0;

    /*
     * Expose the same bounds as AMCC through a read-only IOA aperture.
     * Use the page numbering selected by the board profile.
     */
    memory_region_init_rom(registers,
                           NULL,
                           "mac.ioa-lock",
                           MAC_PAGE_SIZE,
                           &error_fatal);
    data = memory_region_get_ram_ptr(registers);
    stl_le_p(data + IOA_LOWER, (bounds_base + lower) >> MAC_PAGE_SHIFT);
    stl_le_p(data + IOA_UPPER, (bounds_base + upper) >> MAC_PAGE_SHIFT);
    stl_le_p(data + IOA_ENABLED,     1);
    stl_le_p(data + IOA_MASTER_LOCK, 1);
    memory_region_add_subregion(get_system_memory(), MAC_IOA_BASE, registers);

    apple_dt_set_prop_u64(ioa,  "aperture-phys-addr",     MAC_IOA_BASE);
    apple_dt_set_prop_u32(ioa,  "aperture-count",         1);
    apple_dt_set_prop_u32(ioa,  "aperture-size",          MAC_PAGE_SIZE);
    apple_dt_set_prop_u32(ioa,  "plane-count",            1);
    apple_dt_set_prop_u32(ioa,  "master-lock-reg-offset", IOA_MASTER_LOCK);
    apple_dt_set_prop_u32(ioa,  "master-lock-reg-mask",   1);
    apple_dt_set_prop_u32(ioa,  "master-lock-reg-value",  1);
    apple_dt_set_prop_u32(ctrr, "page-size-shift",        MAC_PAGE_SHIFT);
    apple_dt_set_prop_u32(ctrr, "lower-limit-reg-offset", IOA_LOWER);
    apple_dt_set_prop_u32(ctrr, "lower-limit-reg-mask",   UINT32_MAX);
    apple_dt_set_prop_u32(ctrr, "upper-limit-reg-offset", IOA_UPPER);
    apple_dt_set_prop_u32(ctrr, "upper-limit-reg-mask",   UINT32_MAX);
    apple_dt_set_prop_u32(ctrr, "enable-reg-offset",      IOA_ENABLED);
    apple_dt_set_prop_u32(ctrr, "enable-reg-mask",        1);
    apple_dt_set_prop_u32(ctrr, "enable-reg-value",       1);
}

enum {
    MAC_CHRP_BLOCK_SIZE      = 16,
    MAC_NVRAM_BANK_HEADER    = 2 * MAC_CHRP_BLOCK_SIZE,
    MAC_NVRAM_CHECKSUM       = MAC_CHRP_BLOCK_SIZE,
    MAC_NVRAM_CHECKSUM_START = MAC_NVRAM_CHECKSUM + sizeof(uint32_t),
};

static void mac_chrp_header(uint8_t*    header,
                            uint8_t     signature,
                            uint16_t    blocks,
                            const char* name) {
    unsigned sum = signature;

    header[0] = signature;

    stw_le_p(header         + 2, blocks);
    g_strlcpy((char*)header + 4, name, 12);

    /* The CHRP checksum skips its own byte and folds each carry into the sum. */
    for (unsigned i = 2; i < MAC_CHRP_BLOCK_SIZE; i++)
        sum += header[i];
    while (sum > UINT8_MAX)
        sum = (sum & UINT8_MAX) + (sum >> 8);

    header[1] = sum;
}

static void mac_nvram_init(AppleDTNode* chosen, bool banked) {
    uint8_t  image[8 * KiB] = { 0 };
    unsigned common         = banked ? MAC_NVRAM_BANK_HEADER : 0;

    mac_chrp_header(image + common,
                    0x70,
                    (sizeof(image) - common) / MAC_CHRP_BLOCK_SIZE,
                    "common");
    if (banked) {
        mac_chrp_header(image, 0x5a, common / MAC_CHRP_BLOCK_SIZE, "nvram");
        /* Adler-32 covers the bank bytes following the checksum field. */
        stl_le_p(image + MAC_NVRAM_CHECKSUM,
                 adler32(1,
                         image + MAC_NVRAM_CHECKSUM_START,
                         sizeof(image) - MAC_NVRAM_CHECKSUM_START));
        apple_dt_set_prop_u32(chosen, "nvram-bank-count", 1);
    }
    apple_dt_set_prop_u32(chosen, "nvram-total-size", sizeof(image));
    apple_dt_set_prop_u32(chosen, "nvram-bank-size",  sizeof(image));
    apple_dt_set_prop(chosen,     "nvram-proxy-data", sizeof(image), image);
}

static void mac_boot_nonce_init(AppleDTNode* chosen) {
    uint8_t      digest[48];

    AppleDTProp* nonce    = mac_dt_property(chosen, "boot-nonce", sizeof(uint64_t));
    AppleDTNode* manifest = mac_dt_node(chosen,     "manifest-properties");
    gsize        length   = sizeof(digest);

    g_autoptr(GChecksum) checksum = g_checksum_new(G_CHECKSUM_SHA384);

    /* Store the SHA-384 digest of /chosen/boot-nonce in BNCH. */
    qemu_guest_getrandom_nofail(nonce->data, nonce->len);
    g_checksum_update(checksum, nonce->data, nonce->len);
    g_checksum_get_digest(checksum, digest, &length);
    apple_dt_set_prop(manifest, "BNCH", length, digest);
}

/* Match the SystemVolume payload to the release used by each board. */
static const char* mac_system_volume_digest(const MacMachineState* s) {
    /*
     * Each digest covers the complete .root_hash file from one IPSW.
     * A single chip can ship in Macs that use different builds, so the
     * board ID also matters when selecting the expected file.
     */
    static const char big_sur_sha384[]         =
        "edc4fa8052afe0c68cd5dc8b1d7312f58f8de5c8429333dd"
        "3740a19005c0447aeb2a7b6c49f91dfa159ccc1f19ea9f6a";
    static const char monterey_12_0_1_sha384[] =
        "6db616f437cb57ca098f5b7a6c01dc2f3ddc01b01032519f"
        "0adfd936f6c37744f106a124a71bde18b46e9fa61cfd2cac";
    static const char monterey_12_3_sha384[]   =
        "d28c69665e52246158090b84b70ef3a143a89d0e46005b7a"
        "c19c681bd2d69dd6194cec7e76b4300b753ea5ecbac2fd8e";
    static const char monterey_12_4_sha384[]   =
        "7d3fb0b7cb44d0a988847d4714dadc62dcbdd1b6e0b953fa"
        "d7f14f81c469a2a380670d945298a4de0bbf7b84be0c849c";
    static const char ventura_13_2_sha384[]    =
        "e319f30b08e01f265d98507483c00c15f1b4835d98fbfb65"
        "54b86eef54046fd36bb8b4fd57795d3c37d548a42b75d7ec";

    if (s->board->chip_id == 0x6020)
        return ventura_13_2_sha384;
    /* J473 uses Ventura. J413 and J493 share the Monterey System volume. */
    if (s->board->chip_id  == 0x8112)
        return s->board_id == 0x24 ? ventura_13_2_sha384 : monterey_12_4_sha384;
    /* The M1 Max and M1 Ultra Mac Studios share the 12.3 System volume. */
    if (s->board->chip_id  == 0x6002 ||
        (s->board->chip_id == 0x6001 && s->board_id == 0x04))
        return monterey_12_3_sha384;
    if (s->board->cpu_profile == MAC_CPU_T600X)
        return monterey_12_0_1_sha384;

    return big_sur_sha384;
}

/*
 * Recreate the data iBoot would leave under /chosen. QEMU checks the
 * input file here. The guest uses its payload to verify the contents
 * of the named APFS snapshot when mounting the System volume.
 */
static void mac_boot_system_snapshot(MacMachineState* s,
                                     AppleDTNode*     chosen) {
    /* Each release IM4P wraps a 208-byte SystemVolume isys payload. */
    enum {
        HEADER_SIZE = 21,
        BLOB_SIZE   = 208,
    };

    uint8_t      file_data[HEADER_SIZE + BLOB_SIZE + 1];
    AppleDTNode* hashes;
    FILE*        file;
    size_t       size;

    g_autofree char* digest = NULL;

    file = fopen(s->system_root_hash, "rb");
    if (!file)
        error_setg_errno(&error_fatal, errno,
                         "Cannot open SystemVolume root hash");

    /* Read one extra byte so a valid prefix with trailing data fails. */
    size = fread(file_data, 1, sizeof(file_data), file);
    if (ferror(file))
        error_setg_errno(&error_fatal, errno,
                         "Cannot read SystemVolume root hash");
    fclose(file);

    digest = g_compute_checksum_for_data(G_CHECKSUM_SHA384, file_data, size);
    if (size != HEADER_SIZE + BLOB_SIZE ||
        !g_str_equal(digest, mac_system_volume_digest(s)))
        error_setg(&error_fatal,
                   "Expected the original SystemVolume root hash "
                   "for this board");

    /* Forward the verified iBoot data. APFS checks it against the snapshot. */
    hashes = apple_dt_get_node(chosen, "secure-boot-hashes");
    if (!hashes)
        hashes = apple_dt_node_new(chosen, "secure-boot-hashes");

    apple_dt_set_prop(hashes,
                      "system-volume-auth-blob",
                      BLOB_SIZE,
                      file_data + HEADER_SIZE);
    apple_dt_set_prop_str(chosen, "root-snapshot-name", s->root_snapshot);
}


static void mac_boot_metadata(MacMachineState* s, AppleDTNode* chosen) {
    MachineState* machine = MACHINE(s);
    AppleDTProp*  seed    = apple_dt_get_prop(chosen, "random-seed");

    /* The boot tree reflects the emulator's memory map and board identity. */
    apple_dt_set_prop_null(s->tree, "no-suspend");
    /*
     * These emulated Macs have no RTC. Add an empty /rtc node alongside
     * `no-rtc` so XNU can finish calendar discovery without a provider.
     * The node has no MMIO registers or interrupt lines.
     */
    apple_dt_set_prop_null(s->tree, "no-rtc");
    apple_dt_node_new(s->tree,      "rtc");

    if (s->development_ramdisk) {
        apple_dt_del_prop_named(s->tree, "secure-root-prefix");
        info_report("Development RAM-disk boot uses a generic root policy");
    }

    /*
     * Recovery can prepare an attached disk while booting from md0.
     * Publish boot-uuid only when the caller selects a disk root.
     */
    if (s->root_volume_uuid) {
        AppleDTProp* preboot = apple_dt_get_prop(chosen, "apfs-preboot-uuid");

        /* Remove restore placeholders but keep a populated Preboot UUID. */
        apple_dt_del_prop_named(chosen, "root-matching");
        if (preboot && (!preboot->len || !*(const uint8_t*)preboot->data))
            apple_dt_del_prop_named(chosen, "apfs-preboot-uuid");

        apple_dt_set_prop_str(chosen, "boot-uuid", s->root_volume_uuid);
        if (s->system_root_hash)
            mac_boot_system_snapshot(s, chosen);
    }

    apple_dt_set_prop_u32(s->tree, "clock-frequency", 24000000);
    apple_dt_set_prop_str(s->tree, "platform-name",   s->board->platform);
    mac_dt_set_range(mac_dt_node(s->tree, "memory"),
                     "reg",
                     s->board->dram_base,
                     machine->ram_size);
    apple_dt_set_prop_u32(chosen, "chip-id",  s->board->chip_id);
    apple_dt_set_prop_u32(chosen, "board-id", s->board_id);
    apple_dt_set_prop_u32(chosen, "chip-epoch",                     1);
    apple_dt_set_prop_u32(chosen, "security-domain",                1);
    apple_dt_set_prop_u32(chosen, "effective-production-status-ap", 1);
    apple_dt_set_prop_u32(chosen, "effective-security-mode-ap",     1);
    apple_dt_set_prop_u32(chosen, "certificate-production-status",  1);
    apple_dt_set_prop_u32(chosen, "certificate-security-mode",      1);
    /* Keep a stable synthetic chip identity across boots. */
    apple_dt_set_prop_u64(chosen, "unique-chip-id", 0x1122334455667788ULL);
    apple_dt_set_prop_str(chosen, "firmware-version", s->board->firmware_version);
    apple_dt_set_prop_u64(chosen, "dram-base",        s->board->dram_base);
    apple_dt_set_prop_u64(chosen, "dram-size",        machine->ram_size);

    if (seed)
        qemu_guest_getrandom_nofail(seed->data, seed->len);
    if (s->board->boot_nonce_hash)
        mac_boot_nonce_init(chosen);
}

/*
 * Stock Mac restore disks are often plain filesystem images inside a
 * four-field IM4P. Stream this layout and unwrapped raw disks directly.
 * Leave compression, optional fields and other encodings to the shared loader.
 */
static hwaddr mac_plain_disk_size(FILE* disk, const char* filename) {
    static const uint8_t fields[] = {
        0x16, 4, 'I', 'M', '4', 'P', /* IA5String magic */
        0x16, 4, 'r', 'd', 's', 'k', /* IA5String type */
        0x16, 1, '0',                /* IA5String description */
        0x04, 0x84,                  /* OCTET STRING, four length bytes */
    };
    /* SEQUENCE tag and length, fixed fields, then the payload length. */
    uint8_t     header[6 + sizeof(fields) + 4];
    uint8_t     prefix[8];
    struct stat st;
    int         first;
    hwaddr      size;

    if (fstat(fileno(disk), &st) < 0) {
        error_report("Cannot stat Mac RAM disk '%s': %s", filename,
                     strerror(errno));
        exit(1);
    }

    if (!S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > UINT32_MAX) {
        error_report("Invalid Mac RAM disk file or size in '%s'", filename);
        exit(1);
    }

    /* A DER sequence always starts with 0x30. Keep raw disks on this fd. */
    first = fgetc(disk);

    if (first == EOF || ungetc(first, disk) == EOF) {
        error_report("Cannot read Mac RAM disk '%s'", filename);
        exit(1);
    }

    if (first != 0x30)
        return st.st_size;
    if (st.st_size < (off_t)sizeof(header) || st.st_size > INT_MAX)
        return 0;

    if (fread(header, 1, sizeof(header), disk) != sizeof(header)) {
        error_report("Cannot read Mac RAM disk header in '%s'", filename);
        exit(1);
    }

    if (header[1] != 0x84 || memcmp(header + 6, fields, sizeof(fields)))
        return 0;

    /* Both lengths are big-endian. Extra DER fields need the full decoder. */
    size = ldl_be_p(header + sizeof(header) - 4);

    if (ldl_be_p(header + 2) != st.st_size - 6 ||
        size > st.st_size - sizeof(header)     ||
        size < sizeof(prefix)) {
        error_report("Invalid Mac RAM disk lengths in '%s'", filename);
        exit(1);
    }

    if (size != st.st_size - sizeof(header))
        return 0;
    if (fread(prefix, 1, sizeof(prefix), disk) != sizeof(prefix) ||
        fseek(disk, sizeof(header), SEEK_SET)) {
        error_report("Cannot read Mac RAM disk payload in '%s'", filename);
        exit(1);
    }

    /* Match the LZFSE and LZSS signatures used by the shared loader. */
    if (!memcmp(prefix, "bvx", 3) || !memcmp(prefix, "complzss", 8))
        return 0;
    return size;
}

bool mac_read_ram(FILE* stream, hwaddr pa, size_t size) {
    MemoryRegionCache ram = { 0 };
    size_t            count;
    int64_t           mapped;

    if (!size || size > INT64_MAX || size > UINT64_MAX - pa)
        return false;

    /* Pin the complete destination before the first write. */
    mapped = address_space_cache_init(&ram,
                                      &address_space_memory,
                                      pa,
                                      size,
                                      true);
    if (mapped != (int64_t)size || !ram.ptr) {
        address_space_cache_destroy(&ram);
        return false;
    }

    count = fread(ram.ptr, 1, size, stream);
    /* Include partial reads in dirty tracking before releasing the mapping. */
    if (count)
        address_space_cache_invalidate(&ram, 0, count);

    address_space_cache_destroy(&ram);

    return count == size && !ferror(stream);
}

hwaddr mac_load_ramdisk(const char* filename, hwaddr pa, hwaddr end) {
    FILE*  disk = fopen(filename, "rb");
    hwaddr size;

    if (!disk) {
        error_report("Cannot open Mac RAM disk '%s': %s", filename,
                     strerror(errno));
        exit(1);
    }

    size = mac_plain_disk_size(disk, filename);
    if (!size) {
        fclose(disk);
        return apple_boot_load_ramdisk_direct(filename, &address_space_memory,
                                              pa, end);
    }

    if (pa >= end || size > QEMU_ALIGN_DOWN(end - pa, MAC_PAGE_SIZE)) {
        error_report("Mac RAM disk '%s' exceeds guest RAM", filename);
        exit(1);
    }

    if (!mac_read_ram(disk, pa, size) || fgetc(disk) != EOF || ferror(disk)) {
        error_report("Mac RAM disk read failed or size changed in '%s'",
                     filename);
        exit(1);
    }

    fclose(disk);
    return size;
}

typedef struct MacBootEntry {
    hwaddr pc;
    hwaddr args;
} MacBootEntry;

static void mac_check_boot_cpu(CPUState* cs, run_on_cpu_data data) {
    const MacBootEntry* boot = data.host_ptr;
    ARMCPU*             cpu  = ARM_CPU(cs);

    if (cpu->power_state  != PSCI_ON  ||
        cpu->env.pc       != boot->pc ||
        cpu->env.xregs[0] != boot->args) {
        error_report("Unexpected Mac boot CPU state after power-on");
        exit(1);
    }
}

/* Return the first free page after the relocated kernel cache. */
static hwaddr mac_load_kernel(MacMachineState* s,
                              AppleDTNode*     map,
                              hwaddr           end,
                              vaddr*           virt_base,
                              hwaddr*          pc) {
    vaddr          low, high, ro_lower, ro_upper;
    hwaddr         lower, upper;

    MachineState*  machine = MACHINE(s);
    hwaddr         dram    = s->board->dram_base;
    MachoHeader64* kernel  = apple_boot_load_kernel(machine->kernel_filename,
                                                    NULL);

    if (!kernel) {
        error_report("Cannot read Mac kernel cache");
        exit(1);
    }

    apple_boot_get_kc_bounds(kernel, NULL, &low, &high, &ro_lower, &ro_upper);
    if (high <= low          ||
        ro_lower < low       ||
        ro_upper <= ro_lower ||
        ro_upper > high) {
        error_report("Invalid Mac kernel or read-only segment bounds");
        exit(1);
    }

    if (high - low > QEMU_ALIGN_DOWN(end - dram, MAC_PAGE_SIZE)) {
        error_report("Mac kernel exceeds guest RAM");
        exit(1);
    }

    /* Both controllers use inclusive page bounds in 32-bit registers. */
    lower = ro_lower - low;
    upper = ro_upper - low - 1;
    if ((upper >> MAC_PAGE_SHIFT) > UINT32_MAX ||
        (s->board->ioa_physical_bounds &&
            ((dram + upper) >> MAC_PAGE_SHIFT) > UINT32_MAX)) {
        error_report("Mac kernel exceeds the lock register address range");
        exit(1);
    }

    apple_boot_allocate_segment_records(map, kernel);
    *pc = apple_boot_load_macho(kernel, &address_space_memory, map, dram, 0);
    /* The header points inside the staging allocation, now copied to DRAM. */
    g_free(apple_boot_get_macho_buffer(kernel));
    if (*pc < dram || *pc - dram >= high - low || *pc % 4) {
        error_report("Invalid Mac kernel entry 0x%" HWADDR_PRIx, *pc);
        exit(1);
    }

    if (s->trustcache_filename) {
        uint64_t            size;
        g_autofree uint8_t* cache =
            apple_boot_load_trustcache_file(s->trustcache_filename, &size);

        if (!cache || !size || size > lower) {
            error_report("Mac trust cache exceeds its reserved space");
            exit(1);
        }

        /* Include the trust cache immediately below the read-only range. */
        lower -= size;
        mac_boot_write(dram + lower, cache, size, "trust cache");
        mac_dt_set_range(map, "TrustCache", dram + lower, size);
    }

    mac_amcc_init(s, lower, upper);
    if (s->board->ioa_lock_regs)
        mac_ioa_init(s, lower, upper);

    *virt_base = low;

    return dram + ROUND_UP_16K(high - low);
}

/* RTBuddy maps this firmware workspace before probing the ANS2 controller. */
static hwaddr mac_reserve_ans_memory(MacMachineState* s,
                                     AppleDTNode*     chosen) {
    CarveoutAllocator* ca;
    hwaddr             base;

    AppleDTNode*       nub  = mac_dt_node(s->tree, "arm-io/ans/iop-ans-nub");
    AppleDTNode*       map  = apple_dt_get_node(chosen, "carveout-memory-map");
    hwaddr             dram = s->board->dram_base;
    hwaddr             size = MACHINE(s)->ram_size;

    if (size <= MAC_ANS_CARVEOUT_SIZE + MiB + MAC_PAGE_SIZE) {
        error_report("Insufficient guest RAM for the ANS2 carveout");
        exit(1);
    }
    /*
     * Allocate down from the top of RAM. The ANS driver finds the region
     * through its device tree node. The allocator also records the range
     * in the carveout map when the firmware tree supplies one.
     */
    ca   = carveout_alloc_new(map, dram, size, MAC_PAGE_SIZE);
    base = carveout_alloc_mem(ca, MAC_ANS_CARVEOUT_SIZE);

    apple_dt_set_prop_u64(nub, "region-base", base);
    apple_dt_set_prop_u64(nub, "region-size", MAC_ANS_CARVEOUT_SIZE);

    /* Return the number of usable bytes below the reserved region. */
    return carveout_alloc_finalise(ca);
}


static void mac_boot(Notifier* notifier, void* data) {
    MacBootEntry        boot;
    vaddr               low;
    hwaddr              end, next, tree_addr, tree_size;

    MacMachineState* s       = container_of(notifier, MacMachineState, init_done);
    MachineState*    machine = MACHINE(s);
    AddressSpace*    as      = &address_space_memory;
    AppleDTNode*     chosen  = mac_dt_node(s->tree, "chosen");
    AppleDTNode*     map     = mac_dt_node(chosen,  "memory-map");
    AppleVideoArgs   video   = { 0 };
    hwaddr           dram    = s->board->dram_base;
    hwaddr           usable  = machine->ram_size;

    g_autofree uint8_t* blob = NULL;

    /* Update the handoff properties before either loader serializes the ADT. */
    apple_dt_unfinalise(s->tree);
    mac_boot_metadata(s, chosen);
    mac_nvram_init(chosen, s->board->banked_nvram);

    if (s->sptm.version) {
        mac_sptm_boot(machine,
                      &s->sptm,
                      s->cpu,
                      s->tree,
                      dram,
                      s->trustcache_filename);
        return;
    }

    /*
     * Keep both the kernel and any restore RAM disk below the workspace.
     * The boot arguments report this smaller usable size and still record
     * the full amount of physical RAM installed in the machine.
     */
    if (s->internal_ans)
        usable = mac_reserve_ans_memory(s, chosen);


    /* Keep 1 MiB free above the kernel and its boot data. */
    end  = dram + usable - MiB;
    next = mac_load_kernel(s, map, end, &low, &boot.pc);

    /* Reserve the `boot-args` page and tree before filling RAM with the
     * disk.
     */
    if (machine->initrd_filename)
        mac_dt_set_range(map, "RAMDisk", next, 0);

    tree_size = ROUND_UP_16K(mac_dt_finalise(s->tree));
    if (MAC_PAGE_SIZE + tree_size > end - next) {
        error_report("No space for the Mac boot arguments and device tree");
        exit(1);
    }

    if (machine->initrd_filename) {
        hwaddr limit = end - MAC_PAGE_SIZE - tree_size;
        hwaddr size  = mac_load_ramdisk(machine->initrd_filename, next, limit);

        apple_dt_unfinalise(s->tree);
        mac_dt_set_range(map, "RAMDisk", next, size);

        if (mac_dt_finalise(s->tree) > tree_size) {
            error_report("Mac device tree exceeds its reservation");
            exit(1);
        }
        next += ROUND_UP_16K(size);
    }

    boot.args = next;
    tree_addr = boot.args + MAC_PAGE_SIZE;
    next      = tree_addr + tree_size;
    if (next - dram > UINT64_MAX - low) {
        error_report("Mac boot data exceeds the kernel virtual address range");
        exit(1);
    }

    blob = g_malloc0(tree_size);
    apple_dt_serialise(s->tree, blob);
    mac_boot_write(tree_addr, blob, tree_size, "device tree");

    /* The ADT pointer in the boot arguments uses the initial kernel mapping. */
    apple_boot_setup_bootargs(MAC_BOOT_ARGS_BUILD_VERSION,
                              as,
                              boot.args,
                              low,
                              dram,
                              usable,
                              next,
                              low + tree_addr - dram, tree_size,
                              &video,
                              machine->kernel_cmdline,
                              machine->ram_size);
    cpu_reset(CPU(s->cpu));
    if (arm_set_cpu_on(s->cpu->mp_affinity, boot.pc, boot.args, 1, true)
          != QEMU_ARM_POWERCTL_RET_SUCCESS) {
        error_report("Cannot start Mac boot CPU");
        exit(1);
    }
    /*
     * Power on queues work on the vCPU. Wait on the same queue so a paused
     * start cannot expose reset registers or overwrite early debugger edits.
     */
    run_on_cpu(CPU(s->cpu), mac_check_boot_cpu, RUN_ON_CPU_HOST_PTR(&boot));

    info_report("%s kernel entry 0x%" PRIx64 ", boot args 0x%" PRIx64,
                s->board->platform, boot.pc, boot.args);
}

static void mac_keep_nodes(AppleDTNode*       parent,
                           const char* const* names,
                           const char* const* additional) {
    GList* next;

    for (GList* item = parent->children; item; item = next) {
        AppleDTNode* node = item->data;
        const char*  name = apple_dt_get_prop_str(node, "name", &error_fatal);

        /* Save the successor because deletion invalidates the current link. */
        next = item->next;
        if (!g_strv_contains(names, name) &&
            (!additional || !g_strv_contains(additional, name)))
            apple_dt_del_node(parent, node);
    }
}

static void mac_init_cpu(MacMachineState* s, uint16_t sptm_cpu_part) {
    static const char* const cpu_names[] = {
        "cpu0",
        NULL
    };

    AppleA13State* acpu;
    DeviceState*   fiq;
    uint16_t       part;
    AppleDTNode*   nodes = mac_dt_node(s->tree, "cpus");
    AppleDTNode*   node  = mac_dt_node(nodes,   "cpu0");

    /* Advertise one CPU and drop firmware callbacks for core management. */
    mac_keep_nodes(nodes, cpu_names, NULL);
    apple_dt_del_prop_named(node, "function-cpu_idle");
    apple_dt_del_prop_named(node, "function-enable_core");
    apple_dt_del_prop_named(node, "function-error_handler");

    if (s->sptm.version) {
        s->cpu = mac_sptm_create_cpu(MACHINE(s),
                                     &s->sptm,
                                     node,
                                     sptm_cpu_part,
                                     s->board->dram_base);
        return;
    }

    acpu   = mac_cpu_from_node(node, s->board->cpu_profile);
    s->cpu = &acpu->parent_obj;
    /* The first core's cluster determines the part number seen in MIDR. */
    part   = acpu->cluster_id ? s->board->performance_part
                              : s->board->efficiency_part;
    s->cpu->midr = FIELD_DP64(s->cpu->midr, MIDR_EL1, PARTNUM, part);
    object_initialize_child(OBJECT(s),
                            "cluster0",
                            &s->cluster,
                            TYPE_APPLE_A13_CLUSTER);
    qdev_prop_set_uint32(DEVICE(&s->cluster), "cluster-id", acpu->cluster_id);
    object_property_add_child(OBJECT(&s->cluster),
                              DEVICE(s->cpu)->id,
                              OBJECT(s->cpu));
    qdev_realize_and_unref(DEVICE(s->cpu), NULL, &error_fatal);

    /* Feed the physical timer into the Apple CPU's combined FIQ input. */
    fiq = DEVICE(object_resolve_path_component(OBJECT(s->cpu), "fiq-or"));
    qdev_connect_gpio_out(DEVICE(s->cpu), GTIMER_PHYS, qdev_get_gpio_in(fiq, 2));
    mac_cpu_registers_init(s->cpu, &s->cpu_registers, s->board->cpu_profile);
    qdev_realize(DEVICE(&s->cluster), NULL, &error_fatal);
}

/*
 * The internal-drive property connects a QEMU backend to ANS. Recovery
 * can then prepare that disk while running from an initrd. Adding
 * root-volume-uuid selects the disk as root and rules out an initrd.
 * A sealed boot also needs the snapshot name and root hash file.
 */
static BlockBackend* mac_internal_drive(MacMachineState* s) {
    MachineState* machine = MACHINE(s);
    BlockBackend* drive   = NULL;

    if (s->internal_drive) {
        if (!s->board->has_internal_ans)
            error_setg(&error_fatal,
                       "Internal ANS storage requires a supported Mac board");
        /* Look up the -drive ID. Its backend handles file or NBD I/O. */
        drive = blk_by_name(s->internal_drive);
        if (!drive || !blk_is_inserted(drive))
            error_setg(&error_fatal, "Cannot find internal drive '%s'",
                       s->internal_drive);
    }

    if (s->root_volume_uuid && (!drive || machine->initrd_filename))
        error_setg(&error_fatal,
                   "root-volume-uuid requires an internal disk "
                   "and no RAM disk");

    /* Check the pair here, before mac_boot_metadata() builds /chosen. */
    if ((s->system_root_hash || s->root_snapshot) &&
        (!s->system_root_hash         ||
         !s->root_snapshot            ||
         !s->root_volume_uuid         ||
         s->development_ramdisk       ||
         !s->board->has_internal_ans))
        error_setg(&error_fatal,
                   "system-root-hash and root-snapshot require a supported "
                   "Apple silicon APFS root");
    return drive;
}

void mac_machine_init(MachineState* machine, const MacBoard* board) {
    static const char* const root_nodes[] = {
        "chosen",
        "options",
        "cpus",
        "aliases",
        "memory",
        "arm-io",
        "defaults",
        "product",
        NULL
    };
    /* Keep the page state, GPU, and storage nodes for the SPTM handoff. */
    static const char* const sptm_nodes[] = {
        "sapt",
        "sgx",
        "ans",
        "sart-ans",
        NULL,
    };

    static const char* const storage_nodes[] = {
        "ans",
        "sart-ans",
        NULL,
    };

    const char* const* additional;
    BlockBackend*      drive;
    AppleDTNode*       soc;
    AppleDTNode*       uart;
    AppleDTNode*       defaults;
    AppleDTNode*       pmgr;
    AppleDTProp*       ranges;
    AppleDTProp*       uart_reg;
    hwaddr             io_base, uart_base;
    uint32_t           uart_irq;
    MacAICState*       aic;


    MacMachineState* s        = MAC_MACHINE(machine);
    const MacModel*  model    = mac_select_model(machine, board);
    uint32_t         board_id = model->board_id;

    /* Resolve the profile before choosing the AES path or the
     * interrupt layout.
     */
    board = model->board;
    MacBoardHardware hardware = {
        .aic_version   = board->aic_version,
        .aic_dies      = board->aic_dies,
        .sptm_cpu_part = board->efficiency_part,
    };

    /*
     * Recovery can attach a disk without changing its AES setup.
     * For an APFS root, M2 uses mac_init_aes() and M1 uses the legacy
     * DART path. Both need the aes and dart-sio nodes in the guest tree.
     */
    bool booting_disk = board->has_internal_ans && s->root_volume_uuid;
    bool has_aes      = board->has_aes                    ||
                        (board->aes_board_id              &&
                         board_id == board->aes_board_id) ||
                        (booting_disk && board->cpu_profile == MAC_CPU_M2);
    bool keep_aes     = has_aes || booting_disk;

    /* Keep AES and its IOMMU together when the board requires that path. */
    const char* const io_nodes[] = {
        "aic",
        "aic-timebase",
        "uart0",
        "pmgr",
        "sep",
        "wdt",
        keep_aes ? "dart-sio" : NULL,
        keep_aes ? "aes"      : NULL,
        NULL
    };

    s->board        = board;
    s->board_id     = board_id;
    s->sptm.version = board->sptm_version;
    drive           = mac_internal_drive(s);
    additional      = s->sptm.version ? sptm_nodes : NULL;

    if (machine->ram_size > UINT64_MAX - board->dram_base ||
        machine->ram_size <= MiB + MAC_PAGE_SIZE) {
        error_report("Invalid Mac RAM size 0x%" PRIx64, machine->ram_size);
        exit(1);
    }
    if (s->development_ramdisk && !machine->initrd_filename) {
        error_report("development-ramdisk requires an explicit RAM disk");
        exit(1);
    }
    if (s->sptm.version &&
        (!s->sptm.sptm           ||
         !s->sptm.txm            ||
         !s->trustcache_filename ||
         !machine->initrd_filename)) {
        error_report("Mac SPTM boot requires sptm, txm, trustcache and -initrd");
        exit(1);
    }
    if (board->hardware_for_chip)
        hardware = board->hardware_for_chip(model->chip);

    memory_region_add_subregion(get_system_memory(),
                                board->dram_base,
                                machine->ram);
    if (!s->sptm.version) {
        allocate_ram(get_system_memory(),
                     "mac.amcc-registers",
                     MAC_AMCC_BASE,
                     MiB,
                     0);
    }
    allocate_ram(get_system_memory(),
                 "mac.cpu-registers",
                 MAC_CPU_REGISTERS,
                 32 * MiB,
                 0);
    mac_init_cpu(s, hardware.sptm_cpu_part);

    if (tcg_enabled())
        tcg_enable_phys_tb_cache(CPU(s->cpu));

    /* Use the arm-io base for relative register offsets such as uart0. */
    soc    = mac_dt_node(s->tree, "arm-io");
    ranges = mac_dt_property(soc, "ranges", 24);
    if (ranges->len % 24 || ldq_le_p(ranges->data) != 0) {
        error_report("Invalid Mac arm-io ranges");
        exit(1);
    }

    io_base   = mac_mmio_address("arm-io",
                                 ldq_le_p(ranges->data + 8),
                                 0,
                                 ldq_le_p(ranges->data + 16));
    aic       = mac_aic_create(machine,
                               s->cpu,
                               soc,
                               io_base,
                               hardware.aic_version,
                               hardware.aic_dies);
    uart      = mac_dt_node(soc, "uart0");
    uart_reg  = mac_dt_property(uart, "reg", 16);
    uart_base = mac_mmio_address("uart0",
                                 io_base,
                                 ldq_le_p(uart_reg->data),
                                 ldq_le_p(uart_reg->data + 8));
    uart_irq  = ldl_le_p(mac_dt_property(uart, "interrupts", 4)->data);
    apple_uart_create(uart_base,
                      15,
                      0,
                      serial_hd(0),
                      mac_aic_irq(aic, uart_irq));
    defaults = apple_dt_get_node(s->tree, "defaults");
    if (defaults && apple_dt_get_prop(defaults, "serial-device")) {
        /* Select the modeled UART when firmware names a serial device. */
        uint32_t phandle = apple_dt_get_prop_u32(uart,
                                                 "AAPL,phandle",
                                                 &error_fatal);

        apple_dt_set_prop_u32(defaults, "serial-device", phandle);
    }

    mac_init_sep(machine, soc, aic, board->sep_reg_property);
    mac_init_watchdog(machine, soc, aic, io_base, board->ap_watchdog);

    if (has_aes)
        mac_init_aes(machine, soc, aic, io_base, board->dram_base, s->board_id);
    else if (booting_disk)
        mac_init_legacy_aes(machine, soc, aic, io_base, board_id);
    if (drive) {
        /*
         * Build the controller before pruning the device tree. Keep both
         * ans and sart-ans so the guest can find their register windows.
         */
        s->internal_ans = mac_init_internal_ans(machine, soc, aic, io_base,
                                                board->dram_base, drive);
        additional      = storage_nodes;
    }

    /* Keep the devices and metadata used by the modeled boot path. */
    mac_keep_nodes(s->tree, root_nodes, NULL);
    mac_keep_nodes(soc,     io_nodes,   additional);
    pmgr = mac_dt_node(soc, "pmgr");
    apple_dt_set_prop_str(pmgr, "compatible", "qemu,unimplemented-pmgr");

    if (board->omit_pmgr_interrupt_clients) {
        GList* next;
        for (GList* item = pmgr->children; item; item = next) {
            AppleDTNode* client = item->data;
            const char*  name   = apple_dt_get_prop_str(client, "name", &error_fatal);

            next = item->next;
            /* Drop clpc, pmgrtools and clients with IRQs but no interrupt parent. */
            if (g_str_equal(name, "clpc")      ||
                g_str_equal(name, "pmgrtools") ||
                (apple_dt_get_prop(client, "interrupts") &&
                 !apple_dt_get_prop(client, "interrupt-parent")))
                apple_dt_del_node(pmgr, client);
        }
    }

    /* Write the boot data after machine initialization has mapped guest RAM. */
    s->init_done.notify = mac_boot;
    qemu_add_machine_init_done_notifier(&s->init_done);
}

/* Machine options retain their own copies of component filenames. */
static char* mac_get_sptm(Object* obj, Error** errp) {
    return g_strdup(MAC_MACHINE(obj)->sptm.sptm);
}

static void mac_set_sptm(Object* obj, const char* value, Error** errp) {
    MacSPTM* boot = &MAC_MACHINE(obj)->sptm;

    g_free(boot->sptm);
    boot->sptm = g_strdup(value);
}

static char* mac_get_txm(Object* obj, Error** errp) {
    return g_strdup(MAC_MACHINE(obj)->sptm.txm);
}

static void mac_set_txm(Object* obj, const char* value, Error** errp) {
    MacSPTM* boot = &MAC_MACHINE(obj)->sptm;

    g_free(boot->txm);
    boot->txm = g_strdup(value);
}

static char* mac_get_trustcache(Object* obj, Error** errp) {
    return g_strdup(MAC_MACHINE(obj)->trustcache_filename);
}

static void mac_set_trustcache(Object* obj, const char* value, Error** errp) {
    MacMachineState* s = MAC_MACHINE(obj);

    g_free(s->trustcache_filename);
    s->trustcache_filename = g_strdup(value);
}

static bool mac_get_development_ramdisk(Object* obj, Error** errp) {
    return MAC_MACHINE(obj)->development_ramdisk;
}

static void mac_set_development_ramdisk(Object* obj, bool value, Error** errp) {
    MAC_MACHINE(obj)->development_ramdisk = value;
}

/*
 * QOM can set these properties in any order. The machine keeps its
 * own copies. mac_internal_drive() checks the combination once the
 * board and the block backends are available.
 */
static char* mac_get_internal_drive(Object* obj, Error** errp) {
    return g_strdup(MAC_MACHINE(obj)->internal_drive);
}

static void mac_set_internal_drive(Object*     obj,
                                   const char* value,
                                   Error**     errp) {
    MacMachineState* s = MAC_MACHINE(obj);

    g_free(s->internal_drive);
    s->internal_drive = g_strdup(value);
}

static char* mac_get_root_volume_uuid(Object* obj, Error** errp) {
    return g_strdup(MAC_MACHINE(obj)->root_volume_uuid);
}

static void mac_set_root_volume_uuid(Object*     obj,
                                     const char* value,
                                     Error**     errp) {
    QemuUUID uuid;

    MacMachineState* s = MAC_MACHINE(obj);

    if (qemu_uuid_parse(value, &uuid) || qemu_uuid_is_null(&uuid)) {
        error_setg(errp, "Expected a nonzero APFS System volume UUID");
        return;
    }
    /* Use uppercase for the boot-uuid string in the device tree. */
    g_free(s->root_volume_uuid);
    s->root_volume_uuid = g_ascii_strup(value, -1);
}

static char* mac_get_system_root_hash(Object* obj, Error** errp) {
    return g_strdup(MAC_MACHINE(obj)->system_root_hash);
}

static void mac_set_system_root_hash(Object*     obj,
                                     const char* value,
                                     Error**     errp) {
    MacMachineState* s = MAC_MACHINE(obj);

    g_free(s->system_root_hash);
    s->system_root_hash = g_strdup(value);
}

static char* mac_get_root_snapshot(Object* obj, Error** errp) {
    return g_strdup(MAC_MACHINE(obj)->root_snapshot);
}

static void mac_set_root_snapshot(Object*     obj,
                                  const char* value,
                                  Error**     errp) {
    static const char allowed[] =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-";

    MacMachineState* s      = MAC_MACHINE(obj);
    size_t           length = strlen(value);

    /* Allow one snapshot name without path separators or whitespace. */
    if (!length || length > 255 || strspn(value, allowed) != length) {
        error_setg(errp, "Invalid APFS root snapshot name");
        return;
    }
    g_free(s->root_snapshot);
    s->root_snapshot = g_strdup(value);
}


static void mac_get_board_id(Object*     obj,
                             Visitor*    v,
                             const char* name,
                             void*       opaque,
                             Error**     errp) {
    uint32_t value = MAC_MACHINE(obj)->board_id;

    visit_type_uint32(v, name, &value, errp);
}

static void mac_set_board_id(Object*     obj,
                             Visitor*    v,
                             const char* name,
                             void*       opaque,
                             Error**     errp) {
    visit_type_uint32(v, name, &MAC_MACHINE(obj)->board_id, errp);
}

/*
 * Reset devices first so the ANS reset handler can restore NVMe bus
 * mastering before the machine starts the I/O processor.
 */
static void mac_machine_reset(MachineState* machine, ResetType type) {
    MacMachineState* s = MAC_MACHINE(machine);

    qemu_devices_reset(type);
    /* Reproduce the firmware's ANS startup before XNU takes control. */
    if (s->internal_ans && type == RESET_TYPE_COLD)
        apple_ans_power_on(s->internal_ans);
}


static void mac_machine_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->max_cpus          = 1;
    mc->default_cpu_type  = TYPE_APPLE_A13;
    mc->default_ram_size  = 4 * GiB;
    mc->default_ram_id    = "mac.ram";
    mc->minimum_page_bits = 12;
    mc->no_floppy         = true;
    mc->no_cdrom          = true;
    mc->no_parallel       = true;
    mc->reset             = mac_machine_reset;

    object_class_property_add_str(klass,
                                  "trustcache",
                                  mac_get_trustcache,
                                  mac_set_trustcache);
    object_class_property_add_bool(klass,
                                   "development-ramdisk",
                                   mac_get_development_ramdisk,
                                   mac_set_development_ramdisk);
    object_class_property_add_str(klass, "internal-drive",
                                  mac_get_internal_drive,
                                  mac_set_internal_drive);

    object_class_property_set_description(klass, "internal-drive",
        "Block backend ID for the internal ANS storage controller");
    object_class_property_add_str(klass,
                                  "root-volume-uuid",
                                  mac_get_root_volume_uuid,
                                  mac_set_root_volume_uuid);
    object_class_property_set_description(klass, "root-volume-uuid",
        "APFS System volume UUID to publish in the boot device tree");
    object_class_property_add_str(klass,
                                  "system-root-hash",
                                  mac_get_system_root_hash,
                                  mac_set_system_root_hash);
    object_class_property_set_description(klass, "system-root-hash",
        "Original Apple SystemVolume Image4 payload for this board");
    object_class_property_add_str(klass,
                                  "root-snapshot",
                                  mac_get_root_snapshot,
                                  mac_set_root_snapshot);
    object_class_property_set_description(klass, "root-snapshot",
        "Name of the sealed APFS System snapshot");

    object_class_property_add(klass,
                              "board-id",
                              "uint32",
                              mac_get_board_id,
                              mac_set_board_id,
                              NULL,
                              NULL);
}

static void mac_machine_finalize(Object* obj) {
    MacMachineState* s = MAC_MACHINE(obj);

    /* The machine owns these strings. QOM owns the ANS child device. */
    g_free(s->internal_drive);
    g_free(s->root_volume_uuid);
    g_free(s->system_root_hash);
    g_free(s->root_snapshot);
}


static void mac_init(MachineState* machine) {
    mac_machine_init(machine, MAC_MACHINE_GET_CLASS(machine)->board);
}

static void mac_soc_class_init(ObjectClass* klass, const void* data) {
    const MacBoard* board = data;
    MachineClass*   mc    = MACHINE_CLASS(klass);

    MAC_MACHINE_CLASS(klass)->board = board;
    mc->desc                        = board->description;
    mc->init                        = mac_init;

    if (board->sptm_version) {
        mc->default_cpu_type = ARM_CPU_TYPE_NAME("apple-gxf");
        object_class_property_add_str(klass,
                                      "sptm",
                                      mac_get_sptm,
                                      mac_set_sptm);
        object_class_property_add_str(klass,
                                      "txm",
                                      mac_get_txm,
                                      mac_set_txm);
    }
}

static void mac_chip_class_init(ObjectClass* klass, const void* data) {
    /* A chip can span multiple SoCs, for example T6031 and T6034. */
    MAC_MACHINE_CLASS(klass)->board = NULL;
    MACHINE_CLASS(klass)->desc      = data;
}

#define MAC_SOC(soc) {                     \
    .name       = MACHINE_TYPE_NAME(#soc), \
    .parent     = TYPE_MAC_MACHINE,        \
    .class_init = mac_soc_class_init,      \
    .class_data = &mac_##soc##_board,      \
}

/* Inherit CPU defaults and firmware properties from a matching SoC. */
#define MAC_CHIP(name_, parent_, label_) {                 \
    .name       = MACHINE_TYPE_NAME(name_),                \
    .parent     = MACHINE_TYPE_NAME(parent_),              \
    .class_init = mac_chip_class_init,                     \
    .class_data = "Mac with " label_ " (board from -dtb)", \
}

static const TypeInfo mac_machine_types[] = {
    {
        .name              = TYPE_MAC_MACHINE,
        .parent            = TYPE_MACHINE,
        .abstract          = true,
        .class_size        = sizeof(MacMachineClass),
        .instance_size     = sizeof(MacMachineState),
        .instance_finalize = mac_machine_finalize,
        .interfaces        = aarch64_machine_interfaces,
        .class_init        = mac_machine_class_init,
    },
    MAC_SOC(t6000),
    MAC_SOC(t6001),
    MAC_SOC(t6002),
    MAC_SOC(t6020),
    MAC_SOC(t6021),
    MAC_SOC(t6022),
    MAC_SOC(t6030),
    MAC_SOC(t6031),
    MAC_SOC(t6032),
    MAC_SOC(t6034),
    MAC_SOC(t6040),
    MAC_SOC(t6041),
    MAC_SOC(t6050),
    MAC_SOC(t8103),
    MAC_SOC(t8112),
    MAC_SOC(t8122),
    MAC_SOC(t8132),
    MAC_SOC(t8142),
    MAC_CHIP("m1",      "t8103", "M1"),
    MAC_CHIP("m1pro",   "t6000", "M1 Pro"),
    MAC_CHIP("m1max",   "t6001", "M1 Max"),
    MAC_CHIP("m1ultra", "t6002", "M1 Ultra"),
    MAC_CHIP("m2",      "t8112", "M2"),
    MAC_CHIP("m2pro",   "t6020", "M2 Pro"),
    MAC_CHIP("m2max",   "t6021", "M2 Max"),
    MAC_CHIP("m2ultra", "t6022", "M2 Ultra"),
    MAC_CHIP("m3",      "t8122", "M3"),
    MAC_CHIP("m3pro",   "t6030", "M3 Pro"),
    MAC_CHIP("m3max",   "t6031", "M3 Max"),
    MAC_CHIP("m3ultra", "t6032", "M3 Ultra"),
    MAC_CHIP("m4",      "t8132", "M4"),
    MAC_CHIP("m4pro",   "t6040", "M4 Pro"),
    MAC_CHIP("m4max",   "t6041", "M4 Max"),
    MAC_CHIP("m5",      "t8142", "M5"),
    MAC_CHIP("m5pro",   "t6050", "M5 Pro"),
    MAC_CHIP("m5max",   "t6050", "M5 Max"),
    MAC_CHIP("m5ultra", "t6050", "M5 Ultra"),
};

#undef MAC_SOC
#undef MAC_CHIP
DEFINE_TYPES(mac_machine_types)
