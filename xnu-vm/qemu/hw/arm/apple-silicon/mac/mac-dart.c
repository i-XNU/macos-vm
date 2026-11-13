/*
 * Implements the Apple Device Address Resolution Table (DART) used by the
 * AES engine, providing DMA address translation, page table traversal, access
 * checks, fault reporting and AES device initialization.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* T8110-layout DART for the Mac SIO AES engine. */

#include "qemu/osdep.h"
#include "hw/core/sysbus.h"
#include "hw/misc/apple-silicon/aes.h"
#include "qapi/error.h"
#include "qemu/bitops.h"
#include "qemu/bswap.h"
#include "qemu/log.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qemu/thread.h"
#include "system/address-spaces.h"
#include "mac-devices.h"
#include "mac-machine.h"

#define TYPE_MAC_DART        "apple-mac-t8112-dart"
#define TYPE_MAC_DART_STREAM "apple-mac-t8112-dart-stream"

OBJECT_DECLARE_SIMPLE_TYPE(MacDART,       MAC_DART)
OBJECT_DECLARE_SIMPLE_TYPE(MacDARTStream, MAC_DART_STREAM)

#define DART_PAGE_SHIFT 14
#define DART_PAGE_SIZE  (1ULL << DART_PAGE_SHIFT)
#define DART_PAGE_MASK  (DART_PAGE_SIZE - 1)
/* Each table fills one page with eight-byte entries. */
#define DART_TABLE_BITS      (DART_PAGE_SHIFT - 3)
#define DART_STREAMS         16
#define DART_SHORT_IOVA_BITS 32
#define DART_LONG_IOVA_BITS  42
#define DART_IOVA_SIZE       (1ULL << DART_LONG_IOVA_BITS)
#define DART_PA_BITS         42
#define AES_DMA_SIZE         (1ULL << 40)
#define DART_VERSION_1       0x0100
#define DART_VERSION_2       0x0200

enum {
    DART_PARAMS1            = 0x0000,
    DART_PARAMS2            = 0x0004,
    DART_PARAMS3            = 0x0008,
    DART_PARAMS4            = 0x000c,
    DART_TLB_CMD            = 0x0080,
    DART_TLB_START_DVA_PAGE = 0x0098,
    DART_TLB_END_DVA_PAGE   = 0x00a0,
    DART_ERROR              = 0x0100,
    DART_ERROR_MASK         = 0x0104,
    DART_ERROR_ADDR_LO      = 0x0170,
    DART_ERROR_ADDR_HI      = 0x0174,
    DART_ERROR_STREAMS      = 0x01c0,
    DART_PROTECT            = 0x0200,
    DART_UNPROTECT          = 0x0204,
    DART_PROTECT_LOCK       = 0x0208,
    DART_ENABLE_STREAMS     = 0x0c00,
    DART_DISABLE_STREAMS    = 0x0c20,
    DART_TCR                = 0x1000,
    DART_TTBR               = 0x1400,
};

enum {
    DART_FAULT_TTBR      = BIT(0),
    DART_FAULT_DIRECTORY = BIT(1),
    DART_FAULT_TABLE     = BIT(2),
    DART_FAULT_PAGE      = BIT(3),
    DART_FAULT_WRITE     = BIT(4),
    DART_FAULT_READ      = BIT(5),
    DART_FAULT_FLAG      = BIT(31),
    DART_FAULT_SID_SHIFT = 20,
    DART_TCR_TRANSLATE   = BIT(0),
    DART_TCR_BYPASS      = BIT(1),
    DART_TCR_FOUR_LEVEL  = BIT(3),
    DART_TCR_REMAP       = BIT(7),
    DART_PTE_VALID       = BIT(0),
    DART_PTE_NO_WRITE    = BIT(2),
    DART_PTE_NO_READ     = BIT(3),
};

struct MacDARTStream {
    IOMMUMemoryRegion parent_obj;
    MacDART*          dart;
    /* AES presents all transactions on the stream selected by its ADT
    *  mapper. */
    unsigned          sid;
};

struct MacDART {
    SysBusDevice  parent_obj;
    MemoryRegion  mmio;
    MemoryRegion  aes_dma;
    MacDARTStream stream;
    /* Register access and the DMA page walker share this state. */
    QemuMutex     lock;
    QEMUBH*       fault_bh;
    qemu_irq      irq;
    hwaddr        dram;
    hwaddr        ram_size;
    hwaddr        reg_size;
    unsigned      iova_bits;
    uint32_t      tcr[DART_STREAMS];
    uint32_t      ttbr[DART_STREAMS];
    uint32_t      enabled;
    uint32_t      error;
    uint32_t      error_mask;
    uint32_t      error_streams;
    hwaddr        error_addr;
    bool          protect;
    bool          protect_lock;
};

static bool mac_dart_in_ram(MacDART* s, hwaddr addr, hwaddr size) {
    /* Subtract after checking the lower bound to avoid wrap arounds at either
     * end.
     */
    return addr >= s->dram && size <= s->ram_size &&
           addr - s->dram <= s->ram_size - size;
}

static uint64_t mac_dart_entry(MacDART* s,
                               hwaddr   table,
                               hwaddr   iova,
                               unsigned level) {
    uint64_t value;

    unsigned   shift = DART_PAGE_SHIFT + (level - 1) * DART_TABLE_BITS;
    unsigned   slot  = extract64(iova, shift, DART_TABLE_BITS);
    MemTxAttrs attrs = { .memory = true };
    hwaddr     addr  = table + slot * sizeof(value);

    /* A table walk must never invoke device MMIO under the DART lock. */
    if (!mac_dart_in_ram(s, addr, sizeof(value)) ||
        address_space_read(&address_space_memory, addr, attrs,
                           &value, sizeof(value)) != MEMTX_OK)
        return 0;

    return le64_to_cpu(value);
}

static hwaddr mac_dart_entry_addr(uint64_t entry) {
    /* Table and leaf descriptors encode a 28-bit physical page number. */
    return extract64(entry, 10, 28) << DART_PAGE_SHIFT;
}

static void mac_dart_irq_update(void* opaque) {
    bool level;

    MacDART* s = opaque;

    WITH_QEMU_LOCK_GUARD(&s->lock) {
        level = (s->error  & DART_FAULT_FLAG) &&
                ((s->error & 0x7fff) & ~s->error_mask);
    }
    /* Deliver the IRQ after dropping the lock used by DMA and MMIO. */
    qemu_set_irq(s->irq, level);
}

static void mac_dart_fault(MacDART* s,
                           hwaddr   addr,
                           unsigned sid,
                           uint32_t code) {
    /* Keep the first fault's details until the guest clears the fault latch. */
    if (!(s->error & DART_FAULT_FLAG)) {
        s->error_addr = addr;
        s->error      = DART_FAULT_FLAG | (sid << DART_FAULT_SID_SHIFT) | code;
    }
    s->error_streams |= BIT(sid);
    /* Recalculate the line in a bottom half, outside the translation path. */
    qemu_bh_schedule(s->fault_bh);
}

static IOMMUTLBEntry mac_dart_translate(IOMMUMemoryRegion* mr,
                                        hwaddr             addr,
                                        IOMMUAccessFlags   flags,
                                        int                index) {
    hwaddr   table;
    uint64_t page;
    unsigned levels, width, offset, start, end;

    IOMMUTLBEntry  entry  = {
        .target_as = &address_space_memory,
        .iova      = addr & ~DART_PAGE_MASK,
        .addr_mask = DART_PAGE_MASK,
        .perm      = IOMMU_NONE,
    };

    MacDARTStream* stream = MAC_DART_STREAM(mr);
    MacDART*       s      = stream->dart;
    unsigned       sid    = stream->sid;
    uint32_t tcr, fault   = DART_FAULT_TTBR;

    QEMU_LOCK_GUARD(&s->lock);
    if (!(s->enabled & BIT(sid)))
        goto failed;
    tcr = s->tcr[sid];
    /* A remapped stream uses the destination stream's translation controls. */
    if (tcr & DART_TCR_REMAP) {
        sid = extract32(tcr, 8, 4);
        if (!(s->enabled & BIT(sid)))
            goto failed;
        tcr = s->tcr[sid];
    }

    if (tcr & DART_TCR_BYPASS) {
        entry.translated_addr = entry.iova;
        entry.perm            = IOMMU_RW;
    }
    else {
        /* Four level mode counts the TTBR as its first level. */
        levels = (tcr & DART_TCR_FOUR_LEVEL) ? 3 : 2;
        /* Bound the walk by both the configured input width and table depth. */
        width = MIN(s->iova_bits, DART_PAGE_SHIFT + levels * DART_TABLE_BITS);
        if (!(tcr & DART_TCR_TRANSLATE)                           ||
            !(s->ttbr[sid] & 1)                                   ||
            (levels == 3 && s->iova_bits == DART_SHORT_IOVA_BITS) ||
            addr >> width)
            goto failed;

        table = (hwaddr)(s->ttbr[sid] >> 2) << DART_PAGE_SHIFT;

        for (; levels > 1; levels--) {
            uint64_t ptr = mac_dart_entry(s, table, addr, levels);

            if (!(ptr & DART_PTE_VALID)) {
                fault = levels == 3 ? DART_FAULT_DIRECTORY : DART_FAULT_TABLE;
                goto failed;
            }

            table = mac_dart_entry_addr(ptr);
        }

        page   = mac_dart_entry(s, table, addr, 1);
        /* Leaf descriptors authorize an inclusive range of four-byte words. */
        offset = (addr & DART_PAGE_MASK) / 4;
        start  = extract64(page, 52, 12);
        end    = extract64(page, 40, 12);
        if (!(page & DART_PTE_VALID) || offset < start || offset > end) {
            fault = DART_FAULT_PAGE;
            goto failed;
        }
        entry.translated_addr = mac_dart_entry_addr(page);
        entry.perm            = (page & DART_PTE_NO_READ  ? 0 : IOMMU_RO) |
                                (page & DART_PTE_NO_WRITE ? 0 : IOMMU_WO);
        /* Limit partial page mappings to the word whose access was checked. */
        if (start || end != DART_PAGE_MASK / 4) {
            entry.addr_mask        = 3;
            entry.iova             = addr       & ~3ULL;
            entry.translated_addr += entry.iova & DART_PAGE_MASK;
        }
    }

    /* Both translated and bypassed DMA are confined to guest DRAM. */
    if (mac_dart_in_ram(s, entry.translated_addr, entry.addr_mask + 1) &&
        !(flags & ~entry.perm))
        return entry;

    fault = (flags & IOMMU_WO) ? DART_FAULT_WRITE : DART_FAULT_READ;

failed:
    /* Permission queries do not issue DMA or latch faults for the guest. */
    if (flags != IOMMU_NONE)
        mac_dart_fault(s, addr, stream->sid, fault);

    entry.perm = IOMMU_NONE;

    return entry;
}

static uint64_t mac_dart_read(void* opaque, hwaddr addr, unsigned size) {
    MacDART* s = opaque;

    QEMU_LOCK_GUARD(&s->lock);
    switch (addr) {
    case DART_PARAMS1:
        return DART_PAGE_SHIFT << 24;
    case DART_PARAMS2:
        return 1; /* Explicit bypass mode is supported. */
    case DART_PARAMS3:
        return (DART_PA_BITS << 24) | (s->iova_bits << 16) |
               (s->iova_bits == DART_SHORT_IOVA_BITS ? DART_VERSION_1
                                                     : DART_VERSION_2);
    case DART_PARAMS4:
        return DART_STREAMS;
    case DART_TLB_CMD:
        return 0;
    case DART_ERROR:
        return s->error;
    case DART_ERROR_MASK:
        return s->error_mask;
    case DART_ERROR_ADDR_LO:
        return (uint32_t)s->error_addr;
    case DART_ERROR_ADDR_HI:
        return s->error_addr >> 32;
    case DART_ERROR_STREAMS:
        return s->error_streams;
    case DART_PROTECT:
        return s->protect;
    case DART_PROTECT_LOCK:
        return s->protect_lock;
    case DART_ENABLE_STREAMS:
        return s->enabled;
    case DART_DISABLE_STREAMS:
        /* The disable view marks inactive streams with ones. */
        return (uint16_t)~s->enabled;
    case DART_TCR ...  DART_TCR  + 4 * (DART_STREAMS - 1):
        return s->tcr[(addr - DART_TCR) / 4];
    case DART_TTBR ... DART_TTBR + 4 * (DART_STREAMS - 1):
        return s->ttbr[(addr - DART_TTBR) / 4];
    default:
        qemu_log_mask(LOG_UNIMP, "Mac DART read at 0x%" HWADDR_PRIx "\n", addr);
        return 0;
    }
}

static void mac_dart_write(void*    opaque,
                           hwaddr   addr,
                           uint64_t data,
                           unsigned size) {
    MacDART* s     = opaque;
    uint32_t value = data;

    QEMU_LOCK_GUARD(&s->lock);
    switch (addr) {
    case DART_TLB_CMD:
    case DART_TLB_START_DVA_PAGE:
    case DART_TLB_END_DVA_PAGE:
        /* This DART caches no translations, so TLB commands have no effect. */
        break;
    case DART_ERROR:
        /* Write-one-to-clear (W1C) acknowledgment can deassert the fault
         * line.
         */
        s->error &= ~value;
        qemu_bh_schedule(s->fault_bh);
        break;
    case DART_ERROR_MASK:
        s->error_mask = value;
        qemu_bh_schedule(s->fault_bh);
        break;
    case DART_ERROR_STREAMS:
        s->error_streams &= ~value;
        break;
    case DART_PROTECT:
        s->protect |= value & 1;
        break;
    case DART_UNPROTECT:
        /* The lock makes the protect bit sticky until reset. */
        if (!s->protect_lock && (value & 1))
            s->protect = false;
        break;
    case DART_PROTECT_LOCK:
        s->protect_lock |= value & 1;
        break;
    case DART_ENABLE_STREAMS:
        s->enabled |= (uint16_t)value;
        break;
    case DART_DISABLE_STREAMS:
        s->enabled &= ~(uint16_t)value;
        break;
    case DART_TCR ...  DART_TCR  + 4 * (DART_STREAMS - 1):
        if (!s->protect)
            s->tcr[(addr - DART_TCR) / 4] = value;
        break;
    case DART_TTBR ... DART_TTBR + 4 * (DART_STREAMS - 1):
        if (!s->protect)
            s->ttbr[(addr - DART_TTBR) / 4] = value;
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "Mac DART write at 0x%" HWADDR_PRIx "\n", addr);
        break;
    }
}

static const MemoryRegionOps mac_dart_ops = {
    .read       = mac_dart_read,
    .write      = mac_dart_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid      = { .min_access_size = 4, .max_access_size = 4 },
};

static void mac_dart_reset(DeviceState* dev) {
    MacDART* s = MAC_DART(dev);

    WITH_QEMU_LOCK_GUARD(&s->lock) {
        s->enabled    = 0;
        s->error      = s->error_mask = s->error_streams = 0;
        s->error_addr = 0;
        s->protect    = s->protect_lock = false;
        memset(s->tcr,  0, sizeof(s->tcr));
        memset(s->ttbr, 0, sizeof(s->ttbr));
    }
    mac_dart_irq_update(s);
}

static void mac_dart_realize(DeviceState* dev, Error** errp) {
    MacDART* s = MAC_DART(dev);

    qemu_mutex_init(&s->lock);
    s->fault_bh = qemu_bh_new(mac_dart_irq_update, s);
    memory_region_init_io(&s->mmio,
                          OBJECT(dev),
                          &mac_dart_ops,
                          s,
                          TYPE_MAC_DART,
                          s->reg_size);

    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev),  &s->irq);

    memory_region_init_iommu(&s->stream,
                             sizeof(s->stream),
                             TYPE_MAC_DART_STREAM,
                             OBJECT(dev),
                             "mac-dart-aes",
                             DART_IOVA_SIZE);

    s->stream.dart = s;
}

static void mac_dart_unrealize(DeviceState* dev) {
    MacDART* s = MAC_DART(dev);

    qemu_bh_delete(s->fault_bh);
    qemu_mutex_destroy(&s->lock);
}

void mac_init_aes(MachineState* machine,
                  AppleDTNode*  soc,
                  MacAICState*  aic,
                  hwaddr        io_base,
                  hwaddr        dram,
                  uint32_t      board_id) {
    hwaddr dart_addr, aes_addr, security_addr;

    AppleDTNode* node     = mac_dt_node(soc,  "dart-sio");
    AppleDTNode* mapper   = mac_dt_node(node, "mapper-aes");
    AppleDTNode* aes_node = mac_dt_node(soc,  "aes");

    const AppleDTProp* reg     = mac_dt_property(node,     "reg", 16);
    const AppleDTProp* aes_reg = mac_dt_property(aes_node, "reg", 32);

    hwaddr reg_size      = ldq_le_p(reg->data     + 8);
    hwaddr aes_size      = ldq_le_p(aes_reg->data + 8);
    hwaddr security_size = ldq_le_p(aes_reg->data + 24);

    unsigned sid       = apple_dt_get_prop_u32(mapper, "reg",       &error_fatal);
    uint32_t page_size = apple_dt_get_prop_u32(node,   "page-size", &error_fatal);
    uint64_t vm_base   = apple_dt_get_prop_u64(node,   "vm-base",   &error_fatal);
    uint64_t vm_size   = apple_dt_get_prop_u64(node,   "vm-size",   &error_fatal);

    hwaddr dma_base = QEMU_ALIGN_DOWN(vm_base, AES_DMA_SIZE);

    /* The ADT aperture count and size distinguish the two AES layouts. */
    bool aes_v3 = (reg_size == 0x4000 || reg_size == 0x20000) &&
                  aes_reg->len == 32;
    bool aes_v5 = (reg_size == 0xc000 || reg_size == 0x20000) &&
                   aes_reg->len == 48 && ldq_le_p(aes_reg->data + 40) == 0x4000;

    DeviceState*  dev;
    MacDART*      s;
    SysBusDevice* dart;
    SysBusDevice* aes;

    if (reg->len != 16          ||
        (!aes_v3 && !aes_v5)    ||
        aes_size      != 0x4000 ||
        security_size != 0x8000)
        error_setg(&error_fatal, "Invalid Mac AES or DART register layout");

    dart_addr     = mac_mmio_address("DART", io_base, ldq_le_p(reg->data),
                                     reg_size);
    aes_addr      = mac_mmio_address("AES", io_base,  ldq_le_p(aes_reg->data),
                                     aes_size);
    security_addr = mac_mmio_address("AES security",
                                     io_base,
                                     ldq_le_p(aes_reg->data + 16),
                                     security_size);

    if (sid >= DART_STREAMS || page_size != DART_PAGE_SIZE)
        error_setg(&error_fatal, "Invalid Mac DART stream or page size");

    if (!vm_size                                  ||
        vm_base >= DART_IOVA_SIZE                 ||
        vm_size >  DART_IOVA_SIZE - vm_base       ||
        !QEMU_IS_ALIGNED(vm_base, DART_PAGE_SIZE) ||
        !QEMU_IS_ALIGNED(vm_size, DART_PAGE_SIZE) ||
        (!vm_base && vm_size == DART_PAGE_SIZE))
        error_setg(&error_fatal, "Invalid Mac DART allocation window");

    /* Reserve IOVA zero without moving the end of the firmware window. */
    if (!vm_base) {
        vm_base  = DART_PAGE_SIZE;
        vm_size -= DART_PAGE_SIZE;
        apple_dt_set_prop_u64(node, "vm-base", vm_base);
    }

    /* Both devices are powered and clocked for the lifetime of the guest. */
    apple_dt_del_prop_named(node,     "clock-gates");
    apple_dt_del_prop_named(node,     "power-gates");
    apple_dt_del_prop_named(aes_node, "clock-gates");
    apple_dt_del_prop_named(aes_node, "wait-for");

    /* Default to DART instance 0 when the firmware omits `dart-id`. */
    if (!apple_dt_get_prop(node, "dart-id"))
        apple_dt_set_prop_u32(node, "dart-id", 0);

    dev         = qdev_new(TYPE_MAC_DART);
    s           = MAC_DART(dev);
    s->dram     = dram;
    s->ram_size = machine->ram_size;
    s->reg_size = reg_size;

    /* Advertise the wider DART input only when the firmware window needs it. */
    s->iova_bits = vm_base + vm_size > (1ULL << DART_SHORT_IOVA_BITS) ?
                   DART_LONG_IOVA_BITS : DART_SHORT_IOVA_BITS;

    dart = SYS_BUS_DEVICE(dev);

    object_property_add_child(OBJECT(machine), "dart-sio", OBJECT(dev));
    sysbus_realize_and_unref(dart, &error_fatal);

    s->stream.sid = sid;

    sysbus_mmio_map(dart, 0, dart_addr);
    sysbus_connect_irq(dart,
                       0,
                       mac_aic_irq(aic,
                        ldl_le_p(mac_dt_property(node, "interrupts", 4)->data)));
    /*
     * The shared AES engine issues 40-bit addresses. Keep its guest DMA
     * window within one segment of the DART's full input address space.
     */
    vm_size = MIN(vm_size, AES_DMA_SIZE - (vm_base - dma_base));
    apple_dt_set_prop_u64(node, "vm-size", vm_size);
    memory_region_init_alias(&s->aes_dma,
                             OBJECT(dev),
                             "mac-aes-dma",
                             MEMORY_REGION(&s->stream),
                             dma_base,
                             AES_DMA_SIZE);

    aes = apple_aes_create(aes_node, board_id);
    object_property_add_child(OBJECT(machine), "aes", OBJECT(aes));
    object_property_add_const_link(OBJECT(aes), "dma-mr", OBJECT(&s->aes_dma));
    sysbus_realize_and_unref(aes, &error_fatal);

    /* Map both modeled AES ranges and leave the third v5 range unmapped. */
    sysbus_mmio_map(aes, 0, aes_addr);
    sysbus_mmio_map(aes, 1, security_addr);
    sysbus_connect_irq(aes,
                       0,
                       mac_aic_irq(aic,
                        ldl_le_p(mac_dt_property(aes_node, "interrupts", 4)->data)));
}

static void mac_dart_class_init(ObjectClass* oc, const void* data) {
    DeviceClass* dc = DEVICE_CLASS(oc);

    dc->realize        = mac_dart_realize;
    dc->unrealize      = mac_dart_unrealize;
    dc->user_creatable = false;

    device_class_set_legacy_reset(dc, mac_dart_reset);
}

static void mac_dart_stream_class_init(ObjectClass* oc, const void* data) {
    IOMMUMemoryRegionClass* ic = IOMMU_MEMORY_REGION_CLASS(oc);

    ic->translate = mac_dart_translate;
}

static const TypeInfo mac_dart_types[] = {
    {
        .name          = TYPE_MAC_DART,
        .parent        = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(MacDART),
        .class_init    = mac_dart_class_init,
    },
    {
        .name          = TYPE_MAC_DART_STREAM,
        .parent        = TYPE_IOMMU_MEMORY_REGION,
        .instance_size = sizeof(MacDARTStream),
        .class_init    = mac_dart_stream_class_init,
    },
};

DEFINE_TYPES(mac_dart_types)
