/*
 *
 * Validates and places the kernel, SPTM, TXM, trust cache, RAM disk and
 * device tree into guest memory. Configures protected memory ranges and
 * starts execution at the SPTM entry point.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* iPhone SPTM, TXM and kernel image placement and monitor handoff. */

#include "qemu/osdep.h"
#include "hw/arm/apple-silicon/boot.h"
#include "hw/arm/apple-silicon/mem.h"
#include "qemu/bswap.h"
#include "qemu/units.h"
#include "system/address-spaces.h"
#include "target/arm/internals.h"
#include "iphone-sptm.h"

#define MACH_CPU_TYPE_ARM64 0x0100000cU

typedef struct MonitorImage {
    uint8_t* bytes; /* Owned Mach-O data, read without modifying the input. */
    size_t   size;
    uint64_t low, entry;   /* Virtual base and thread entry PC. */
    bool     entry_mapped; /* A loaded segment covers the entry. */
    GArray*  segments;     /* Copies of validated LC_SEGMENT_64 headers. */
} MonitorImage;

/*
 * Read an already decoded ARM64 Mach-O. Validate each command and segment
 * extent before later placement uses file pointers or VM sizes. Preferred
 * virtual addresses describe firmware layout. image_place() separately
 * chooses physical storage.
 */
static MonitorImage image_read(const char* filename) {
    /*
     * The minimum is discovered from actual segment headers. Starting at zero
     * would incorrectly include an unmapped prefix in the virtual span.
     */
    MonitorImage image = { .low = UINT64_MAX };
    GError*      error = NULL;
    /* Load commands begin immediately after the fixed 64-bit Mach-O header. */
    uint32_t commands, command_bytes;
    size_t   position   = sizeof(MachoHeader64);
    bool     have_entry = false;

    /*
     * Own one immutable input buffer and report the filename if host I/O
     * fails.
     */
    if (!g_file_get_contents(filename,
                             (char**)&image.bytes,
                             &image.size,
                             &error)) {
        error_report("SPTM boot: cannot read %s: %s",
                     filename,
                     error->message);
        g_error_free(error);
        exit(1);
    }
    /*
     * Check size before reading header cells, then require decoded
     * little-endian ARM64 inputs rather than encrypted/Image4 wrappers.
     */
    iphone_sptm_require(image.size >= position &&
                        ldl_le_p(image.bytes) == MACH_MAGIC_64,
                        "expected decoded little-endian Mach-O input");
    iphone_sptm_require(ldl_le_p(image.bytes + 4) == MACH_CPU_TYPE_ARM64,
                        "expected an ARM64 image");
    /*
     * The Mach-O header stores ncmds and sizeofcmds at offsets 16 and 20.
     * Read those cells explicitly as little-endian values.
     */
    commands      = ldl_le_p(image.bytes + 16);
    command_bytes = ldl_le_p(image.bytes + 20);
    /*
     * Subtract first so a forged command byte count cannot wrap an
     * EOF addition.
     */
    iphone_sptm_require(command_bytes <= image.size - position,
                        "truncated load commands");
    size_t end = position + command_bytes;
    /* Keep segment records by value so they survive command traversal. */
    image.segments = g_array_new(false, false, sizeof(MachoSegmentCommand64));
    /*
     * Each command has at least cmd/cmdsize. Bound its whole record before
     * inspecting command specific fields or advancing to the next record.
     */
    for (unsigned i = 0; i < commands; ++i) {
        iphone_sptm_require(end - position >= 8, "truncated load command");
        uint32_t kind   = ldl_le_p(image.bytes + position);
        uint32_t length = ldl_le_p(image.bytes + position + 4);
        iphone_sptm_require(length >= 8 && length <= end - position,
                            "invalid load-command size");
        if (kind == LC_SEGMENT_64) {
            MachoSegmentCommand64 segment;
            iphone_sptm_require(length >= sizeof(segment), "truncated segment");
            memcpy(&segment, image.bytes + position, sizeof(segment));
            segment.vmaddr   = le64_to_cpu(segment.vmaddr);
            segment.vmsize   = le64_to_cpu(segment.vmsize);
            segment.fileoff  = le64_to_cpu(segment.fileoff);
            segment.filesize = le64_to_cpu(segment.filesize);
            /*
             * A segment's initialized file bytes must fit both its VM
             * allocation and the input buffer. The remaining VM extent is
             * 0 filled during placement.
             */
            iphone_sptm_require(
                segment.filesize <= segment.vmsize &&
                segment.fileoff  <= image.size     &&
                segment.filesize <= image.size - segment.fileoff,
                "segment file extent exceeds input");
            /*
             * Protect the virtual end addition and bound individual
             * allocations to the supported image size.
             */
            iphone_sptm_require(segment.vmsize <= UINT64_MAX - segment.vmaddr &&
                                segment.vmsize <= 8 * GiB,
                                "invalid segment virtual extent");
            image.low = MIN(image.low, segment.vmaddr);
            g_array_append_val(image.segments, segment);
        } else if (kind == LC_UNIXTHREAD) {
            image.entry = apple_boot_thread_pc(image.bytes + position,
                                               length);
            have_entry  = true;
        }
        position += length;
    }
    iphone_sptm_require(position == end && image.segments->len,
                        "incomplete Mach-O image");
    iphone_sptm_require(have_entry, "Mach-O image has no ARM64 entry point");
    return image;
}

/*
 * Drop the parsed segment index and file buffer only after every required
 * byte has been copied into guest memory.
 */
static void image_release_buffers(MonitorImage* image) {
    g_clear_pointer(&image->segments, g_array_unref);
    g_clear_pointer(&image->bytes,    g_free);
}

/*
 * Recipes name exact Mach-O segments. Bound comparison by the fixed segname
 * field because that field does not need to contain a terminating NULL.
 */
static MachoSegmentCommand64* image_segment(MonitorImage* image,
                                            const char*   name) {
    for (unsigned i = 0; i < image->segments->len; ++i) {
        MachoSegmentCommand64* segment =
            &g_array_index(image->segments, MachoSegmentCommand64, i);
        if (!strncmp(segment->segname, name, sizeof(segment->segname)))
            return segment;
    }
    error_report("SPTM boot: missing segment %s", name);
    exit(1);
}

static void guest_write(uint64_t address, const void* bytes, size_t size) {
    apple_boot_write(&address_space_memory, address, bytes, size,
                     "SPTM boot data");
}

/*
 * Place initialized bytes, zero the BSS and alignment tail, then move the
 * shared physical cursor. No instruction patching, rebasing or relocation
 * fixups are meant to occur in this copy step.
 */
static void image_place(const MonitorImage*          image,
                        const MachoSegmentCommand64* segment,
                        uint64_t*                    cursor) {
    /*
     * fileoff/filesize were checked by image_read(); the destination is the
     * current physical location in the board's placement recipe.
     */
    guest_write(*cursor, image->bytes + segment->fileoff, segment->filesize);
    /*
     * Zero through the rounded-up virtual size so unused bytes in the last 16
     * KiB page cannot contain stale RAM from an earlier reset.
     */
    iphone_sptm_require(
        address_space_set(&address_space_memory,
                          *cursor + segment->filesize,
                          0,
                          ROUND_UP_16K(segment->vmsize) - segment->filesize,
                          MEMTXATTRS_UNSPECIFIED) == MEMTX_OK,
        "guest zero fill failed");
    /*
     * Every following region begins on the same 16 KiB granularity expected
     * by the firmware memory map.
     */
    *cursor += ROUND_UP_16K(segment->vmsize);
}

/*
 * Publish each physical region in both the guest visible chosen/memory map
 * and a bounded host lookup table. Values in the serialized property are
 * little-endian address/length cells.
 */
static void region_set(IPhoneSptmMachine* s,
                       const char*        name,
                       uint64_t           address,
                       uint64_t           size) {
    AppleDTNode* map = iphone_sptm_node(s->tree, "chosen/memory-map");
    apple_boot_set_range(map, name, address, size);
    iphone_sptm_require(s->region_count < ARRAY_SIZE(s->regions),
                        "too many boot regions");
    s->regions[s->region_count++] = (IPhoneSptmRegion) { name, address, size };
}

/*
 * Look up a region already constructed in this boot. Later bounds and entry
 * calculations use its recorded physical address rather than repeating layout
 * arithmetic.
 */
static IPhoneSptmRegion* region_find(IPhoneSptmMachine* s, const char* name) {
    for (unsigned i = 0; i < s->region_count; ++i) {
        if (g_str_equal(s->regions[i].name, name))
            return &s->regions[i];
    }
    error_report("SPTM boot: missing region %s", name);
    exit(1);
}

/*
 * A recipe combines up to three listed segments of one image in a physical
 * region. When the firmware layout requires it, append __LATE_CONST as an
 * extra segment.
 */
typedef struct RegionRecipe {
    const char* region;      /* Physical memory map property to create. */
    unsigned    image;       /* Index into the kernel/TXM/SPTM image array. */
    const char* segments[3]; /* Unused slots are NULL. */
    bool        late_const;  /* Newer layouts can add __LATE_CONST. */
    enum {
        INSERT_NONE,
        INSERT_TRUST_CACHE,
        INSERT_DEVICE_TREE,
    } before;                /* Reserve this object before the region. */
} RegionRecipe;

/*
 * Keep these indexes aligned with images[] and labels[] in
 * iphone_sptm_boot().
 */
enum { KERNEL_IMAGE, TXM_IMAGE, SPTM_IMAGE };

/*
 * Place the selected segments in physical order without fixups. Each recipe
 * specifies the segments to copy from its source image.
 */
static const RegionRecipe recipes[] = {
    /* TXM headers and read-only constants precede its executable ranges. */
    { "TXM-ro",    TXM_IMAGE,    { "__TEXT",      "__DATA_CONST" } },
    /* TXM normal executable text. */
    { "TXM-rx",    TXM_IMAGE,    { "__TEXT_EXEC" } },
    /* TXM boot executable text. */
    { "TXM-bx",    TXM_IMAGE,    { "__TEXT_BOOT_EXEC" } },
    /*
     * Kernel-collection executable text; trust cache is inserted immediately
     * before this row.
     */
    { "BootKC-rx", KERNEL_IMAGE, { "__TEXT_EXEC" }, .before = INSERT_TRUST_CACHE },
    /* Kernel-collection early boot code. */
    { "BootKC-bx", KERNEL_IMAGE, { "__TEXT_BOOT_EXEC" } },
    /*
     * Kernel metadata, prelinked text and constants, with ABI-dependent late
     * constants.
     */
    { "BootKC-ro", KERNEL_IMAGE, { "__TEXT", "__PRELINK_TEXT", "__DATA_CONST" }, true },
    /* Kernel data reserved for the SPTM interface. */
    { "BootKC-rs", KERNEL_IMAGE, { "__DATA_SPTM" } },
    /*
     * Monitor base region; the device-tree reservation is inserted
     * immediately before it.
     */
    { "SPTM-ro",   SPTM_IMAGE,   { "__TEXT",      "__DATA_CONST" }, true, .before = INSERT_DEVICE_TREE },
    /* Monitor executable range and its final linker segment. */
    { "SPTM-rx",   SPTM_IMAGE,   { "__TEXT_EXEC", "__LAST" } },
    /* Monitor writable state and boot data. */
    { "SPTM-rw",   SPTM_IMAGE,   { "__DATA",      "__BOOTDATA" } },
    /* Monitor linker metadata. */
    { "SPTM-le",   SPTM_IMAGE,   { "__LINKEDIT" } },
    /* TXM writable state, with late constants only in the selected ABI. */
    { "TXM-rw",    TXM_IMAGE,    { "__DATA" }, true },
    /* TXM linker metadata. */
    { "TXM-le",    TXM_IMAGE,    { "__LINKEDIT" } },
    /* Kernel prelink information and writable state. */
    { "BootKC-rw", KERNEL_IMAGE, { "__PRELINK_INFO","__DATA" } },
    /* Kernel linker metadata ends the ordered image placement. */
    { "BootKC-le", KERNEL_IMAGE, { "__LINKEDIT" } },
};

/*
 * Late constant placement differs between the observed firmware generations.
 * This one predicate is shared by size prediction and copying so the reserved
 * and actual layouts cannot disagree.
 */
static bool recipe_has_late_const(const RegionRecipe* recipe,
                                  unsigned            ios_major) {
    /* From iOS 26 onward, only the SPTM recipe appends __LATE_CONST. */
    return recipe->late_const &&
           (ios_major == 18 ||
            (ios_major >= 26 &&
             recipe->image == SPTM_IMAGE));
}

/* Resolve the exact segment list once for both sizing and placement. */
typedef struct RegionPlan {
    const MachoSegmentCommand64* segments[ARRAY_SIZE(recipes[0].segments) + 1];
    unsigned                     count;
} RegionPlan;

static uint64_t plan_region(RegionPlan*         plan,
                            MonitorImage*       image,
                            const RegionRecipe* recipe,
                            unsigned            ios_major) {
    uint64_t size = 0;

    plan->count = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(recipe->segments); ++i)
        if (recipe->segments[i])
            plan->segments[plan->count++] =
                image_segment(image, recipe->segments[i]);

    if (recipe_has_late_const(recipe, ios_major))
        plan->segments[plan->count++] = image_segment(image, "__LATE_CONST");

    for (unsigned i = 0; i < plan->count; ++i) {
        const MachoSegmentCommand64* seg = plan->segments[i];

        /* Gaps and segments omitted by this layout cannot supply an entry. */
        if (image->entry >= seg->vmaddr &&
            image->entry - seg->vmaddr < seg->vmsize)
            image->entry_mapped = true;
        size += ROUND_UP_16K(seg->vmsize);
    }
    return size;
}

/*
 * Expose each seeded range in two forms: 64-bit absolute CPU register views
 * and 32-bit DRAM relative MMIO words. The selected boot layout determines
 * the window in which those relative words are meaningful.
 */
static void sptm_set_bounds(IPhoneSptmMachine* s,
                            unsigned           bank,
                            uint64_t           first,
                            uint64_t           last) {
    /*
     * Each bank occupies a 0x100-byte MMIO slice, with lower/upper words at
     * offsets 0x10 and 0x20.
     */
    uint64_t mmio  = SPTM_AMCC_BASE + bank * SPTM_AMCC_BANK_STRIDE;
    uint32_t lower = cpu_to_le32(first - SPTM_DRAM_BASE);
    uint32_t upper = cpu_to_le32(last  - SPTM_DRAM_BASE);

    sptm_cpu_bounds(s->registers, bank, first, last);
    guest_write(mmio + SPTM_AMCC_LOWER, &lower, sizeof(lower));
    guest_write(mmio + SPTM_AMCC_UPPER, &upper, sizeof(upper));
}

/*
 * Load the monitor images and reset the CPU before seeding its registers.
 * Start SPTM with the physical boot argument address in x0.
 */
void iphone_sptm_boot(IPhoneSptmMachine* s) {
    MachineState* machine  = MACHINE(s);
    MonitorImage  images[] = {
        [KERNEL_IMAGE]     = image_read(machine->kernel_filename),
        [TXM_IMAGE]        = image_read(s->txm_filename),
        [SPTM_IMAGE]       = image_read(s->sptm_filename),
    };
    static const char* const labels[] = {
        [KERNEL_IMAGE] = "BootKC",
        [TXM_IMAGE]    = "TXM",
        [SPTM_IMAGE]   = "SPTM",
    };
    AppleDTNode* chosen = iphone_sptm_node(s->tree, "chosen");
    /*
     * Leave the video descriptor empty because this board has no framebuffer.
     * The device tree and UART wiring select the serial console.
     */
    AppleVideoArgs      video = { 0 };
    uint64_t            trust_size;
    g_autofree uint8_t* trust =
        apple_boot_load_trustcache_file(s->trustcache_filename, &trust_size);

    /*
     * Reset architectural and private register callbacks before seeding
     * firmware provided boot state, otherwise reset would overwrite that
     * seed.
     */
    cpu_reset(CPU(s->cpu));
    /*
     * Newer monitors read the DRAM metadata reservation before configuring
     * their own control registers.
     */
    if (s->ios_major >= 26)
        sptm_cpu_dram(s->registers, SPTM_DRAM_BASE, machine->ram_size);
    /*
     * Reopen the prepared tree for boot time updates and start a fresh
     * index of the physical regions.
     */
    s->region_count = 0;
    apple_dt_unfinalise(s->tree);
    apple_dt_set_prop_str(chosen, "firmware-version", "SPTM");
    apple_dt_set_prop_u64(chosen, "dram-base",         SPTM_DRAM_BASE);
    apple_dt_set_prop_u64(chosen, "dram-size",         machine->ram_size);
    /* Allocate fixed size map records before measuring the serialized tree. */
    for (unsigned i = 0; i < ARRAY_SIZE(recipes); ++i)
        region_set(s, recipes[i].region, UINT64_MAX, UINT64_MAX);
    /*
     * Pre-create every fixed-width map slot, including optional AuxKC
     * placeholders. Replacing an address later must not add a property and
     * enlarge the already reserved tree.
     */
    static const char* const extra[] = {
        "TrustCache",
        "DeviceTree",
        "BootArgs",
        "RAMDisk",
        "SPTM-virt",
        "SPTM-entry",
        "TXM-virt",
        "TXM-entry",
        "BootKC-virt",
        "BootKC-entry",
        "AuxKC-ro",
        "AuxKC-rx",
    };
    for (unsigned i = 0; i < ARRAY_SIZE(extra); ++i)
        region_set(s, extra[i], UINT64_MAX, UINT64_MAX);
    if (s->ios_major >= 18)
        region_set(s, "CL4-dummypage", UINT64_MAX, UINT64_MAX);
    /*
     * The first region index was only for sizing placeholders - rebuild it
     * with actual physical locations below. Finalise() computes size and
     * temporarily freezes mutation.
     */
    s->region_count    = 0;
    uint64_t tree_size = ROUND_UP_16K(apple_dt_finalise(s->tree));
    apple_dt_unfinalise(s->tree);
    /*
     * Measure the layout before touching guest RAM. The device tree and
     * its leading page end exactly where the SPTM image must begin.
     */
    RegionPlan plans[ARRAY_SIZE(recipes)];
    uint64_t   span = 0, prefix = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(recipes); ++i) {
        const RegionRecipe* recipe = &recipes[i];

        if (recipe->before == INSERT_TRUST_CACHE)
            span += trust_size;
        else if (recipe->before == INSERT_DEVICE_TREE) {
            span  += tree_size + SPTM_PAGE_SIZE;
            prefix = span;
        }
        span += plan_region(&plans[i],
                            &images[recipe->image],
                            recipe,
                            s->ios_major);
    }
    for (unsigned i = 0; i < ARRAY_SIZE(images); ++i) {
        if (!images[i].entry_mapped) {
            error_report("SPTM boot: %s entry outside loaded segments",
                         labels[i]);
            exit(1);
        }
    }
    /* Leave room for boot arguments and, on newer profiles, the CL4 page. */
    span += SPTM_PAGE_SIZE;
    if (s->ios_major >= 18)
        span += SPTM_PAGE_SIZE;
    /* Use the kernel VA on iOS 17 and the SPTM VA on later profiles. */
    unsigned anchor = s->ios_major >= 18 ? SPTM_IMAGE : KERNEL_IMAGE;
    /*
     * Use the low 36 bits of the selected VA as the DRAM offset of SPTM-ro.
     * Subtract the preceding regions to find the start of the entire layout.
     */
    uint64_t monitor_offset = images[anchor].low & ((1ULL << 36) - 1);
    /*
     * Reject an impossible anchor before unsigned subtraction could wrap the
     * starting physical cursor.
     */
    iphone_sptm_require(prefix <= monitor_offset,
                        "monitor prefix exceeds the selected VA window");
    uint64_t start_offset = monitor_offset    - prefix;
    uint64_t boot_limit   = machine->ram_size - MiB - 1;
    iphone_sptm_require(start_offset <= boot_limit &&
                        span         <= boot_limit - start_offset,
                        "monitor images and boot data exceed guest RAM");
    uint64_t cursor = SPTM_DRAM_BASE + start_offset;
    for (unsigned i = 0; i < ARRAY_SIZE(recipes); ++i) {
        const RegionRecipe* recipe = &recipes[i];

        /*
         * Insert the trust cache between TXM boot text and the first BootKC
         * executable recipe, exactly where the firmware's memory map
         * interface expects it.
         */
        if (recipe->before == INSERT_TRUST_CACHE) {
            region_set(s, "TrustCache", cursor, trust_size);
            guest_write(cursor, trust, trust_size);
            cursor += trust_size;
        }
        /*
         * Reserve the DT region before the SPTM base. Its first page stays a
         * prefix reservation. The actual serialized blob is written one page
         * later.
         */
        if (recipe->before == INSERT_DEVICE_TREE) {
            region_set(s, "DeviceTree", cursor, tree_size + SPTM_PAGE_SIZE);
            cursor += tree_size + SPTM_PAGE_SIZE;
        }
        /*
         * Record the beginning once, then append this recipe's segments to
         * obtain its final physical length.
         */
        uint64_t start = cursor;
        for (unsigned j = 0; j < plans[i].count; ++j)
            image_place(&images[recipe->image], plans[i].segments[j], &cursor);
        region_set(s, recipe->region, start, cursor - start);
    }
    if (s->ios_major >= 18) {
        /* SPTM reserves a CL4 range even when ExclaveOS is absent. */
        region_set(s, "CL4-dummypage", cursor, SPTM_PAGE_SIZE);
        cursor += SPTM_PAGE_SIZE;
    }
    /*
     * Boot arguments follow image/optional monitor regions and occupy one
     * firmware page.
     */
    s->args = cursor;
    region_set(s, "BootArgs", cursor, SPTM_PAGE_SIZE);
    cursor += SPTM_PAGE_SIZE;
    /*
     * The selected segments are in guest RAM. Only the image base and entry
     * addresses are needed below. Release the parser buffers before loading
     * the RAM disk to reduce peak host memory use.
     */
    for (unsigned i = 0; i < ARRAY_SIZE(images); ++i)
        image_release_buffers(&images[i]);
    /*
     * Place the supplied development root after boot arguments, the loader
     * preserves its filesystem bytes. Preserve the strict requirement that
     * more than one MiB remains above the rounded end of the RAM disk.
     */
    uint64_t ramdisk_address = cursor;
    uint64_t ramdisk_size    =
        apple_boot_load_ramdisk_direct(machine->initrd_filename,
                                       &address_space_memory,
                                       cursor,
                                       SPTM_DRAM_BASE + boot_limit);
    cursor += ROUND_UP_16K(ramdisk_size);
    region_set(s, "RAMDisk", ramdisk_address, ROUND_UP_16K(ramdisk_size));
    /*
     * Export preferred virtual bases and entry PCs separately from the
     * physical region map. These values are firmware metadata, not additional
     * image copies.
     */
    AppleDTNode* map = iphone_sptm_node(chosen, "memory-map");
    for (unsigned i = 0; i < ARRAY_SIZE(images); ++i) {
        g_autofree char* base  = g_strdup_printf("%s-virt",  labels[i]);
        g_autofree char* entry = g_strdup_printf("%s-entry", labels[i]);
        /*
         * Each virtual/entry property retains the `address+size` shape.
         * The size is zero because it describes a pointer, not an allocation.
         */
        apple_boot_set_range(map, base,  images[i].low, 0);
        apple_boot_set_range(map, entry, images[i].entry, 0);
    }
    /*
     * Skip the reserved leading page to locate the actual DT blob used by
     * boot arguments.
     */
    uint64_t dt_address       =
        region_find(s, "DeviceTree")->address + SPTM_PAGE_SIZE;
    uint64_t actual_tree_size =
        apple_dt_finalise(s->tree);
    /*
     * Check that the completed device tree still fits its page rounded
     * reservation. The serialized size can grow within the available padding.
     */
    iphone_sptm_require(actual_tree_size <= tree_size,
                        "device tree grew after placement");
    /*
     * Zero the padding after the serialized tree as well as the blob buffer
     * so its full reserved extent is deterministic.
     */
    g_autofree uint8_t* dt_bytes = g_malloc0(tree_size);
    apple_dt_serialise(s->tree, dt_bytes);
    guest_write(dt_address, dt_bytes, tree_size);
    /*
     * The high bits identify the kernel's 36-bit boot VA window. A guest
     * physical address converts to its boot VA by subtracting DRAM_BASE and
     * adding this window base.
     */
    uint64_t virtual_base = images[KERNEL_IMAGE].low & ~((1ULL << 36) - 1);
    /*
     * Use the firmware generation boot argument encoder, passing physical
     * storage locations and the converted virtual DT pointer. `cursor` marks
     * the first address beyond placed boot objects.
     */
    apple_boot_setup_bootargs(s->ios_major << 16,
                              &address_space_memory,
                              s->args,
                              virtual_base,
                              SPTM_DRAM_BASE,
                              machine->ram_size,
                              cursor,
                              virtual_base + dt_address - SPTM_DRAM_BASE,
                              actual_tree_size,
                              &video,
                              machine->kernel_cmdline,
                              machine->ram_size);
    /*
     * Resolve the constructed physical regions needed for monitor range
     * controls and the eventual physical entry PC.
     */
    IPhoneSptmRegion* rx         = region_find(s, "BootKC-rx");
    IPhoneSptmRegion* rs         = region_find(s, "BootKC-rs");
    IPhoneSptmRegion* monitor    = region_find(s, "SPTM-ro");
    IPhoneSptmRegion* monitor_rx = region_find(s, "SPTM-rx");
    /*
     * Bank A ends at the base of the last 4 KiB block in the kernel SPTM data
     * extent. Subtracting 0x1000 expresses that register's upper-bound
     * granularity.
     */
    sptm_set_bounds(s, 0, rx->address, rs->address + rs->size - 0x1000);
    /*
     * Bank C covers the DT reservation through the last monitor executable
     * block, using the same 4 KiB upper-bound convention.
     */
    sptm_set_bounds(s,
                    2,
                    region_find(s, "DeviceTree")->address,
                    monitor_rx->address + monitor_rx->size - 0x1000);
    if (s->ios_major >= 18)
        /* Bank D reports an inclusive byte address for the TXM/BootKC range. */
        sptm_set_bounds(s,
                        3,
                        region_find(s, "TXM-ro")->address,
                        rs->address + rs->size - 1);
    /*
     * Translate the SPTM entry from its preferred VA into the physical
     * placement of its base region. Boot starts in the monitor, not directly
     * in XNU.
     */
    s->entry = monitor->address + images[2].entry - images[2].low;
    /* The boot entry ABI passes the physical boot argument pointer in x0. */
    s->cpu->env.xregs[0] = s->args;
    /*
     * Select the physical monitor entry after all required guest memory has
     * been populated.
     */
    s->cpu->env.pc = s->entry;
    /*
     * Permit initial FP/SIMD use in normal EL1 and the EL2/VHE control view.
     * Clearing TFP avoids an unwanted EL2 trap during monitor startup.
     */
    s->cpu->env.cp15.cpacr_el1  |=   3ULL << 20;
    s->cpu->env.cp15.cptr_el[2] |=   3ULL << 20;
    s->cpu->env.cp15.cptr_el[2] &= ~(1ULL << 10);
    /*
     * Publish changed CPU control state to the translator's cached execution
     * flags before the first guest instruction.
     */
    arm_rebuild_hflags(&s->cpu->env);
    info_report("SPTM entry 0x%" PRIx64 ", boot args 0x%" PRIx64,
                s->entry, s->args);
}
