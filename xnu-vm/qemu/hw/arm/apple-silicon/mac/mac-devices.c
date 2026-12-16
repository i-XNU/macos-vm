/*
 * Implements the Secure Enclave Processor (SEP) communication required during
 * startup, hibernation HMAC invalidation and watchdog initialization, while
 * adjusting the device tree to match the emulated hardware.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/*  Adapt the storage, SEP and watchdog interfaces Mac kernels use at boot. */

#include "qemu/osdep.h"
#include "hw/arm/apple-silicon/dart.h"
#include "hw/arm/apple-silicon/sart.h"
#include "hw/block/apple-silicon/ans.h"
#include "hw/misc/apple-silicon/a7iop/core.h"
#include "hw/misc/apple-silicon/aes.h"
#include "hw/watchdog/apple_wdt.h"
#include "qapi/error.h"
#include "qemu/bswap.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/range.h"
#include "mac-devices.h"
#include "mac-machine.h"

#define MAC_SEP_INBOX_CTRL      0x8110
#define MAC_SEP_OUTBOX_CTRL     0x8114
#define MAC_SEP_WINDOW_SIZE     0x6c000
#define ASC_V4_MAILBOX_IOP_CTRL 0x8
#define MAC_SIO_HMAC_DISABLE    1

enum {
    MAC_SEP_BOOTSTRAP_ENDPOINT = 0xff,
    MAC_SEP_INVALIDATE_HMAC    = 0x1b,
    MAC_SEP_HMAC_INVALIDATED   = 0x7f,
};

#define TYPE_MAC_SEP_BOOT "apple-mac-sep-boot"
OBJECT_DECLARE_SIMPLE_TYPE(AppleMacSEPState, MAC_SEP_BOOT)

#define TYPE_MAC_SIO_HMAC "apple-mac-sio-hmac"
OBJECT_DECLARE_SIMPLE_TYPE(MacSIOHmac, MAC_SIO_HMAC)

struct AppleMacSEPState {
    AppleA7IOP   parent_obj;
    MemoryRegion control;
};

struct MacSIOHmac {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    uint32_t     control;
};

/*
 * Each arm-io reg entry is a little-endian pair of 64-bit values.
 * The first is an offset from the SoC I/O base. The second is the
 * window size used to check the address calculation.
 */
static hwaddr mac_relative_mmio(const char*        device,
                                const AppleDTProp* reg,
                                unsigned           index,
                                hwaddr             io_base) {
    const uint8_t* entry  = reg->data + index * 2 * sizeof(uint64_t);
    uint64_t       offset = ldq_le_p(entry);
    uint64_t       length = ldq_le_p(entry + sizeof(uint64_t));

    return mac_mmio_address(device, io_base, offset, length);
}

/*
 * Build the storage devices described by the Apple device tree.
 * The guest programs SART regions for the ANS firmware. NVMe queues
 * and data buffers use a separate view of RAM set up in ans.c.
 */
SysBusDevice* mac_init_internal_ans(MachineState* machine,
                                    AppleDTNode*  soc,
                                    MacAICState*  aic,
                                    hwaddr        io_base,
                                    hwaddr        dram,
                                    BlockBackend* drive) {
    const unsigned irq_count = APPLE_A7IOP_IRQ_MAX + 1;

    AppleDTNode*   sart_node = mac_dt_node(soc, "sart-ans");
    AppleDTNode*   ans_node  = mac_dt_node(soc, "ans");

    AppleDTProp*   sart_reg  = mac_dt_property(sart_node, "reg", 16);
    AppleDTProp*   ans_reg   = mac_dt_property(ans_node,  "reg", 64);
    AppleDTProp*   irqs      = mac_dt_property(ans_node,
                                               "interrupts",
                                               irq_count * sizeof(uint32_t));
    hwaddr         sart_addr = mac_relative_mmio("SART", sart_reg, 0, io_base);
    SysBusDevice*  sart;
    SysBusDevice*  ans;

    /* mac_reserve_ans_memory() will publish the workspace on this node. */
    mac_dt_node(ans_node, "iop-ans-nub");

    /* The virtual controller has always-on clocks and standard NVMe queues. */
    apple_dt_del_prop_named(ans_node, "power-gates");
    apple_dt_del_prop_named(ans_node, "clock-gates");
    apple_dt_del_prop_named(ans_node, "nvme-linear-sq");
    /* Use the v2 register layout when the Mac tree omits the version. */
    if (!apple_dt_get_prop(sart_node,    "sart-version"))
        apple_dt_set_prop_u32(sart_node, "sart-version", 2);

    sart = apple_sart_from_node(sart_node);
    /* Require an enabled region for accesses through this SART. */
    apple_sart_require_regions(sart);
    object_property_add_child(OBJECT(machine), "sart-ans", OBJECT(sart));
    sysbus_realize_and_unref(sart, &error_fatal);
    sysbus_mmio_map(sart, 0, sart_addr);

    /*
     * Pass NULL for the bus. apple_ans_attach_internal_drive() creates
     * the private PCI host before ANS realizes its NVMe device.
     */
    ans = apple_ans_from_node(ans_node, APPLE_A7IOP_V4, NULL);
    object_property_add_child(OBJECT(machine), "ans", OBJECT(ans));
    apple_ans_attach_internal_drive(ans, drive, machine->ram, dram);
    sysbus_realize_and_unref(ans, &error_fatal);
    /*
     * Follow the order in apple_ans_from_node(). The four windows cover
     * RTKit, the ASC core, I/O processor autoboot and the NVMe registers.
     * An empty window still occupies its slot in the reg property.
     */
    for (unsigned i = 0; i < 4; i++) {
        const uint8_t* entry = ans_reg->data + i * 2 * sizeof(uint64_t);

        /* The restore tree can leave the ANS autoboot register pair empty. */
        if (i == 2           &&
            !ldq_le_p(entry) &&
            !ldq_le_p(entry + sizeof(uint64_t)))
            continue;
        sysbus_mmio_map(ans, i, mac_relative_mmio("ANS", ans_reg, i, io_base));
    }
    /*
     * The four mailbox interrupts come first. The last line carries
     * NVMe completions. Each entry gives the corresponding AIC input.
     */
    for (unsigned i = 0; i < irq_count; i++) {
        uint32_t irq = ldl_le_p(irqs->data + i * sizeof(uint32_t));

        sysbus_connect_irq(ans, i, mac_aic_irq(aic, irq));
    }
    return ans;
}

/*
 * On M1, the AES engine issues DMA through a DART stream. The reg
 * property on mapper-aes gives its stream ID. The parent DART node
 * uses reg to describe the register windows for the mapper.
 */
void mac_init_legacy_aes(MachineState* machine,
                         AppleDTNode*  soc,
                         MacAICState*  aic,
                         hwaddr        io_base,
                         uint32_t      board_id) {
    AppleDARTState*    dart_model;
    IOMMUMemoryRegion* dma;
    SysBusDevice*      dart;
    SysBusDevice*      aes;

    AppleDTNode*       dart_node = mac_dt_node(soc,       "dart-sio");
    AppleDTNode*       aes_node  = mac_dt_node(soc,       "aes");
    AppleDTNode*       mapper    = mac_dt_node(dart_node, "mapper-aes");
    AppleDTProp*       dart_reg  = mac_dt_property(dart_node, "reg", 16);
    AppleDTProp*       aes_reg   = mac_dt_property(aes_node,  "reg", 32);
    uint32_t           sid       = apple_dt_get_prop_u32(mapper,
                                                         "reg",
                                                         &error_fatal);
    uint32_t           dart_irq  = apple_dt_get_prop_u32(dart_node,
                                                         "interrupts",
                                                         &error_fatal);
    uint32_t           aes_irq   = apple_dt_get_prop_u32(aes_node,
                                                         "interrupts",
                                                         &error_fatal);

    /* Each reg pair is 16 bytes. DART has one or two pairs. AES has two. */
    if ((dart_reg->len != 16 && dart_reg->len != 32) ||
        aes_reg->len   != 32                         ||
        sid            >= 16)
        error_setg(&error_fatal, "Invalid M1 AES or DART layout");

    /* The virtual DART and AES engine are powered throughout the boot. */
    apple_dt_del_prop_named(dart_node, "clock-gates");
    apple_dt_del_prop_named(dart_node, "power-gates");
    apple_dt_del_prop_named(aes_node,  "clock-gates");

    dart_model = apple_dart_from_node(dart_node);
    dma        = apple_dart_iommu_mr(dart_model, sid);
    if (!dma)
        error_setg(&error_fatal, "Missing M1 AES DART stream");

    dart = SYS_BUS_DEVICE(dart_model);
    object_property_add_child(OBJECT(machine), "dart-sio", OBJECT(dart));
    sysbus_realize_and_unref(dart, &error_fatal);
    for (unsigned i = 0; i < dart_reg->len / 16; i++)
        sysbus_mmio_map(dart,
                        i,
                        mac_relative_mmio("DART", dart_reg, i, io_base));
    sysbus_connect_irq(dart, 0, mac_aic_irq(aic, dart_irq));

    aes = apple_aes_create(aes_node, board_id);
    object_property_add_child(OBJECT(machine),  "aes",    OBJECT(aes));
    /* Give the AES engine the address space for its own DART stream. */
    object_property_add_const_link(OBJECT(aes), "dma-mr", OBJECT(dma));
    sysbus_realize_and_unref(aes, &error_fatal);
    sysbus_mmio_map(aes, 0, mac_relative_mmio("AES", aes_reg, 0, io_base));
    sysbus_mmio_map(aes, 1, mac_relative_mmio("AES", aes_reg, 1, io_base));
    sysbus_connect_irq(aes, 0, mac_aic_irq(aic, aes_irq));
}


static uint64_t mac_sio_hmac_read(void* opaque, hwaddr offset, unsigned size) {
    MacSIOHmac* s = opaque;

    return s->control;
}

static void mac_sio_hmac_write(void*    opaque,
                               hwaddr   offset,
                               uint64_t value,
                               unsigned size) {
    MacSIOHmac* s = opaque;

    /* Retain the hibernation HMAC disable bit for guest readback. */
    s->control = value & MAC_SIO_HMAC_DISABLE;
}

static const MemoryRegionOps mac_sio_hmac_ops = {
    .read       = mac_sio_hmac_read,
    .write      = mac_sio_hmac_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid      = { .min_access_size = 4, .max_access_size = 4 },
};

static void mac_sio_hmac_reset(DeviceState* dev) {
    MAC_SIO_HMAC(dev)->control = 0;
}

static void mac_sio_hmac_realize(DeviceState* dev, Error** errp) {
    MacSIOHmac* s = MAC_SIO_HMAC(dev);

    memory_region_init_io(&s->mmio,
                          OBJECT(dev),
                          &mac_sio_hmac_ops,
                          s,
                          TYPE_MAC_SIO_HMAC,
                          sizeof(s->control));
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
}

static void mac_init_sio_hmac(MachineState* machine,
                              AppleDTNode*  hmac,
                              hwaddr        base,
                              hwaddr        size) {
    DeviceState* dev;

    uint32_t config = apple_dt_get_prop_u32(hmac, "config", &error_fatal);
    uint64_t offset = apple_dt_get_prop_u64(hmac,
                                            "sio-hmac1-offset",
                                            &error_fatal);
    uint64_t mask   = apple_dt_get_prop_u64(hmac,
                                            "sio-hmac1-disable-mask",
                                            &error_fatal);

    if (config != 1                    ||
        mask   != MAC_SIO_HMAC_DISABLE ||
        offset % sizeof(uint32_t)      ||
        size   < sizeof(uint32_t)      ||
        offset > size - sizeof(uint32_t))
        error_setg(&error_fatal, "Invalid Mac SIO boot register layout");

    /* A cold guest starts without saved hibernation state. */
    dev = qdev_new(TYPE_MAC_SIO_HMAC);
    object_property_add_child(OBJECT(machine), "sio-hmac", OBJECT(dev));
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    /* Map the HMAC word at the firmware offset in the AES security range. */
    sysbus_mmio_map_overlap(SYS_BUS_DEVICE(dev), 0, base + offset, 1);
}

static void apple_mac_sep_receive(void* opaque) {
    AppleA7IOP* sep = opaque;

    while (!apple_a7iop_mailbox_is_empty(sep->iop_mailbox)) {
        g_autofree AppleA7IOPMessage* request = apple_a7iop_recv_iop(sep);
        AppleA7IOPMessage*            reply;

        if (!request)
            return;
        /* Handle the cold boot request on the bootstrap endpoint. */
        if (request->data[0] != MAC_SEP_BOOTSTRAP_ENDPOINT ||
            request->data[2] != MAC_SEP_INVALIDATE_HMAC) {
            qemu_log_mask(LOG_UNIMP,
                          "Mac SEP endpoint 0x%02x opcode 0x%02x\n",
                          request->data[0],
                          request->data[2]);
            continue;
        }

        /* Acknowledge the cold boot invalidation and echo the request tag. */
        reply          = g_new0(AppleA7IOPMessage, 1);
        reply->data[0] = MAC_SEP_BOOTSTRAP_ENDPOINT;
        reply->data[1] = request->data[1];
        reply->data[2] = MAC_SEP_HMAC_INVALIDATED;
        apple_a7iop_send_ap(sep, reply);
    }
}

static void mac_init_sep_mailbox(MachineState* machine,
                                 AppleDTNode*  node,
                                 AppleDTNode*  hmac,
                                 hwaddr        base,
                                 hwaddr        size,
                                 MacAICState*  aic) {

    qemu_irq      inputs[APPLE_A7IOP_IRQ_MAX];
    DeviceState*  dev;
    AppleA7IOP*   sep;
    SysBusDevice* busdev;

    AppleDTProp* irqs   = mac_dt_property(node, "interrupts",
                                          APPLE_A7IOP_IRQ_MAX * sizeof(uint32_t));
    uint64_t     inbox  = apple_dt_get_prop_u64(hmac, "inbox-ctrl-offset",
                                                &error_fatal);
    uint64_t     outbox = apple_dt_get_prop_u64(hmac, "outbox-ctrl-offset",
                                                 &error_fatal);

    if (inbox  != MAC_SEP_INBOX_CTRL  ||
        outbox != MAC_SEP_OUTBOX_CTRL ||
        size   != MAC_SEP_WINDOW_SIZE)
        error_setg(&error_fatal,
                   "Invalid Mac SEP boot mailbox register layout");

    for (unsigned i = 0; i < ARRAY_SIZE(inputs); ++i)
        inputs[i] = mac_aic_irq(aic,
                                ldl_le_p(irqs->data + i * sizeof(uint32_t)));

    dev    = qdev_new(TYPE_MAC_SEP_BOOT);
    sep    = APPLE_A7IOP(dev);
    busdev = SYS_BUS_DEVICE(dev);

    apple_a7iop_init(sep,
                     TYPE_MAC_SEP_BOOT,
                     size,
                     APPLE_A7IOP_V4,
                     NULL,
                     apple_mac_sep_receive);
    /* Alias the control words expected by this firmware to the ASC mailbox. */
    memory_region_init_alias(&MAC_SEP_BOOT(dev)->control,
                             OBJECT(dev),
                             TYPE_MAC_SEP_BOOT ".control",
                             &sep->ap_mailbox->mmio,
                             ASC_V4_MAILBOX_IOP_CTRL,
                             2 * sizeof(uint32_t));
    memory_region_add_subregion_overlap(&sep->mmio,
                                        inbox,
                                        &MAC_SEP_BOOT(dev)->control, 2);
    object_property_add_child(OBJECT(machine), "sep-boot", OBJECT(dev));
    sysbus_realize_and_unref(busdev, &error_fatal);
    sysbus_mmio_map(busdev, 0, base);

    for (unsigned i = 0; i < ARRAY_SIZE(inputs); ++i)
        sysbus_connect_irq(busdev, i, inputs[i]);
}

void mac_init_sep(MachineState* machine,
                  AppleDTNode*  soc,
                  MacAICState*  aic,
                  const char*   reg_property) {
    const char* compatible;

    AppleDTNode* node = mac_dt_node(soc, "sep");
    AppleDTNode* hmac = mac_dt_node(node, "iop-sep-nub/InvalidateHmac");
    AppleDTProp* reg  = mac_dt_property(hmac, reg_property,
                                        2 * sizeof(uint64_t));

    hwaddr size = ldq_le_p(reg->data + sizeof(uint64_t));
    /* InvalidateHmac gives an absolute address on both SEP interfaces. */
    hwaddr base = mac_mmio_address("SEP", 0, ldq_le_p(reg->data), size);

    if (base % sizeof(uint32_t) || reg->len % (2 * sizeof(uint64_t)))
        error_setg(&error_fatal, "Invalid Mac SEP '%s' layout", reg_property);

    /* The ADT identifies which interface the guest uses for invalidation. */
    if (apple_dt_get_prop(hmac, "sio-hmac1-offset")) {
        mac_init_sio_hmac(machine, hmac, base, size);
        compatible = "qemu,apple-mac-sio-hmac";
    }
    else {
        mac_init_sep_mailbox(machine, node, hmac, base, size, aic);
        compatible = "qemu,apple-mac-sep-boot-mailbox";
    }
    /* Preserve the boot properties while redirecting driver matching. */
    apple_dt_set_prop_str(node, "compatible", compatible);
    apple_dt_del_prop_named(node, "iommu-parent");
}

void mac_init_watchdog(MachineState* machine,
                       AppleDTNode*  soc,
                       MacAICState*  aic,
                       hwaddr        io_base,
                       bool          has_ap) {
    /* Watchdog, scratch, AP deadline, AP configuration and panic scratch. */

    SysBusDevice*       watchdog;
    static const hwaddr sizes[] = { 0x4000, 4, 4, 4, 4 };

    uint64_t     regions[ARRAY_SIZE(sizes)][2];
    hwaddr       base[ARRAY_SIZE(sizes)] = { };

    size_t       count     = has_ap ? 4 : 2;
    const size_t pair_size = sizeof(regions[0]);
    AppleDTNode* node      = mac_dt_node(soc, "wdt");
    AppleDTProp* reg       = mac_dt_property(node, "reg", count * pair_size);
    AppleDTProp* irqs      = mac_dt_property(node, "interrupts", sizeof(uint32_t));
    uint32_t     irq       = ldl_le_p(irqs->data);
    qemu_irq     input     = mac_aic_irq(aic, irq);

    if (reg->len % pair_size)
        error_setg(&error_fatal, "Incomplete Mac watchdog register pair");
    if (has_ap && reg->len >= sizeof(regions))
        /* Service the panic scratch word when the firmware supplies it. */
        count = ARRAY_SIZE(regions);

    /* Keep the original little-endian pairs for the guest device tree. */
    memcpy(regions, reg->data, count * pair_size);
    for (size_t i = 0; i < count; ++i) {
        hwaddr offset = ldq_le_p(&regions[i][0]);
        hwaddr size   = ldq_le_p(&regions[i][1]);

        base[i] = mac_mmio_address("watchdog", io_base, offset, size);

        if (size != sizes[i] || base[i] % sizeof(uint32_t))
            error_setg(&error_fatal, "Invalid Mac watchdog range %zu", i);

        for (size_t j = 0; j < i; ++j) {
            if (ranges_overlap(base[i], size, base[j], sizes[j])) {
                error_setg(&error_fatal,
                           "Overlapping Mac watchdog ranges %zu and %zu", j, i);
            }
        }
    }

    /* Expose the implemented register ranges and the primary watchdog IRQ. */
    apple_dt_set_prop(node,     "reg", count * pair_size, regions);
    apple_dt_set_prop_u32(node, "interrupts", irq);
    apple_dt_set_prop_u32(node, "no-pmu",     1);
    /* Remove firmware reset and panic hooks that require other controllers. */
    apple_dt_del_prop_named(node, "reconfig-wdog-support");
    apple_dt_del_prop_named(node, "chip-reset-config");
    apple_dt_del_prop_named(node, "trigger-config");
    apple_dt_del_prop_named(node, "function-panic_notify");
    apple_dt_del_prop_named(node, "function-panic_flush_helper");
    apple_dt_del_prop_named(node, "function-panic_halt_helper");

    watchdog = apple_wdt_from_node(node);
    object_property_add_child(OBJECT(machine), "wdt", OBJECT(watchdog));
    sysbus_realize_and_unref(watchdog, &error_fatal);
    sysbus_mmio_map(watchdog, 0, base[0]);
    sysbus_mmio_map(watchdog, 1, base[1]);
    /* Watchdog v2 adds a separate AP deadline and configuration pair. */
    if (has_ap) {
        apple_dt_set_prop_u32(node, "wdt-version", 2);
        mac_ap_watchdog_create(machine, base[2], base[3], base[4]);
    }
    sysbus_connect_irq(watchdog, 0, input);
}

static void mac_sio_hmac_class_init(ObjectClass* oc, const void* data) {
    DeviceClass* dc = DEVICE_CLASS(oc);

    dc->realize        = mac_sio_hmac_realize;
    dc->user_creatable = false;

    device_class_set_legacy_reset(dc, mac_sio_hmac_reset);
}

static const TypeInfo apple_mac_device_types[] = {
    {
        .name          = TYPE_MAC_SEP_BOOT,
        .parent        = TYPE_APPLE_A7IOP,
        .instance_size = sizeof(AppleMacSEPState),
    },
    {
        .name          = TYPE_MAC_SIO_HMAC,
        .parent        = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(MacSIOHmac),
        .class_init    = mac_sio_hmac_class_init,
    },
};

DEFINE_TYPES(apple_mac_device_types)
