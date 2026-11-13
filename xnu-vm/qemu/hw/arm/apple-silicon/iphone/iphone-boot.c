/*
*
* Loads and places the kernel, trust cache, RAM disk and device tree into
* guest memory. Constructs boot arguments, initializes protected memory ranges
* and starts execution at the XNU kernel entry.
*
* SPDX-License-Identifier: AGPL-3.0-or-later
*/

/* Direct boot iPhone kernel loading, AMCC state and boot arguments. */

#include "qemu/osdep.h"
#include "hw/arm/apple-silicon/mem.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/guest-random.h"
#include "qemu/units.h"
#include "system/address-spaces.h"
#include "target/arm/arm-powerctl.h"
#include "iphone-machine.h"

/* Each plane reports the same protected range in 16 KiB pages. */
#define IPHONE_AMCC_PLANES        4
#define IPHONE_AMCC_PLANE_STRIDE  0x40000
#define IPHONE_AMCC_BOUNDS_OFFSET 0x680
#define IPHONE_PAGE_SHIFT         14
#define IPHONE_PAGE_SIZE          (1ULL << IPHONE_PAGE_SHIFT)

/*
 * Redirect the kernel's lock register description to our RAM backed AMCC
 * aperture. The tree and seeded words must agree about plane count, offsets
 * and page units. This is a boot readback model rather than a
 * cache controller timing implementation.
 */
static void t8101_lock_register_tree(AppleDTNode* tree) {
    AppleDTNode* amcc = iphone_dt_node(tree, "chosen/lock-regs/amcc");
    AppleDTNode* ctrr = iphone_dt_node(amcc, "amcc-ctrr-a");
    const struct {
        const char* name;
        uint32_t    value;
    } aperture[] = {
        {"aperture-count", 1},
        {"aperture-size",  MiB},
        {"plane-count",    IPHONE_AMCC_PLANES},
        {"plane-stride",   IPHONE_AMCC_PLANE_STRIDE},
        /* The RAM-backed status bits stay clear (idle). */
        {"cache-status-reg-offset", 0x600},
        {"cache-status-reg-mask",   0x1f},
        {"cache-status-reg-value",  0},
        {"broadcast-reg-offset",    0x100c0},
        {"broadcast-reg-value",     1},
    }, bounds[] = {
        /* Offsets must match the four words written by iphone_seed_amcc(). */
        {"page-size-shift",        IPHONE_PAGE_SHIFT},
        {"lower-limit-reg-offset", IPHONE_AMCC_BOUNDS_OFFSET},
        {"lower-limit-reg-mask",   UINT32_MAX},
        {"upper-limit-reg-offset", 0x684},
        {"upper-limit-reg-mask",   UINT32_MAX},
        {"enable-reg-offset",      0x688},
        {"enable-reg-mask",        1},
        {"enable-reg-value",       1},
        {"lock-reg-offset",        0x68c},
        {"lock-reg-mask",          1},
        {"lock-reg-value",         1},
    };

    /*
     * Write aperture properties to the AMCC parent and bounds descriptors
     * to its child. The loader writes the page numbers to guest memory.
     */
    for (size_t i = 0; i < G_N_ELEMENTS(aperture); ++i)
        apple_dt_set_prop_u32(amcc, aperture[i].name, aperture[i].value);

    apple_dt_set_prop_u64(amcc, "aperture-phys-addr", IPHONE_AMCC_BASE);
    for (size_t i = 0; i < G_N_ELEMENTS(bounds); ++i)
        apple_dt_set_prop_u32(ctrr, bounds[i].name, bounds[i].value);
}

/*
 * Supply internally consistent direct boot nonce/hash metadata expected by
 * the iOS 16 VM path. It is generated boot metadata and does not constitute
 * an Apple ticket or hardware attestation.
 */
static void ios16_manifest_tree(AppleDTNode* chosen) {
    /*
     * The nonce is 256 bits. BNCH is its 384-bit SHA-384 digest, so the two
     * property lengths intentionally differ.
     */
    uint8_t nonce[32], digest[48];

    gsize      digest_size = sizeof(digest);
    GChecksum* checksum    = g_checksum_new(G_CHECKSUM_SHA384);

    /*
     * Read the nonce from QEMU's guest RNG and hash the exported bytes.
     * Seeded runs and replay can repeat this value.
     */
    qemu_guest_getrandom_nofail(nonce, sizeof(nonce));
    g_checksum_update(checksum, nonce, sizeof(nonce));
    /*
     * Finish the fixed size digest before releasing the temporary checksum
     * object.
     */
    g_checksum_get_digest(checksum, digest, &digest_size);
    g_checksum_free(checksum);
    apple_dt_set_prop(chosen, "boot-nonce", sizeof(nonce), nonce);
    apple_dt_set_prop(iphone_dt_node(chosen, "manifest-properties"), "BNCH",
                      sizeof(digest), digest);
}

/*
 * arm_set_cpu_on() queues work on the target vCPU. A synchronous check
 * on the same FIFO runs after the queues work, before the machine is ready
 * for a debugger. Otherwise a paused start can expose reset PC/x0 or
 * overwrite a debugger's first register edits with the late power-on.
 */
static void iphone_check_boot_cpu(CPUState* cs, run_on_cpu_data data) {
    const AppleBootInfo* info = data.host_ptr;
    ARMCPU*              cpu  = ARM_CPU(cs);

    if (cpu->power_state != PSCI_ON || cpu->env.pc != info->kern_entry ||
        cpu->env.xregs[0] != info->kern_boot_args_addr) {
        error_report("Boot CPU did not receive the kernel entry and arguments");
        exit(1);
    }
}

/* The AMCC exposes inclusive 16 KiB page numbers relative to guest DRAM. */
static void iphone_seed_amcc(IPhoneMachineState* s,
                             uint64_t            start,
                             uint64_t            end) {
    uint64_t last = (end - 1) >> IPHONE_PAGE_SHIFT;
    uint32_t registers[4];

    if (last > UINT32_MAX) {
        error_report("Kernel range exceeds the AMCC page registers");
        exit(1);
    }

    registers[0] = cpu_to_le32(start >> IPHONE_PAGE_SHIFT);
    registers[1] = cpu_to_le32(last);
    registers[2] = cpu_to_le32(1); /* Enabled */
    registers[3] = cpu_to_le32(1); /* Locked */

    for (unsigned plane = 0; plane < IPHONE_AMCC_PLANES; ++plane) {
        hwaddr base_addr = IPHONE_AMCC_BASE + plane * IPHONE_AMCC_PLANE_STRIDE;

        apple_boot_write(&address_space_memory,
                         base_addr + IPHONE_AMCC_BOUNDS_OFFSET,
                         registers,
                         sizeof(registers),
                         "AMCC registers");
    }
    if (s->soc->generation == IPHONE_A11) {
        /* The iOS 11 mcc interface exposes only the two bounds words. */
        apple_boot_write(&address_space_memory,
                         IPHONE_AMCC_BASE + 0x7e4,
                         registers,
                         2 * sizeof(registers[0]),
                         "MCC bounds");
    }
}

/*
 * Lay out the prepared kernel, trust cache, RAM disk, boot arguments and DT
 * in guest RAM, then start the bootstrap CPU at the kernel entry. This
 * direct kernel path supplies the bootloader handoff data omitted by the
 * minimal board.
 */
static void iphone_boot(IPhoneMachineState* s) {
    MachineState* machine = MACHINE(s);
    /* Keep all resolved physical locations together for the boot argument
     * handoff.
     */
    AppleBootInfo* info   = &s->boot;
    AppleDTNode*   chosen = iphone_dt_node(s->tree, "chosen");
    AppleDTNode*   map    = iphone_dt_node(chosen,  "memory-map");
    AppleDTProp*   prop;
    /* Headless serial boot: framebuffer dimensions/address remain zero. */
    AppleVideoArgs video = {0};
    /* The Mach-O loader returns virtual bounds. Subtract `low` when converting
     * offsets into our physical DRAM placement.
     */
    vaddr low, high, ro_lower, ro_upper;
    hwaddr next, boot_end;
    uint64_t protected_start;
    uint8_t* blob;

    /*
     * Device creation may have finalized parts of the tree. Reopen it before
     * pruning/setting boot properties.
     */
    apple_dt_unfinalise(s->tree);
    /*
     * Software-generation gating also covers the A15 iPhone 14 models: they
     * need the iOS 16 VM metadata despite retaining A15 hardware interfaces.
     */
    if (s->soc->ios_major >= 16) {
        ios16_manifest_tree(chosen);
        apple_dt_set_prop_u32(iphone_dt_node(s->tree, "defaults"),
                              "vmm-present", 1);
    }
    /*
     * Later kernels also consume this lock register description on A13. The
     * shared aperture is already allocated and seeded below for every board.
     * Publish its matching layout rather than leaving iOS 15 on A13 with an
     * incomplete firmware node. Earlier A13 trees omit that interface
     * entirely, so preserve them without introducing a new lock register
     * node.
     */
    if (s->soc->generation  >= IPHONE_A14 ||
        (s->soc->generation == IPHONE_A13 &&
         apple_dt_get_node(s->tree, "chosen/lock-regs/amcc")))
        t8101_lock_register_tree(s->tree);
    if (s->soc->generation >= IPHONE_A15)
        iphone_dt_set_nvram(chosen, IPHONE_NVRAM_BANKED);
    else if (s->soc->generation == IPHONE_A14)
        iphone_dt_set_nvram(chosen, IPHONE_NVRAM_COMMON);
    /*
     * Measure the kernel's overall and read-only virtual extents before
     * loading so physical placements and protection readbacks use one
     * consistent origin.
     */
    apple_boot_get_kc_bounds(s->kernel,
                             NULL,
                             &low,
                             &high,
                             &ro_lower,
                             &ro_upper);
    /* Reserve one MiB of headroom and one page for the boot arguments. */
    if (machine->ram_size >  UINT64_MAX - IPHONE_DRAM_BASE ||
        machine->ram_size <= MiB + IPHONE_PAGE_SIZE        ||
        high <= low                                        ||
        high - low > QEMU_ALIGN_DOWN(machine->ram_size - MiB - IPHONE_PAGE_SIZE,
                                     IPHONE_PAGE_SIZE)) {
        error_report("Kernel extent exceeds guest RAM");
        exit(1);
    }
    if (ro_lower < low || ro_upper <= ro_lower || ro_upper > high) {
        error_report("Invalid read-only kernel range");
        exit(1);
    }
    boot_end        = IPHONE_DRAM_BASE + machine->ram_size - MiB;
    protected_start = ro_lower - low;
    info->dram_base = IPHONE_DRAM_BASE;
    info->dram_size = machine->ram_size;
    /*
     * Create required memory map slots before the loader fills them, using
     * the same parsed kernel that will be placed in RAM.
     */
    apple_boot_allocate_segment_records(map, s->kernel);
    /*
     * Load the prepared Mach-O at the selected physical base with 0
     * additional slide. The returned entry is the physical handoff address,
     * this function does not apply any separate kernel instruction patches
     * required.
     */
    info->kern_entry = apple_boot_load_macho(s->kernel,
                                             &address_space_memory,
                                             map,
                                             IPHONE_DRAM_BASE,
                                             0);
    if (info->kern_entry < IPHONE_DRAM_BASE ||
        info->kern_entry - IPHONE_DRAM_BASE >= high - low) {
        error_report("Kernel entry is outside the loaded image");
        exit(1);
    }
    /*
     * This init-done notifier runs once. All segment data now resides in the
     * guest RAM. The header may be inside the memory map allocation.
     * This frees its base, not the kernel's __TEXT region.
     */
    g_free(apple_boot_get_macho_buffer(s->kernel));
    s->kernel = NULL;
    /*
     * The next free physical page follows the complete kernel VM span,
     * including BSS and segment gaps.
     */
    next = IPHONE_DRAM_BASE + ROUND_UP_16K(high - low);
    /* Extend the protected range to cover the padded trust cache. */
    if (s->trustcache_filename) {
        g_autofree uint8_t* cache =
            apple_boot_load_trustcache_file(s->trustcache_filename,
                                            &info->trustcache_size);

        if (info->trustcache_size > protected_start) {
            error_report("Trust cache does not fit below the kernel");
            exit(1);
        }
        protected_start      -= info->trustcache_size;
        info->trustcache_addr = IPHONE_DRAM_BASE + protected_start;
        apple_boot_write(&address_space_memory,
                         info->trustcache_addr, cache,
                         info->trustcache_size, "trust cache");
        apple_boot_set_range(map, "TrustCache",
                             info->trustcache_addr,
                             info->trustcache_size);
    }
    iphone_seed_amcc(s, protected_start, ro_upper - low);
    /*
     * Place the optional RAM disk after the kernel. Publish its payload
     * length and round up to a 16 KiB boundary for the next object.
     */
    if (machine->initrd_filename) {
        info->ramdisk_addr = next;
        info->ramdisk_size =
            apple_boot_load_ramdisk_direct(machine->initrd_filename,
                                           &address_space_memory,
                                           next,
                                           boot_end - IPHONE_PAGE_SIZE);
        next += ROUND_UP_16K(info->ramdisk_size);
        apple_boot_set_range(map, "RAMDisk",
                             info->ramdisk_addr,
                             info->ramdisk_size);
    }
    /*
     * Reserve one page for boot arguments before reserving the serialized
     * device tree extent.
     */
    info->kern_boot_args_addr = next;
    next                     += IPHONE_PAGE_SIZE;
    info->device_tree_addr    = next;

    /*
     * The minimal platform does not supply a suspend/resume hardware path,
     * thus advertise that constraint explicitly.
     */
    apple_dt_set_prop_null(s->tree, "no-suspend");
    /*
     * The board has no calendar RTC. The tested kernels can still wait
     * for the RTC service only when `no-rtc` is present. Add the same empty
     * RTC marker as the monitor board, without MMIO or interrupt properties.
     * The architectural timer continues to run independently.
     * The device filter has already removed any original root level RTC node.
     */
    apple_dt_set_prop_null(s->tree, "no-rtc");
    apple_dt_node_new(s->tree,      "rtc");
    /*
     * Only this explicit machine property changes root policy metadata.
     * Require an actual initrd before selecting the generic direct boot
     * RAM disk policy.
     */
    if (s->development_ramdisk) {
        if (!machine->initrd_filename) {
            error_report("development-ramdisk requires an explicit RAM disk");
            exit(1);
        }
        /* Direct kernel boot has no image authentication platform service. */
        apple_dt_del_prop_named(s->tree, "secure-root-prefix");
        info_report("Development RAM disk boot uses a generic root policy");
    }
    /*
     * Export the 24 MHz platform clock and chosen SoC/board identity used by
     * these firmware trees. CPU timer reads still use their architectural
     * counter implementation.
     */
    apple_dt_set_prop_u32(s->tree, "clock-frequency", 24000000);
    apple_dt_set_prop_str(s->tree, "platform-name",   s->soc->platform);
    apple_boot_set_range(iphone_dt_node(s->tree, "memory"), "reg",
                         info->dram_base,
                         info->dram_size);
    apple_dt_set_prop_u32(chosen, "chip-id",  s->soc->chip_id);
    apple_dt_set_prop_u32(chosen, "board-id", s->board_id);
    /*
     * These chosen node boot status fields describe the synthetic boot
     * handoff. They are metadata, not execution of missing physical security
     * hardware.
     */
    apple_dt_set_prop_u32(chosen, "chip-epoch",                     1);
    apple_dt_set_prop_u32(chosen, "security-domain",                1);
    apple_dt_set_prop_u32(chosen, "effective-production-status-ap", 1);
    apple_dt_set_prop_u32(chosen, "effective-security-mode-ap",     1);
    apple_dt_set_prop_u32(chosen, "certificate-production-status",  1);
    apple_dt_set_prop_u32(chosen, "certificate-security-mode",      1);
    /*
     * Use a stable synthetic chip identifier for this reproducible VM
     * profile instead of an identifier read from a physical phone.
     */
    apple_dt_set_prop_u64(chosen, "unique-chip-id",   0x1122334455667788ULL);
    apple_dt_set_prop_str(chosen, "firmware-version", s->soc->firmware_version);
    apple_dt_set_prop_u64(chosen, "dram-base",        IPHONE_DRAM_BASE);
    apple_dt_set_prop_u64(chosen, "dram-size",        machine->ram_size);
    /*
     * Refresh an existing entropy property in place which retains the firmware
     * tree's expected length.
     */
    prop = apple_dt_get_prop(chosen, "random-seed");
    if (prop)
        qemu_guest_getrandom_nofail(prop->data, prop->len);

    /*
     * Round the serialized size up to a 16 KiB page boundary. After all
     * property changes.
     */
    info->device_tree_size = ROUND_UP_16K(apple_dt_finalise(s->tree));
    /* Account for the final tree size before serializing into
     *  the guests' RAM. */
    if (next > boot_end || info->device_tree_size > boot_end - next) {
        error_report("Kernel and boot data exceeds the guests\' RAM");
        exit(1);
    }
    /*
     * Allocate the full padded tree extent as 0's, preventing uninitialized
     * host bytes from becoming visible in the guests' RAM.
     */
    blob = g_malloc0(info->device_tree_size);
    apple_dt_serialise(s->tree, blob);
    apple_boot_write(&address_space_memory,
                     info->device_tree_addr, blob,
                     info->device_tree_size, "device tree");
    /*
     * Only the serialized guest copy is needed after placement. The parsed
     * tree remains available to the machine.
     */
    g_free(blob);
    next += info->device_tree_size;
    /* Round the first free address for the boot ABI. */
    info->top_of_kernel_data_pa = ROUND_UP_16K(next);
    /*
     * All profiles here use XNU's revision 2 boot arguments. Convert the
     * device tree address to a kernel virtual address relative to the start of
     * DRAM.
     * See `struct boot_args`:
     * https://github.com/apple/darwin-xnu/blob/main/pexpert/pexpert/arm64/boot.h
     */
    apple_boot_setup_bootargs(s->soc->ios_major << 16,
                              &address_space_memory,
                              info->kern_boot_args_addr,
                              low,
                              IPHONE_DRAM_BASE,
                              machine->ram_size,
                              info->top_of_kernel_data_pa,
                              low + info->device_tree_addr - IPHONE_DRAM_BASE,
                              info->device_tree_size,
                              &video,
                              machine->kernel_cmdline,
                              machine->ram_size);
    info_report("%s kernel entry 0x%" PRIx64 ", boot args 0x%" PRIx64,
                s->soc->display_name,
                info->kern_entry,
                info->kern_boot_args_addr);
    /*
     * Reset every instantiated CPU before the explicit bootstrap handoff.
     * Private register callbacks can then see their defined initial values.
     */
    for (int i = 0; i < machine->smp.cpus; ++i)
        cpu_reset(CPU(s->cpus[i]));
    /*
     * Start CPU zero in AArch64 EL1 with the physical boot argument pointer
     * passed as the entry argument. The inherited CPU/PSCI support handles its
     * power-on state.
     */
    int status = arm_set_cpu_on(s->cpus[0]->parent_obj.mp_affinity,
                                info->kern_entry,
                                info->kern_boot_args_addr,
                                1,
                                true);
    if (status != QEMU_ARM_POWERCTL_RET_SUCCESS) {
        error_report("Cannot start boot CPU (power-on status %d)", status);
        exit(1);
    }
    run_on_cpu(CPU(s->cpus[0]),
               iphone_check_boot_cpu,
               RUN_ON_CPU_HOST_PTR(info));
}

/*
 * Defer the boot load until all machine RAM/device mappings are installed.
 * container_of() recovers the owning machine from its embedded notifier.
 */
void iphone_init_done(Notifier* notifier, void* data) {
    IPhoneMachineState* s = container_of(notifier,
                                         IPhoneMachineState,
                                         init_done);

    iphone_boot(s);
}
