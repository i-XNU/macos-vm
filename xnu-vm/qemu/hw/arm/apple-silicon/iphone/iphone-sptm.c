/*
 * Registers the SPTM based iPhone machines, identifies supported models,
 * prepares the device tree, configures the CPU and memory, and initializes
 * timers, AIC2 and the serial console.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Monitor based iPhone 15 through 18 machines - CPU setup and devices. */

#include "qemu/osdep.h"
#include "crypto/hash.h"
#include "exec/tb-flush.h"
#include "hw/arm/apple-silicon/boot.h"
#include "hw/arm/apple-silicon/mem.h"
#include "hw/arm/boot.h"
#include "hw/arm/machines-qom.h"
#include "hw/char/apple_uart.h"
#include "hw/core/or-irq.h"
#include "hw/core/qdev-properties.h"
#include "qapi/error.h"
#include "qemu/bswap.h"
#include "qemu/guest-random.h"
#include "qemu/module.h"
#include "qemu/units.h"
#include "system/address-spaces.h"
#include "system/system.h"
#include "system/tcg.h"
#include "target/arm/internals.h"
#include "iphone-sptm.h"

#define TYPE_IPHONE_SPTM_A18 MACHINE_TYPE_NAME("iphone16")
#define TYPE_IPHONE_SPTM_A19 MACHINE_TYPE_NAME("iphone17")
#define TYPE_IPHONE_SPTM_A20 MACHINE_TYPE_NAME("iphone18")

#define SPTM_GPU_IO_BASE     0x230000000ULL
#define SPTM_SAPT_TABLE_BASE 0x231000000ULL

/* Read a little-endian 64-bit cell at a byte offset in the property. */
static uint64_t boot_property(AppleDTNode* node,
                              const char*  name,
                              unsigned     offset) {

    AppleDTProp* property = apple_dt_get_prop(node, name);
    iphone_sptm_require(property && property->len >= offset + 8, name);

    return ldq_le_p(property->data + offset);
}

/* Select the profile by model when the firmware left placeholder IDs. */
typedef struct SptmDTIdentity {
    const char* model;
    unsigned    ios_major;
    uint32_t    chip_id, board_id;
} SptmDTIdentity;

static const SptmDTIdentity sptm_dt_identities[] = {
    { "iPhone15,4", 17, 0x8120,  8 },
    { "iPhone15,5", 17, 0x8120, 10 },
    { "iPhone16,1", 17, 0x8130,  4 },
    { "iPhone16,2", 17, 0x8130,  6 },
    { "iPhone17,3", 18, 0x8140,  8 },
    { "iPhone17,4", 18, 0x8140, 10 },
    { "iPhone17,1", 18, 0x8140, 12 },
    { "iPhone17,2", 18, 0x8140, 14 },
    { "iPhone18,3", 26, 0x8150,  8 },
    { "iPhone18,4", 26, 0x8150, 10 },
    { "iPhone18,1", 26, 0x8150, 12 },
    { "iPhone18,2", 26, 0x8150, 14 },
    { "iPhone19,2", 27, 0x8160, 10 },
    { "iPhone19,3", 27, 0x8160, 12 },
    { "iPhone19,7", 27, 0x8160, 18 },
};

/*
 * Compatible properties contain NULL separated strings, so strstr() alone
 * would miss a permitted driver in the second or later string.
 * Match bounded bytes.
 */
static bool sptm_dt_contains(const AppleDTProp* property, const char* text) {
    size_t length = strlen(text);

    if (property->len < length)
        return false;

    for (size_t i = 0; i <= property->len - length; ++i)
        if (memcmp((const uint8_t*)property->data + i, text, length) == 0)
            return true;

    return false;
}

/*
 * Keep each node and clear placeholder flags so the serializer preserves the
 * original property bytes. Remove a non-empty compatible property only if none
 * of the allowed substrings occurs in it. A match retains the entire property,
 * including any additional compatible strings.
 */
static void sptm_dt_prune(AppleDTNode* node) {
    GHashTableIter           iter;
    AppleDTProp*             property;
    static const char* const drivers[] = {
        "AppleARM",
        "aic",
        "arm-io",
        "uart-1,samsung",
    };
    bool keep = false;

    g_hash_table_iter_init(&iter, node->props);
    while (g_hash_table_iter_next(&iter, NULL, (gpointer*)&property))
        property->placeholder = false;

    property = apple_dt_get_prop(node, "compatible");
    if (property && property->len) {
        for (unsigned i = 0; i < ARRAY_SIZE(drivers); ++i)
            keep |= sptm_dt_contains(property, drivers[i]);
        if (!keep)
            apple_dt_del_prop_named(node, "compatible");
    }
    for (GList* child = node->children; child; child = child->next)
        sptm_dt_prune(child->data);
}

/*
 * Prepare named properties once after loading the original Apple tree, before
 * SAPT/device construction and before the loader measures its serialized size.
 * Setters replace existing properties, so older already-prepared trees remain
 * usable too. The input file is only read; all mutations are in the host tree.
 */
static void sptm_prepare_dt(IPhoneSptmMachine* s) {
    AppleDTNode* tree       = s->tree;
    AppleDTNode* chosen     = iphone_sptm_node(tree, "chosen");
    AppleDTNode* arm_io     = iphone_sptm_node(tree, "arm-io");
    AppleDTNode* cpu        = iphone_sptm_node(tree, "cpus/cpu0");
    AppleDTNode* defaults   = iphone_sptm_node(tree, "defaults");
    AppleDTNode* map        = iphone_sptm_node(tree, "chosen/memory-map");
    AppleDTNode* amcc       = iphone_sptm_node(tree, "chosen/lock-regs/amcc");
    AppleDTNode* sgx        = iphone_sptm_node(tree, "arm-io/sgx");
    const char*  model      = apple_dt_get_prop_str(tree, "model", &error_fatal);
    const char*  compatible =
        apple_dt_get_prop_str(arm_io, "compatible", &error_fatal);

    const char*              platform = strchr(compatible, ',');
    const SptmDTIdentity*    identity = NULL;
    static const char* const clocks[] = {
        "memory-frequency",
        "peripheral-frequency",
        "fixed-frequency",
        "clock-frequency",
        "timebase-frequency",
    };
    static const char* const gpu[] = {
        "gfx-shared-region",
        "gpu-region",
        "gfx-handoff",
        "gfx-shared-l2-region",
    };
    static const char* const regions[] = {
        "TXM-ro",
        "TXM-rx",
        "TXM-bx",
        "TXM-rw",
        "TXM-le",
        "TXM-entry",
        "TXM-virt",
        "TrustCache",
        "AuxKC-ro",
        "AuxKC-rx",
        "BootKC-rx",
        "BootKC-bx",
        "BootKC-ro",
        "BootKC-rs",
        "BootKC-rw",
        "BootKC-le",
        "BootKC-virt",
        "BootKC-entry",
        "DeviceTree",
        "SPTM-ro",
        "SPTM-rm",
        "SPTM-rx",
        "SPTM-rw",
        "SPTM-le",
        "SPTM-entry",
        "SPTM-virt",
        "BootArgs",
        "CL4-rx",
        "CL4-ro",
        "CL4-rw",
        "CL4-le",
        "CL4-dummypage",
        "CL4-entry",
        "CL4-virt",
        "RAMDisk",
    };
    uint8_t             nonce[32], placeholder[16];
    AppleDTProp*        seed_prop;
    g_autofree uint8_t* seed       = NULL;
    g_autofree uint8_t* digest     = NULL;
    size_t              digest_len = 0;

    for (unsigned i = 0; i < ARRAY_SIZE(sptm_dt_identities); ++i) {
        if (strcmp(model, sptm_dt_identities[i].model) == 0) {
            identity = &sptm_dt_identities[i];
            break;
        }
    }
    if (!identity) {
        error_report("SPTM boot: unsupported device-tree model %s",
                     model);
        exit(1);
    }
    if (identity->ios_major != s->ios_major) {
        error_report("SPTM boot: %s requires the iOS %u machine", model,
                     identity->ios_major);
        exit(1);
    }

    g_autofree char* expected = g_strdup_printf("t%x", identity->chip_id);

    iphone_sptm_require(platform && strcmp(platform + 1, expected) == 0,
                        "device-tree platform/chip mismatch");

    apple_dt_set_prop_str(tree,   "platform-name", expected);
    apple_dt_del_prop_named(tree, "secure-root-prefix");
    apple_dt_set_prop_null(tree,  "no-rtc");
    /* Replace any existing RTC node so the tree has just one RTC marker. */
    apple_dt_del_node_named(tree, "rtc");
    iphone_sptm_require(apple_dt_node_new(tree, "rtc") != NULL,
                        "cannot create RTC marker");

    apple_dt_set_prop_u32(chosen, "chip-id",   identity->chip_id);
    apple_dt_set_prop_u32(chosen, "board-id",  identity->board_id);
    apple_dt_set_prop_u64(chosen, "dram-base", SPTM_DRAM_BASE);
    apple_dt_set_prop_u64(chosen, "dram-size", MACHINE(s)->ram_size);
    apple_dt_set_prop_str(chosen, "firmware-version",         "SPTM");
    apple_dt_set_prop_str(chosen, "system-firmware-version",  "SPTM");
    apple_dt_set_prop_u32(chosen, "kernel-ctrr-to-be-enabled", 0);

    iphone_dt_set_nvram(chosen, IPHONE_NVRAM_SPTM);

    /*
     * QEMU supplies the seed and nonce. Seeded runs and replay can repeat
     * both values. BNCH stores the SHA-384 digest of the boot nonce.
     */
    seed_prop = apple_dt_get_prop(chosen, "random-seed");
    iphone_sptm_require(seed_prop           &&
                        seed_prop->len >  0 &&
                        seed_prop->len <= 4096,
                        "missing or oversized random-seed");
    unsigned seed_len = seed_prop->len;
    seed              = g_malloc(seed_len);
    qemu_guest_getrandom_nofail(seed, seed_len);
    apple_dt_set_prop(chosen, "random-seed", seed_len, seed);
    qemu_guest_getrandom_nofail(nonce, sizeof(nonce));
    apple_dt_set_prop(chosen, "boot-nonce", sizeof(nonce), nonce);
    qcrypto_hash_bytes(QCRYPTO_HASH_ALGO_SHA384,
                       (const char*)nonce,
                       sizeof(nonce),
                       &digest,
                       &digest_len,
                       &error_fatal);
    apple_dt_set_prop(iphone_sptm_node(tree, "chosen/manifest-properties"),
                      "BNCH",
                      digest_len,
                      digest);

    apple_dt_set_prop_str(cpu, "state", "running");
    for (unsigned i = 0; i < ARRAY_SIZE(clocks); ++i)
        apple_dt_set_prop_u32(cpu, clocks[i], 1000000);
    apple_dt_set_prop_u32(
        defaults,
        "serial-device",
        apple_dt_get_prop_u32(iphone_sptm_node(tree, "arm-io/uart0"),
                              "AAPL,phandle",
                              &error_fatal)
    );
    apple_dt_set_prop_u32(defaults, "vmm-present", 1);
    apple_dt_set_prop_u64(iphone_sptm_node(tree, "arm-io/aic"),
                          "aic-iack-offset",
                          0x1000);

    /*
     * These windows match the board's passive boot storage, not a GPU device.
     */
    unsigned storage = s->ios_major >= 18 ? ARRAY_SIZE(gpu) :
                                            ARRAY_SIZE(gpu) - 1;
    for (unsigned i = 0; i < storage; ++i) {
        g_autofree char* base = g_strdup_printf("%s-base", gpu[i]);
        g_autofree char* size = g_strdup_printf("%s-size", gpu[i]);
        apple_dt_set_prop_u64(sgx, base, SPTM_GPU_IO_BASE + i * SPTM_PAGE_SIZE);
        apple_dt_set_prop_u64(sgx, size, SPTM_PAGE_SIZE);
    }

    apple_dt_set_prop_u64(sgx, "gfx-data-base", 0);
    apple_dt_set_prop_u64(sgx, "gfx-data-size", 0);
    apple_dt_set_prop_u64(sgx, "rtkit-private-vm-region-base", 1ULL << 36);
    apple_dt_set_prop_u64(sgx, "rtkit-private-vm-region-size", 1ULL << 36);
    apple_dt_set_prop_u32(defaults, "uat-enforce-gpu-carveout", 0);
    apple_dt_del_node_named(arm_io, "dockchannel-uart");
    sptm_dt_prune(tree);
    AppleDTNode* sep =
        apple_dt_get_node(tree, "arm-io/sep/iop-sep-nub/InvalidateHmac");
    if (sep) {
        apple_dt_set_prop_u32(sep, "config", 1);
        apple_dt_set_prop_u64(sep, "sio-hmac1-offset", 0);
        apple_dt_set_prop_u64(sep, "sio-hmac1-disable-mask", UINT64_MAX);
    }

    /*
     * Fixed-width slots must exist before the loader reserves/serializes the
     * tree. The later placement pass replaces their contents without growth.
     */
    memset(placeholder, 0xff, sizeof(placeholder));
    for (unsigned i = 0; i < ARRAY_SIZE(regions); ++i)
        apple_dt_set_prop(map, regions[i], sizeof(placeholder), placeholder);

    apple_dt_set_prop(map, "slide", sizeof(placeholder), NULL);
    sptm_amcc_describe(amcc);
    apple_dt_set_prop_u64(amcc, "aperture-phys-addr", SPTM_AMCC_BASE);

    for (unsigned bank = 0; bank < 4; ++bank) {
        g_autofree char* path  =
            g_strdup_printf("chosen/lock-regs/amcc/amcc-ctrr-%c", 'a' + bank);
        AppleDTNode*     range = iphone_sptm_node(tree, path);

        sptm_amcc_describe_bank(range, bank, s->ios_major);
    }
}

/* The optional dump precedes SAPT setup and image placement. */
static void sptm_dump_prepared_dt(IPhoneSptmMachine* s) {
    if (s->dtb_out_filename) {
        uint64_t            size  = apple_dt_finalise(s->tree);
        g_autofree uint8_t* bytes = g_malloc0(size);
        g_autoptr(GError)   error = NULL;

        apple_dt_serialise(s->tree, bytes);
        if (!g_file_set_contents(s->dtb_out_filename, (const char*)bytes,
                                 size, &error)) {
            error_report("SPTM boot: cannot write prepared tree: %s",
                         error->message);
            exit(1);
        }

        apple_dt_unfinalise(s->tree);
    }
}

/*
 * QEMU invokes this after machine creation has made RAM and devices
 * available. Recover our containing machine from the embedded notifier and
 * perform the initial boot load.
 */
static void sptm_ready(Notifier* notifier, void* unused) {
    IPhoneSptmMachine* s = container_of(notifier, IPhoneSptmMachine, ready);

    iphone_sptm_boot(s);
}

/*
 * The CPU realization hook installs board specific registers before execution
 * and GDB/migration register enumeration can use them.
 */
static void sptm_register_cpu(ARMCPU* cpu, void* opaque) {
    IPhoneSptmMachine* s = opaque;
    s->registers         = sptm_cpu_init(cpu, s->ios_major);
}

/*
 * Create the machine's address spaces, CPU, interrupt controller and UART.
 * Firmware loading is deferred until the `init-done` notifier so all
 * destination regions already exist.
 */
static void sptm_init(MachineState* machine) {
    IPhoneSptmMachine* s = IPHONE_SPTM_MACHINE(machine);
    /*
     * Check derived machine types from newest to oldest, since a newer type
     * also inherits its older ancestors.
     */
    if (object_dynamic_cast(OBJECT(s), TYPE_IPHONE_SPTM_A20))
        s->ios_major = 27;
    else if (object_dynamic_cast(OBJECT(s), TYPE_IPHONE_SPTM_A19))
        s->ios_major = 26;
    else if (object_dynamic_cast(OBJECT(s), TYPE_IPHONE_SPTM_A18))
        s->ios_major = 18;
    else
        s->ios_major = 17;
    /*
     * All three decoded images, a DT, a RAM disk and a trustcache
     * participate in this boot ABI. A partial set cannot be substituted
     * safely.
     */
    iphone_sptm_require(
        machine->kernel_filename &&
        machine->dtb             &&
        machine->initrd_filename &&
        s->sptm_filename         &&
        s->txm_filename          &&
        s->trustcache_filename,
        "requires -kernel, -dtb, -initrd and sptm/txm/trustcache "
        "machine properties");
    /*
     * The interrupt/register model is single CPU/single-cored processor, and
     * the firmware layout requires at least one GiB of RAM.
     */
    iphone_sptm_require(machine->smp.cpus == 1 && machine->ram_size >= GiB,
                        "requires one CPU and at least 1 GiB RAM");
    /*
     * Map QEMU's configured RAM at the guests physical base used by both the
     * loader and CPU.
     */
    memory_region_add_subregion(get_system_memory(),
                                SPTM_DRAM_BASE,
                                machine->ram);
    /*
     * These small MMIO apertures are passive RAM-backed register storage for
     * direct boot, rather than full physical device implementations.
     */
    allocate_ram(get_system_memory(),
                 "sptm.amcc",
                 SPTM_AMCC_BASE,
                 SPTM_PAGE_SIZE,
                 0);
    allocate_ram(get_system_memory(),
                 "sptm.gpu-boot-io",
                 SPTM_GPU_IO_BASE,
                 (s->ios_major >= 18 ? 4 : 3) * SPTM_PAGE_SIZE,
                 0);
    /*
     * Provide backing for CPU register apertures referenced by the firmware
     * tree. This is distinct from the MRS/MSR register callbacks.
     */
    allocate_ram(get_system_memory(),
                 "sptm.cpu-registers",
                 0x210000000ULL,
                 32 * MiB,
                 0);
    s->tree = apple_boot_load_dt_file(machine->dtb);
    iphone_sptm_require(s->tree != NULL, "cannot read device tree");
    sptm_prepare_dt(s);
    sptm_dump_prepared_dt(s);
    /*
     * Newer firmware expects a page state table advertised in the DT.
     * Allocate only its page rounded size and publish its actual entry count
     * and physical address.
     */
    if (s->ios_major >= 18) {
        AppleDTNode* sapt = iphone_sptm_node(s->tree, "arm-io/sapt");
        /* One entry describes one 16 KiB DRAM page. */
        uint64_t entries  = machine->ram_size / SPTM_PAGE_SIZE;
        /* SAPT describes each 16 KiB RAM page with two bits. */
        /*
         * Four two-bit entries fit in one byte. Round bytes up to a firmware
         * page for allocation.
         */
        uint64_t size = ROUND_UP_16K(DIV_ROUND_UP(entries, 4));

        allocate_ram(get_system_memory(),
                     "sptm.sapt",
                     SPTM_SAPT_TABLE_BASE,
                     size,
                     0);
        apple_dt_set_prop_u64(sapt, "n-entries",     entries);
        apple_dt_set_prop_u64(sapt, "table-address", SPTM_SAPT_TABLE_BASE);
    }
    /*
     * Reuse the existing guarded execution CPU, then configure generation
     * specific features before qdev_realize() finalizes its register surface.
     */
    s->cpu = ARM_CPU(object_new(ARM_CPU_TYPE_NAME("apple-gxf")));
    /*
     * Expose the scalar/MTE interfaces needed by these firmware generations
     * and configure the vector lengths that their initialization code
     * selects.
     */
    if (s->ios_major >= 26) {
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64ISAR2, CSSC, 1);
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64PFR1,  MTEX, 1);
        /*
         * Four 128-bit SVE quads permit 512-bit vectors. The separate SME
         * property enables the 512-bit streaming length.
         */
        object_property_set_uint(OBJECT(s->cpu), "sve-max-vq", 4, &error_fatal);
        object_property_set_bool(OBJECT(s->cpu), "sme512", true, &error_fatal);
        /*
         * Create a sparse tag address space. One byte contains two 4-bit tags
         * for two 16-byte granules, so physical addresses and RAM sizes are
         * divided by 32 in tag storage.
         */
        memory_region_init(&s->tag_memory,
                           OBJECT(s),
                           "sptm.tag-memory",
                           UINT64_MAX / 32);
        memory_region_init_ram(&s->tag_ram,
                               NULL,
                               "sptm.dram-tags",
                               machine->ram_size / 32,
                               &error_fatal);
        memory_region_add_subregion(&s->tag_memory,
                                    SPTM_DRAM_BASE / 32,
                                    &s->tag_ram);
        /*
         * Connect actual tag backing to the CPU so MTE load/store tag
         * behavior uses real modeled state rather than only an advertised
         * feature bit.
         */
        object_property_set_link(OBJECT(s->cpu),
                                 "tag-memory",
                                 OBJECT(&s->tag_memory),
                                 &error_fatal);
        /*
         * Tag checks repeatedly read the same physical mapping. Share its
         * backing with the CPU, never a copy of the mutable tags.
         */
        s->cpu->fixed_tag_ram.base = SPTM_DRAM_BASE / 32;
        s->cpu->fixed_tag_ram.size = memory_region_size(&s->tag_ram);
        s->cpu->fixed_tag_ram.host = memory_region_get_ram_ptr(&s->tag_ram);
    }
    /*
     * The iOS 27 firmware probes extended translation controls, MAIR2/AIE,
     * checked pointer arithmetic and FPMR before using them. Advertise the
     * interfaces implemented by the shared CPU patch.
     */
    if (s->ios_major >= 27) {
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64MMFR3, TCRX,   1);
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64MMFR3, SCTLRX, 1);
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64MMFR3, AIE,    1);
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64ISAR3, CPA,    1);
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64PFR2,  FPMR,   1);
        /*
         * Use native pointer authentication execution for this generation
         * instead of the inherited `no-op` mode. The selected CPU algorithm and
         * PAC_LR feature fields must be configured together.
         */
        object_property_set_bool(OBJECT(s->cpu),
                                 "pauth-noop",
                                 false,
                                  &error_fatal);
        object_property_set_bool(OBJECT(s->cpu),
                                 "pauth-impdef",
                                 true,
                                 &error_fatal);
        /*
         * Clear inherited alternative PAC ID fields, then publish the PAC_LR
         * level through the field checked by this firmware.
         */
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64ISAR1, API,  0);
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64ISAR2, APA3, 0);
        FIELD_DP64_IDREG(&s->cpu->isar, ID_AA64ISAR1, APA,  PauthFeat_LR);
    }
    /*
     * Do not expose unrelated peripheral base register views inherited from
     * the reusable CPU type.
     */
    unset_feature(&s->cpu->env, ARM_FEATURE_CBAR);
    unset_feature(&s->cpu->env, ARM_FEATURE_CBAR_RO);
    /*
     * Select our monitor specific guarded bank handling. Newer generations
     * also use its T8140 or later paths.
     */
    set_feature(&s->cpu->env, ARM_FEATURE_APPLE_SPTM);
    if (s->ios_major >= 18)
        set_feature(&s->cpu->env, ARM_FEATURE_APPLE_T8140);
    /*
     * This direct monitor handoff uses EL2 and guarded contexts rather than
     * an emulated EL3 firmware stage.
     */
    object_property_set_bool(OBJECT(s->cpu), "has_el3", false, &error_fatal);
    /*
     * A single 1 MHz architectural counter provides a shared clock for timer
     * callbacks and AIC2 timebase reads.
     */
    object_property_set_uint(OBJECT(s->cpu), "cntfrq", 1000000, &error_fatal);
    /*
     * Point CPU accesses at the same system address space populated by the
     * boot loader.
     */
    object_property_set_link(OBJECT(s->cpu),
                             "memory",
                             OBJECT(get_system_memory()),
                             &error_fatal);
    /*
     * Make CPU lifetime follow the machine and attach its register hook
     * before realization runs it.
     */
    object_property_add_child(OBJECT(s), "cpu", OBJECT(s->cpu));
    s->cpu->register_board_regs = sptm_register_cpu;
    s->cpu->board_regs_opaque   = s;
    qdev_realize(DEVICE(s->cpu), NULL, &error_fatal);
    /* One stopped CPU owns the lookup hints for its entire lifetime. */
    if (tcg_enabled())
        tcg_enable_phys_tb_cache(CPU(s->cpu));
    /*
     * Read peripheral offsets and interrupt numbers from the matching
     * firmware tree rather than hardcoding a different handset's UART layout.
     */
    AppleDTNode* io = iphone_sptm_node(s->tree, "arm-io");
    /*
     * The second 64-bit ranges cell is the parent physical I/O base. Device
     * `reg` cells are offsets relative to it.
     */
    uint64_t io_base   = boot_property(io, "ranges", 8);
    uint64_t aic_base  = io_base +
                         boot_property(iphone_sptm_node(io, "aic"), "reg", 0);
    /*
     * Select the advertised controller capacity for the selected firmware
     * generation.
     */
    unsigned irq_count = s->ios_major >= 18 ? AIC2_MAX_IRQ_COUNT :
                                              AIC2_IRQ_COUNT;
    apple_aic2_init(&s->aic,
                    OBJECT(s),
                    get_system_memory(),
                    aic_base,
                    s->cpu,
                    irq_count);
    uint64_t uart_base = io_base +
                         boot_property(iphone_sptm_node(io, "uart0"), "reg", 0);
    AppleDTProp* uart_interrupt =
        apple_dt_get_prop(iphone_sptm_node(io, "uart0"), "interrupts");
    /*
     * Validate the interrupt property length before reading its first
     * little-endian interrupt cell.
     */
    iphone_sptm_require(uart_interrupt && uart_interrupt->len >= 4,
                        "missing UART interrupt");
    unsigned uart_irq = ldl_le_p(uart_interrupt->data);
    /*
     * Reject a mismatched DT before using its interrupt number to allocate a
     * controller input.
     */
    iphone_sptm_require(uart_irq < irq_count,
                        "UART interrupt exceeds AIC2 inputs");
    /*
     * Connect the firmware UART to QEMU serial port zero and route its level
     * changes through the selected AIC2 input.
     */
    apple_uart_create(uart_base,
                      15,
                      0,
                      serial_hd(0),
                      apple_aic2_input(&s->aic, uart_irq));
    /*
     * Timer sources are FIQs on this board. OR all four architectural timer
     * outputs onto one CPU FIQ input, independently of AIC2 normal IRQ
     * delivery.
     */
    DeviceState* timers = qdev_new(TYPE_OR_IRQ);
    qdev_prop_set_uint16(timers, "num-lines", 4);
    /*
     * Realize the interrupt combiner before wiring its inputs and drop the
     * construction reference. The realized device remains owned by the
     * machine's device topology.
     */
    qdev_realize_and_unref(timers, NULL, &error_fatal);
    static const unsigned outputs[] = {
        GTIMER_PHYS,
        GTIMER_VIRT,
        GTIMER_HYP,
        GTIMER_HYPVIRT,
    };

    for (unsigned i = 0; i < ARRAY_SIZE(outputs); ++i)
        qdev_connect_gpio_out(DEVICE(s->cpu),
                              outputs[i],
                              qdev_get_gpio_in(timers, i));

    qdev_connect_gpio_out(timers,
                          0,
                          qdev_get_gpio_in(DEVICE(s->cpu),
                          ARM_CPU_FIQ));
    /*
     * Defer image placement/initial CPU reset until all memory and interrupt
     * wiring is complete.
     */
    s->ready.notify = sptm_ready;
    qemu_add_machine_init_done_notifier(&s->ready);
}

/*
 * Use the same ownership rules for all four paths. Getters return a copy,
 * and setters free the previous string before storing a new copy.
 */
#define STRING_PROPERTY(name, member)                                      \
    static char* get_##name(Object* obj, Error** errp) {                   \
        return g_strdup(IPHONE_SPTM_MACHINE(obj)->member);                 \
    }                                                                      \
    static void set_##name(Object* obj, const char* value, Error** errp) { \
        g_free(IPHONE_SPTM_MACHINE(obj)->member);                          \
        IPHONE_SPTM_MACHINE(obj)->member = g_strdup(value);                \
    }
STRING_PROPERTY(sptm,       sptm_filename)
STRING_PROPERTY(txm,        txm_filename)
STRING_PROPERTY(trustcache, trustcache_filename)
STRING_PROPERTY(dtb_out,    dtb_out_filename)

/*
 * Publish board defaults and firmware paths. TCG uses 4 KiB internal pages.
 * Firmware placement and the guest translation granule remain 16 KiB.
 */
static void sptm_class_init(ObjectClass* klass, const void* unused) {
    MachineClass* mc     = MACHINE_CLASS(klass);
    mc->desc             = "iPhone 15 family SPTM/TXM machine";
    mc->init             = sptm_init;
    mc->max_cpus         = 1;
    mc->default_ram_size = 8 * GiB;
    mc->default_ram_id   = "sptm.ram";
    /*
     * Internal TCG pages are 4 KiB. The guest still selects a 16 KiB
     * translation granule and the loader keeps its 16 KiB image alignment.
     */
    mc->minimum_page_bits = 12;
    mc->no_floppy         = mc->no_cdrom = mc->no_parallel = true;
    object_class_property_add_str(klass, "sptm", get_sptm, set_sptm);
    object_class_property_add_str(klass, "txm",  get_txm, set_txm);
    object_class_property_add_str(klass,
                                  "trustcache",
                                  get_trustcache,
                                  set_trustcache);
    object_class_property_add_str(klass, "dtb-out", get_dtb_out, set_dtb_out);
    object_class_property_set_description(klass,
                                          "dtb-out",
                                          "Write prepared Apple device tree "
                                          "before payload placement");
}

/*
 * The base QOM type owns the complete IPhoneSptmMachine allocation. Derived
 * generation types reuse this storage and only change identification/init
 * selection.
 */
static const TypeInfo sptm_type = {
    .name          = TYPE_IPHONE_SPTM_MACHINE,
    .parent        = TYPE_MACHINE,
    .instance_size = sizeof(IPhoneSptmMachine),
    /* QEMU 11 filters its machine list through target interfaces. */
    .interfaces    = aarch64_machine_interfaces,
    .class_init    = sptm_class_init,
};

/*
 * Give this derived generation its user visible machine description. The
 * common init inspects the runtime QOM type to select the firmware ABI.
 */
static void sptm_a18_class_init(ObjectClass* klass, const void* unused) {
    MACHINE_CLASS(klass)->desc = "iPhone 16 family SPTM/TXM machine";
}

/*
 * Register this generation as a subtype so it inherits the common machine
 * properties and state allocation.
 */
static const TypeInfo sptm_a18_type = {
    .name       = TYPE_IPHONE_SPTM_A18,
    .parent     = TYPE_IPHONE_SPTM_MACHINE,
    .class_init = sptm_a18_class_init,
};

/*
 * Give this derived generation its user visible machine description. The
 * common init inspects the runtime QOM type to select the firmware ABI.
 */
static void sptm_a19_class_init(ObjectClass* klass, const void* unused) {
    MACHINE_CLASS(klass)->desc = "iPhone 17 family SPTM/TXM machine";
}

/*
 * Register this generation as a subtype so it inherits the common machine
 * properties and state allocation.
 */
static const TypeInfo sptm_a19_type = {
    .name       = TYPE_IPHONE_SPTM_A19,
    .parent     = TYPE_IPHONE_SPTM_A18,
    .class_init = sptm_a19_class_init,
};

/*
 * Give this derived generation its user visible machine description. The
 * common init inspects the runtime QOM type to select the firmware ABI.
 */
static void sptm_a20_class_init(ObjectClass* klass, const void* unused) {
    MACHINE_CLASS(klass)->desc = "iPhone 18 family SPTM/TXM machine";
}

/*
 * Register this generation as a subtype so it inherits the common machine
 * properties and state allocation.
 */
static const TypeInfo sptm_a20_type = {
    .name       = TYPE_IPHONE_SPTM_A20,
    .parent     = TYPE_IPHONE_SPTM_A19,
    .class_init = sptm_a20_class_init,
};

/*
 * Register the base before its derived types, allowing QOM to resolve each
 * inheritance relationship during machine lookup.
 */
static void sptm_register_types(void) {
    type_register_static(&sptm_type);
    type_register_static(&sptm_a18_type);
    type_register_static(&sptm_a19_type);
    type_register_static(&sptm_a20_type);
}
/*
 * Arrange type registration during QEMU module initialization, before
 * command-line machine selection.
 */
type_init(sptm_register_types)
