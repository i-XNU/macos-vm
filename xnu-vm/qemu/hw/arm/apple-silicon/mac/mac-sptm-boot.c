/*
 * Implements the SPTM boot process, including parsing and loading the kernel,
 * SPTM and TXM Mach-O images, configuring protected memory regions, preparing
 * boot arguments and transferring execution to SPTM.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Mac SPTM image loading, protected ranges and monitor handoff. */

#include "qemu/osdep.h"
#include "hw/arm/apple-silicon/boot.h"
#include "hw/arm/apple-silicon/mem.h"
#include "qemu/bswap.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "system/address-spaces.h"
#include "../sptm.h"
#include "../sptm-cpu.h"
#include "mac-machine.h"
#include "mac-sptm.h"

/* The monitor's boot VA encodes its DRAM offset in the low 36 bits. */
#define SPTM_BOOT_VA_MASK       ((1ULL << 36) - 1)
#define SPTM_ARM64_CPU_TYPE     0x0100000c
#define SPTM_ARM_THREAD_STATE64 6

typedef struct MacSPTMImage {
    const char* filename;
    FILE*       stream; /* Open until the final segment has been placed. */
    uint8_t*    bytes;  /* Header and commands, or the whole fallback image. */
    GArray*     segments;
    uint64_t    base;
    uint64_t    entry;
    bool        entry_mapped;
} MacSPTMImage;

enum { KERNEL_IMAGE, TXM_IMAGE, SPTM_IMAGE };

typedef struct MacSPTMRegion {
    const char* name;
    unsigned    image;
    const char* segments[3];
} MacSPTMRegion;

enum {
    TXM_RO,
    TXM_RX,
    TXM_BX,
    TRUST_CACHE,
    KERNEL_RX,
    KERNEL_BX,
    KERNEL_RO,
    KERNEL_RS,
    DEVICE_TREE,
    SPTM_RO,
    SPTM_RX,
    SPTM_RW,
    SPTM_LINKEDIT,
    TXM_RW,
    TXM_LINKEDIT,
    KERNEL_RW,
    KERNEL_LINKEDIT,
    CL4_DUMMY,
    BOOT_ARGS,
    REGION_COUNT,
};

/*
 * iBoot places these regions in the order SPTM maps them. Entries with no
 * Mach-O segments are populated separately or reserved for boot data.
 */
static const MacSPTMRegion regions[REGION_COUNT] = {
    [TXM_RO]          = { "TXM-ro",    TXM_IMAGE,    { "__TEXT",      "__DATA_CONST" } },
    [TXM_RX]          = { "TXM-rx",    TXM_IMAGE,    { "__TEXT_EXEC" } },
    [TXM_BX]          = { "TXM-bx",    TXM_IMAGE,    { "__TEXT_BOOT_EXEC" } },
    [TRUST_CACHE]     = { "TrustCache" },
    [KERNEL_RX]       = { "BootKC-rx", KERNEL_IMAGE, { "__TEXT_EXEC" } },
    [KERNEL_BX]       = { "BootKC-bx", KERNEL_IMAGE, { "__TEXT_BOOT_EXEC" } },
    [KERNEL_RO]       = { "BootKC-ro", KERNEL_IMAGE, { "__TEXT",      "__PRELINK_TEXT", "__DATA_CONST" } },
    [KERNEL_RS]       = { "BootKC-rs", KERNEL_IMAGE, { "__DATA_SPTM" } },
    [DEVICE_TREE]     = { "DeviceTree" },
    [SPTM_RO]         = { "SPTM-ro",   SPTM_IMAGE,   { "__TEXT",      "__DATA_CONST", "__LATE_CONST" } },
    [SPTM_RX]         = { "SPTM-rx",   SPTM_IMAGE,   { "__TEXT_EXEC", "__LAST" } },
    [SPTM_RW]         = { "SPTM-rw",   SPTM_IMAGE,   { "__DATA",      "__BOOTDATA" } },
    [SPTM_LINKEDIT]   = { "SPTM-le",   SPTM_IMAGE,   { "__LINKEDIT" } },
    [TXM_RW]          = { "TXM-rw",    TXM_IMAGE,    { "__DATA" } },
    [TXM_LINKEDIT]    = { "TXM-le",    TXM_IMAGE,    { "__LINKEDIT" } },
    [KERNEL_RW]       = { "BootKC-rw", KERNEL_IMAGE, { "__PRELINK_INFO","__DATA" } },
    [KERNEL_LINKEDIT] = { "BootKC-le", KERNEL_IMAGE, { "__LINKEDIT" } },
    [CL4_DUMMY]       = { "CL4-dummypage" },
    [BOOT_ARGS]       = { "BootArgs" },
};

static MacSPTMImage mac_sptm_read_image(const char* filename) {
    uint32_t commands, command_bytes;
    struct stat st;

    MacSPTMImage image = { .filename = filename, .base = UINT64_MAX };

    size_t size, offset = sizeof(MachoHeader64), end;
    bool   have_entry   = false;

    g_autoptr(GError) err = NULL;

    /*
     * The layout needs only the header and load commands. Keep the same
     * file open until the segments have been placed in guest RAM. Preserve
     * the buffered path for streams and offsets not representable by fseek.
     */
    if (stat(filename, &st) == 0 &&
        S_ISREG(st.st_mode)      &&
        st.st_size > 0           &&
        st.st_size <= LONG_MAX) {
        image.stream = fopen(filename, "rb");
        if (!image.stream || fstat(fileno(image.stream), &st) < 0) {
            error_report("Mac SPTM boot: cannot open '%s': %s", filename,
                         strerror(errno));
            exit(1);
        }

        mac_sptm_require(S_ISREG(st.st_mode) &&
                         st.st_size > 0      &&
                         st.st_size <= LONG_MAX,
                         "invalid image size or type");

        size        = st.st_size;
        image.bytes = g_malloc(offset);
        mac_sptm_require(fread(image.bytes, 1, offset, image.stream) == offset,
                         "truncated Mach-O header");
    }
    else if (!g_file_get_contents(filename, (char**)&image.bytes, &size, &err)) {
        error_report("Mac SPTM boot: %s", err->message);
        exit(1);
    }

    mac_sptm_require(size >= offset                                    &&
                     ldl_le_p(image.bytes)     == MACH_MAGIC_64        &&
                     ldl_le_p(image.bytes + 4) == SPTM_ARM64_CPU_TYPE,
                     "expected a decoded ARM64 Mach-O image");

    /* Walk load commands within the header's declared command area. */
    commands      = ldl_le_p(image.bytes + 16);
    command_bytes = ldl_le_p(image.bytes + 20);
    mac_sptm_require(command_bytes <= size - offset, "truncated load commands");
    mac_sptm_require(commands                      &&
                     commands <= command_bytes / 8 &&
                     command_bytes % 8 == 0,
                     "invalid Mach-O command table");

    end = offset + command_bytes;
    if (image.stream) {
        image.bytes = g_try_realloc(image.bytes, end);
        mac_sptm_require(image.bytes, "cannot allocate Mach-O command table");
        mac_sptm_require(fread(image.bytes + offset, 1,
                               command_bytes, image.stream) == command_bytes,
                         "cannot read Mach-O load commands");
    }

    image.segments = g_array_new(false, false, sizeof(MachoSegmentCommand64));
    for (unsigned i = 0; i < commands; ++i) {
        mac_sptm_require(end - offset >= 8, "truncated Mach-O load command");

        const uint8_t* command = image.bytes + offset;
        uint32_t       kind    = ldl_le_p(command);
        uint32_t       length  = ldl_le_p(command + 4);

        mac_sptm_require(length >= 8            &&
                         length <= end - offset &&
                         length % 8 == 0,
                         "invalid Mach-O load-command length");

        if (kind == LC_SEGMENT_64) {
            MachoSegmentCommand64 segment;

            mac_sptm_require(length >= sizeof(segment), "truncated segment");
            memcpy(&segment, command, sizeof(segment));

            segment.vmaddr   = le64_to_cpu(segment.vmaddr);
            segment.vmsize   = le64_to_cpu(segment.vmsize);
            segment.fileoff  = le64_to_cpu(segment.fileoff);
            segment.filesize = le64_to_cpu(segment.filesize);
            segment.initprot = le32_to_cpu(segment.initprot);
            segment.nsects   = le32_to_cpu(segment.nsects);

            mac_sptm_require(segment.nsects <=
                             (length - sizeof(segment)) / sizeof(MachoSection64),
                             "truncated Mach-O section table");

            /* Check file reads and guest extents before planning the layout. */
            mac_sptm_require(segment.fileoff  <= size                   &&
                             segment.filesize <= size - segment.fileoff &&
                             segment.filesize <= segment.vmsize         &&
                             segment.vmsize   <= 8 * GiB                &&
                             segment.vmsize   <= UINT64_MAX - segment.vmaddr,
                             "invalid Mach-O segment extent");

            image.base = MIN(image.base, segment.vmaddr);
            g_array_append_val(image.segments, segment);
        }
        else if (kind == LC_UNIXTHREAD) {
            /* The PC follows x0-x28, FP, LR and SP in ARM_THREAD_STATE64. */
            const unsigned state_words = 68;
            const unsigned pc_offset   = 16 + 32 * sizeof(uint64_t);

            mac_sptm_require(!have_entry, "duplicate Mach-O entry point");
            mac_sptm_require(length >= 16 + state_words * sizeof(uint32_t)     &&
                             ldl_le_p(command + 8)  == SPTM_ARM_THREAD_STATE64 &&
                             ldl_le_p(command + 12) == state_words,
                             "invalid ARM_THREAD_STATE64 command");

            image.entry = ldq_le_p(command + pc_offset);
            have_entry  = true;
        }
        offset += length;
    }
    mac_sptm_require(offset == end && image.segments->len,
                     "invalid Mach-O command table or missing segments");
    mac_sptm_require(have_entry && image.entry % 4 == 0,
                     "missing or unaligned ARM64 entry point");

    return image;
}

static const MachoSegmentCommand64* mac_sptm_segment(const MacSPTMImage* image,
                                                     const char*         name) {
    const MachoSegmentCommand64* match = NULL;

    for (unsigned i = 0; i < image->segments->len; ++i) {
        const MachoSegmentCommand64* segment =
            &g_array_index(image->segments, MachoSegmentCommand64, i);

        if (!strncmp(segment->segname, name, sizeof(segment->segname))) {
            if (match) {
                error_report("Mac SPTM boot: duplicate segment %s in '%s'",
                             name, image->filename);
                exit(1);
            }
            match = segment;
        }
    }

    if (!match) {
        error_report("Mac SPTM boot: missing segment %s in '%s'",
                     name, image->filename);
        exit(1);
    }

    return match;
}

typedef struct MacSPTMPlan {
    const MachoSegmentCommand64* segments[ARRAY_SIZE(regions[0].segments)];
    unsigned                     count;
} MacSPTMPlan;

/* Resolve each segment once so sizing and copying use the same layout. */
static void mac_sptm_plan_images(MacSPTMImage* images,
                                 MacSPTMPlan*  plans,
                                 hwaddr*       length) {
    hwaddr monitor_offset = 0;

    for (unsigned i = 0; i < REGION_COUNT; ++i) {
        const MacSPTMRegion* region = &regions[i];
        MacSPTMImage*        image  = &images[region->image];

        for (unsigned j = 0; j < ARRAY_SIZE(region->segments) &&
                                 region->segments[j]; ++j) {
            const MachoSegmentCommand64* seg  =
                mac_sptm_segment(image, region->segments[j]);
            hwaddr size = ROUND_UP_16K(seg->vmsize);

            /* SPTM runs at its linked offsets before enabling translation. */
            if (region->image == SPTM_IMAGE) {
                mac_sptm_require(seg->vmaddr - image->base == monitor_offset,
                                 "noncontiguous monitor segments");
                monitor_offset += size;
            }

            if (image->entry >= seg->vmaddr &&
                image->entry - seg->vmaddr < seg->vmsize) {
                uint64_t offset = image->entry - seg->vmaddr;

                /* The whole first instruction must come from the file. */
                mac_sptm_require(!image->entry_mapped              &&
                                 (seg->initprot & VM_PROT_EXECUTE) &&
                                 offset + 4 <= seg->filesize,
                                 "invalid Mach-O entry segment");
                image->entry_mapped = true;
            }

            plans[i].segments[plans[i].count++] = seg;
            length[i] += size;
        }
    }
}

static void mac_sptm_write(hwaddr addr, const void* data, size_t size) {
    mac_sptm_require(address_space_write(&address_space_memory,
                                         addr,
                                         MEMTXATTRS_UNSPECIFIED,
                                         data,
                                         size) == MEMTX_OK,
                     "cannot write a boot region to guest memory");
}

static void mac_sptm_load_segment(const MacSPTMImage*          image,
                                  hwaddr                       addr,
                                  const MachoSegmentCommand64* segment) {
    size_t size = segment->filesize;
    hwaddr tail = ROUND_UP_16K(segment->vmsize) - size;

    if (size && image->stream) {
        /* BootKC's physical segment order differs from its file order. */
        mac_sptm_require(fseek(image->stream, segment->fileoff, SEEK_SET) == 0,
                         "cannot seek to Mach-O segment");
        mac_sptm_require(mac_read_ram(image->stream, addr, size),
                         "cannot load Mach-O segment into guest RAM");
    }
    else if (size)
        mac_sptm_write(addr, image->bytes + segment->fileoff, size);

    /* A reused RAM backend may contain stale BSS or page padding. */
    if (tail) {
        mac_sptm_require(address_space_set(&address_space_memory,
                                           addr + size,
                                           0,
                                           tail,
                                           MEMTXATTRS_UNSPECIFIED) == MEMTX_OK,
                                           "cannot zero Mach-O segment tail");
    }
}

static void mac_sptm_prepare_amcc(AppleDTNode* tree, unsigned sptm_version) {
    static const char* const banks[] = {
        "amcc-ctrr-a",
        "amcc-ctrr-b",
        "amcc-ctrr-c",
        "amcc-ctrr-d",
    };

    AppleDTNode* amcc = mac_dt_node(tree, "chosen/lock-regs/amcc");

    /* Describe the RAM backed lock registers that SPTM will access. */
    allocate_ram(get_system_memory(),
                 "mac.sptm-amcc",
                 SPTM_AMCC_BASE,
                 SPTM_PAGE_SIZE,
                 0);
    apple_dt_set_prop_u64(amcc, "aperture-phys-addr", SPTM_AMCC_BASE);
    sptm_amcc_describe(amcc);
    for (unsigned i = 0; i < ARRAY_SIZE(banks); ++i) {
        AppleDTNode* bank = mac_dt_node(amcc, banks[i]);

        sptm_amcc_describe_bank(bank, i, sptm_version);
    }
}

static void mac_sptm_seed_amcc(MacSPTM*      sptm,
                               hwaddr        dram,
                               const hwaddr* address,
                               const hwaddr* size) {
    /* The handoff describes different protected ranges for each active bank. */
    hwaddr kernel_end = address[KERNEL_RS] + size[KERNEL_RS];
    struct {
        unsigned bank;
        hwaddr   first, last;
    }
    ranges[] = {
        { 0, address[KERNEL_RX],   kernel_end                       - 0x1000 },
        { 2, address[DEVICE_TREE], address[SPTM_RX] + size[SPTM_RX] - 0x1000 },
        { 3, address[TXM_RO],      kernel_end                       - 1 },
    };

    for (unsigned i = 0; i < ARRAY_SIZE(ranges); ++i) {
        unsigned bank = ranges[i].bank;
        hwaddr   regs = SPTM_AMCC_BASE + bank * SPTM_AMCC_BANK_STRIDE;
        /* AMCC exposes DRAM offsets while the CPU uses physical addresses. */
        uint32_t first = cpu_to_le32(ranges[i].first - dram);
        uint32_t last  = cpu_to_le32(ranges[i].last  - dram);

        sptm_cpu_bounds(sptm->registers,
                        bank,
                        ranges[i].first,
                        ranges[i].last);
        mac_sptm_write(regs + SPTM_AMCC_LOWER, &first, sizeof(first));
        mac_sptm_write(regs + SPTM_AMCC_UPPER, &last,  sizeof(last));
    }
}

void mac_sptm_boot(MachineState* machine,
                   MacSPTM*      sptm,
                   ARMCPU*       cpu,
                   AppleDTNode*  tree,
                   hwaddr        dram,
                   const char*   trustcache) {
    static const char* const names[] = {
        "BootKC",
        "TXM",
        "SPTM"
    };
    static const char* const absent[] = {
        "AuxKC-ro",
        "AuxKC-rx",
        "CL4-ro",
        "CL4-rx",
        "CL4-rw",
        "CL4-le",
        "CL4-virt",
        "CL4-entry",
        "SPTM-rm",
    };
    MacSPTMImage images[] = {
        mac_sptm_read_image(machine->kernel_filename),
        mac_sptm_read_image(sptm->txm),
        mac_sptm_read_image(sptm->sptm),
    };

    AppleVideoArgs video  = { 0 };
    AppleDTNode*   map    = mac_dt_node(tree, "chosen/memory-map");
    hwaddr         base   = images[KERNEL_IMAGE].base & ~SPTM_BOOT_VA_MASK;
    hwaddr         anchor = images[SPTM_IMAGE].base   & SPTM_BOOT_VA_MASK;

    MacSPTMPlan plans[REGION_COUNT]    = { 0 };
    hwaddr      address[REGION_COUNT],
                length[REGION_COUNT]   = { 0 };

    hwaddr dram_limit = dram + machine->ram_size;

    hwaddr tree_size, tree_addr, cursor, ramdisk_size, tree_length, prefix = 0;

    g_autofree uint8_t* trust      = NULL;
    g_autofree uint8_t* serialized = NULL;

    /* Reset before seeding the register and memory state for the handoff. */
    cpu_reset(CPU(cpu));
    if (sptm->version >= 26)
        sptm_cpu_dram(sptm->registers, dram, machine->ram_size);

    mac_sptm_prepare_devices(machine, tree);
    mac_sptm_prepare_amcc(tree, sptm->version);
    mac_sptm_plan_images(images, plans, length);
    for (unsigned i = 0; i < REGION_COUNT; ++i)
        mac_dt_set_range(map, regions[i].name, 0, 0);

    /* Keep the linked virtual bases and entry points for the monitor. */
    for (unsigned i = 0; i < ARRAY_SIZE(images); ++i) {
        g_autofree char* virt  = g_strdup_printf("%s-virt",  names[i]);
        g_autofree char* entry = g_strdup_printf("%s-entry", names[i]);

        if (!images[i].entry_mapped) {
            error_report("Mac SPTM boot: %s entry outside loaded segments "
                         "in '%s'", names[i], images[i].filename);
            exit(1);
        }

        mac_dt_set_range(map, virt,  images[i].base,  0);
        mac_dt_set_range(map, entry, images[i].entry, 0);
    }

    for (unsigned i = 0; i < ARRAY_SIZE(absent); ++i)
        /* SPTM expects these records even when their images are absent. */
        mac_dt_set_range(map, absent[i], UINT64_MAX, UINT64_MAX);

    mac_dt_set_range(map, "RAMDisk", 0, 0);
    mac_dt_set_range(map, "slide",   0, 0);

    /* Measure the tree with all map keys present, then fill in addresses. */
    tree_size = ROUND_UP_16K(mac_dt_finalise(tree));
    apple_dt_unfinalise(tree);
    trust = apple_boot_load_trustcache_file(trustcache, &length[TRUST_CACHE]);

    /* Reserve the leading firmware page before the serialized tree. */
    length[DEVICE_TREE] = tree_size + SPTM_PAGE_SIZE;
    length[CL4_DUMMY]   = SPTM_PAGE_SIZE;
    length[BOOT_ARGS]   = SPTM_PAGE_SIZE;
    for (unsigned i = 0; i < SPTM_RO; ++i) {
        mac_sptm_require(length[i] <= anchor - prefix,
                         "boot regions exceed space before the monitor");
        prefix += length[i];
    }

    mac_sptm_require(anchor % SPTM_PAGE_SIZE == 0, "unaligned monitor base");
    mac_sptm_require(anchor < machine->ram_size,
                     "monitor image layout exceeds the configured DRAM window");

    /* Check every reservation before copying any part of the images. */
    cursor = dram + anchor - prefix;
    for (unsigned i = 0; i < REGION_COUNT; ++i) {
        mac_sptm_require(length[i] <= dram_limit - cursor,
                         "boot images exceed guest memory");
        address[i] = cursor;
        mac_dt_set_range(map, regions[i].name, cursor, length[i]);
        cursor += length[i];
    }

    /* The last protected region ends at SPTM-rx. AMCC offsets are 32-bit. */
    mac_sptm_require(address[SPTM_RX] + length[SPTM_RX] - dram <= 4 * GiB,
                     "protected regions exceed the AMCC register range");
    mac_sptm_write(address[TRUST_CACHE], trust, length[TRUST_CACHE]);

    for (unsigned i = 0; i < REGION_COUNT; ++i) {
        const MacSPTMImage* image = &images[regions[i].image];
        hwaddr              dest  = address[i];

        for (unsigned j = 0; j < plans[i].count; ++j) {
            const MachoSegmentCommand64* segment = plans[i].segments[j];

            mac_sptm_load_segment(image, dest, segment);
            dest += ROUND_UP_16K(segment->vmsize);
        }
    }

    mac_sptm_seed_amcc(sptm, dram, address, length);
    /* Only scalar entry and base addresses are needed after placement. */
    for (unsigned i = 0; i < ARRAY_SIZE(images); ++i) {
        if (images[i].stream)
            fclose(images[i].stream);
        g_array_unref(images[i].segments);
        g_free(images[i].bytes);
    }

    ramdisk_size = mac_load_ramdisk(machine->initrd_filename,
                                    cursor,
                                    dram_limit);
    mac_dt_set_range(map, "RAMDisk", cursor, ramdisk_size);
    cursor     += ROUND_UP_16K(ramdisk_size);
    tree_addr   = address[DEVICE_TREE] + SPTM_PAGE_SIZE;
    mac_sptm_require(tree_addr - dram <= UINT64_MAX - base,
                     "device tree virtual address overflow");
    tree_length = mac_dt_finalise(tree);
    mac_sptm_require(tree_length <= tree_size,
                     "device tree exceeds reservation");
    serialized  = g_malloc0(tree_size);
    apple_dt_serialise(tree, serialized);
    mac_sptm_write(tree_addr, serialized, tree_size);
    apple_boot_setup_bootargs(sptm->version << 16,
                              &address_space_memory,
                              address[BOOT_ARGS],
                              base,
                              dram,
                              machine->ram_size,
                              cursor,
                              base + (tree_addr - dram),
                              tree_length,
                              &video,
                              machine->kernel_cmdline,
                              machine->ram_size);

    /* Enter the relocated monitor with physical boot arguments in x0. */
    cpu->env.pc = address[SPTM_RO] + images[SPTM_IMAGE].entry -
                  images[SPTM_IMAGE].base;
    cpu->env.xregs[0] = address[BOOT_ARGS];

    /* Permit FP/SIMD at entry and refresh the translated CPU flags. */
    cpu->env.cp15.cpacr_el1  |=   3ULL   << 20;
    cpu->env.cp15.cptr_el[2] |=   3ULL   << 20;
    cpu->env.cp15.cptr_el[2] &= ~(1ULL   << 10);
    arm_rebuild_hflags(&cpu->env);

    info_report("Mac SPTM entry 0x%" PRIx64 ", boot args 0x%" HWADDR_PRIx,
                cpu->env.pc, address[BOOT_ARGS]);
}
