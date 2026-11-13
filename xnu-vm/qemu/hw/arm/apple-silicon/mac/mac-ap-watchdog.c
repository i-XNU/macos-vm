/*
 * Emulates the application processor watchdog, including deadline scheduling,
 * configuration registers, panic scratch storage and watchdog expiration
 * handling using QEMU’s virtual clock.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Application processor watchdog used alongside the main watchdog on Macs. */

#include "qemu/osdep.h"
#include "hw/core/sysbus.h"
#include "qapi/error.h"
#include "qemu/bitops.h"
#include "qemu/host-utils.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "system/watchdog.h"
#include "mac-devices.h"

#define TYPE_MAC_AP_WATCHDOG "apple-mac-ap-watchdog"
OBJECT_DECLARE_SIMPLE_TYPE(MacAPWatchdog, MAC_AP_WATCHDOG)

#define MAC_AP_WATCHDOG_ENABLE BIT(2)

enum {
    MAC_AP_DEADLINE = 0,
    MAC_AP_CONFIG   = 1,
    MAC_AP_PANIC_SCRATCH,
    MAC_AP_WORD_COUNT,
};

struct MacAPWatchdog {
    SysBusDevice parent_obj;
    MemoryRegion mmio;
    MemoryRegion words[MAC_AP_WORD_COUNT];
    QEMUTimer*   timer;
    uint32_t     regs[MAC_AP_WORD_COUNT];
};

static void mac_ap_watchdog_reset(DeviceState* dev) {
    MacAPWatchdog* s = MAC_AP_WATCHDOG(dev);

    timer_del(s->timer);
    memset(s->regs, 0, sizeof(s->regs));
}

/* Cancel the timer and clear all registers before the watchdog action. */
static void mac_ap_watchdog_expire(void* opaque) {
    mac_ap_watchdog_reset(DEVICE(opaque));
    watchdog_perform_action();
}

static void mac_ap_watchdog_schedule(MacAPWatchdog* s) {
    int64_t  now, seconds;
    uint32_t remaining;

    if (!s->regs[MAC_AP_DEADLINE] ||
        !(s->regs[MAC_AP_CONFIG] & MAC_AP_WATCHDOG_ENABLE)) {
        timer_del(s->timer);
        return;
    }

    /*
     * A nonzero deadline is in 32-bit virtual seconds. Across wrap,
     * only forward distances of 1 to INT32_MAX seconds count as future.
     */
    now       = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    seconds   = now / NANOSECONDS_PER_SECOND;
    remaining = s->regs[MAC_AP_DEADLINE] - (uint32_t)seconds;
    if (remaining && remaining <= INT32_MAX) {
        /* Round down to the current second before adding the interval. */
        int64_t base  = seconds            * NANOSECONDS_PER_SECOND;
        int64_t delta = (int64_t)remaining * NANOSECONDS_PER_SECOND;

        timer_mod_ns(s->timer, sadd64_saturate(base, delta));
    }
    else
        timer_mod_ns(s->timer, now);
}

static uint64_t mac_ap_watchdog_read(void*    opaque,
                                     hwaddr   offset,
                                     unsigned size) {
    MacAPWatchdog* s = opaque;

    return s->regs[offset / sizeof(uint32_t)];
}

static void mac_ap_watchdog_write(void*    opaque,
                                  hwaddr   offset,
                                  uint64_t value,
                                  unsigned size) {
    MacAPWatchdog* s    = opaque;
    unsigned       word = offset / sizeof(uint32_t);

    s->regs[word] = value;
    /* Writing the panic scratch word leaves the timer schedule unchanged. */
    if (word != MAC_AP_PANIC_SCRATCH)
        mac_ap_watchdog_schedule(s);
}

static const MemoryRegionOps mac_ap_watchdog_ops = {
    .read       = mac_ap_watchdog_read,
    .write      = mac_ap_watchdog_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid      = { .min_access_size = 4, .max_access_size = 4 },
};

static void mac_ap_watchdog_realize(DeviceState* dev, Error** errp) {
    MacAPWatchdog* s = MAC_AP_WATCHDOG(dev);

    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, mac_ap_watchdog_expire, s);
    memory_region_init_io(&s->mmio,
                          OBJECT(dev),
                          &mac_ap_watchdog_ops,
                          s,
                          TYPE_MAC_AP_WATCHDOG,
                          sizeof(s->regs));
    /* Each board can map the individual words at distinct addresses. */
    for (unsigned i = 0; i < G_N_ELEMENTS(s->words); i++) {
        memory_region_init_alias(&s->words[i],
                                 OBJECT(dev),
                                 "ap-watchdog-word",
                                 &s->mmio,
                                 i * sizeof(uint32_t),
                                 sizeof(uint32_t));
        sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->words[i]);
    }
}

static void mac_ap_watchdog_unrealize(DeviceState* dev) {
    MacAPWatchdog* s = MAC_AP_WATCHDOG(dev);

    timer_free(s->timer);
}

void mac_ap_watchdog_create(MachineState* machine,
                            hwaddr        deadline,
                            hwaddr        config,
                            hwaddr        panic_scratch) {
    DeviceState*  dev    = qdev_new(TYPE_MAC_AP_WATCHDOG);
    SysBusDevice* busdev = SYS_BUS_DEVICE(dev);

    object_property_add_child(OBJECT(machine), "ap-watchdog", OBJECT(dev));
    sysbus_realize_and_unref(busdev, &error_fatal);

    sysbus_mmio_map(busdev, MAC_AP_DEADLINE, deadline);
    sysbus_mmio_map(busdev, MAC_AP_CONFIG, config);

    if (panic_scratch)
        sysbus_mmio_map(busdev, MAC_AP_PANIC_SCRATCH, panic_scratch);
}

static void mac_ap_watchdog_class_init(ObjectClass* oc, const void* data) {
    DeviceClass* dc = DEVICE_CLASS(oc);

    dc->realize        = mac_ap_watchdog_realize;
    dc->unrealize      = mac_ap_watchdog_unrealize;
    dc->user_creatable = false;
    device_class_set_legacy_reset(dc, mac_ap_watchdog_reset);
}

static const TypeInfo mac_ap_watchdog_types[] = {
    {
        .name          = TYPE_MAC_AP_WATCHDOG,
        .parent        = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(MacAPWatchdog),
        .class_init    = mac_ap_watchdog_class_init,
    },
};

DEFINE_TYPES(mac_ap_watchdog_types)
