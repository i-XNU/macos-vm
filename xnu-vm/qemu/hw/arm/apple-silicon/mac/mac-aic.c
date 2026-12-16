/*
 * Apple interrupt controller for one Mac boot CPU.
 *
 * Implements the Apple Interrupt Controller across AICv1, AICv2 and AICv3
 * hardware variants, including interrupt delivery, masking, acknowledgement,
 * pending interrupt tracking and timebase register access.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/sysbus.h"
#include "qapi/error.h"
#include "qemu/bitops.h"
#include "qemu/bswap.h"
#include "qemu/error-report.h"
#include "qemu/host-utils.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "target/arm/internals.h"
#include "mac-aic.h"
#include "mac-machine.h"

#define TYPE_MAC_AIC "apple-mac-aic"
OBJECT_DECLARE_SIMPLE_TYPE(MacAICState, MAC_AIC)

/* Capacity sets spacing. Firmware or the profile sets the input count. */
#define MAC_AIC_CAPACITY     4096
#define MAC_AIC_V1_CAPACITY  1024
#define MAC_AIC_MAX_DIES     2
#define MAC_AIC_DIE_SHIFT    24
#define MAC_AIC_TS_COUNT     16
#define MAC_AIC_TS_STRIDE    0x10
#define MAC_AIC_TS_ENABLE    BIT(31)
#define MAC_AIC_EVENT_IRQ    0x10000
#define MAC_AIC_DEFER_NS     64000

/* Offsets relative to the timebase range in the device tree. */
#define MAC_AIC_TIMEBASE_LOW  0x20
#define MAC_AIC_TIMEBASE_HIGH 0x28

/* Byte offsets in the controller aperture, including revision specific
 * aliases.
 */
enum {
    AIC_REVISION         = 0x0000,
    AIC_INFO             = 0x0004,
    AIC1_RESET           = 0x000c,
    AIC2_CAPACITY        = 0x000c,
    AIC2_RESET           = 0x0010,
    AIC2_CONFIG          = 0x0014,
    AIC1_WHOAMI          = 0x2000,
    AIC1_EVENT           = 0x2004,
    AIC1_IPI_SET         = 0x2008,
    AIC1_IPI_CLEAR       = 0x200c,
    AIC1_IPI_MASK_SET    = 0x2024,
    AIC1_IPI_MASK_CLEAR  = 0x2028,
    AIC1_IPI_DEFER_SET   = 0x202c,
    AIC1_IPI_DEFER_CLEAR = 0x2030,
    AIC1_ROUTING         = 0x3000,
    AIC1_BANKS           = 0x4000,
    AIC1_CPU0            = 0x5000,
    AIC1_TIMESTAMP       = 0x6000,
    AIC2_TIMESTAMP       = 0x1800,
    AIC2_IRQ_CONFIG      = 0x2000,
    AIC2_T8112_EVENT     = 0x8000,
    AIC2_EVENT           = 0xc000,
    AIC3_TIMESTAMP       = 0x1000,
    AIC3_IRQ_CONFIG      = 0x10000,
    AIC3_EVENT           = 0x40000,
};

enum {
    AIC1_IPI_NORMAL       = BIT(0),
    AIC1_IPI_SELF         = BIT(31),
    AIC1_IPI_BITS         = AIC1_IPI_NORMAL | AIC1_IPI_SELF,
    AIC1_EVENT_NORMAL_IPI = 0x40001,
    AIC1_EVENT_SELF_IPI   = 0x40002,
};

/* The hardware lays out separate word arrays for write-one operations and
 * state.
 */
typedef enum MacAICBank {
    AIC_SOFTWARE_SET,
    AIC_SOFTWARE_CLEAR,
    AIC_MASK_SET,
    AIC_MASK_CLEAR,
    AIC_IRQ_STATE,
    AIC_BANKS,
} MacAICBank;

typedef struct MacAICDie {
    /* Track masking, software requests, and device assertions independently. */
    uint32_t mask[MAC_AIC_CAPACITY     / 32];
    uint32_t software[MAC_AIC_CAPACITY / 32];
    uint32_t level[MAC_AIC_CAPACITY    / 32];
} MacAICDie;

typedef struct MacAIC3Layout {
    hwaddr   size;
    unsigned irq_count;
    bool     physical_timebase;
} MacAIC3Layout;

/*
 * These counts limit the interrupt numbers a board can use. The bitmap
 * offsets still use MAC_AIC_CAPACITY, so adding inputs for ANS leaves the
 * rest of the register layout unchanged.
 */
static const unsigned mac_aic2_inputs[] = {
    [MAC_AIC_V2]       = 1806,
    [MAC_AIC_V2_T8112] = 1152,
    [MAC_AIC_V2_T6020] = 1833, /* ANS2 delivers completions on input 1832. */
};

/* AICv3 aperture sizes and active input counts vary by SoC. */
static const MacAIC3Layout mac_aic3_layouts[] = {
    [MAC_AIC_V3]           = {
        .size              = 0x184000,
        .irq_count         = 1152,
        .physical_timebase = true,
    },
    [MAC_AIC_V3_T6030]     = {
        .size              = 0x184000,
        /* J514s and J516s use inputs through 1247. */
        .irq_count         = 1248,
        .physical_timebase = true,
    },
    [MAC_AIC_V3_T6031]     = {
        .size              = 0x1cc000,
        .irq_count         = 2367, /* M3 Max device trees use input 0x93e. */
    },
    [MAC_AIC_V3_T604X]     = {
        .size              = 0x1cc000,
        .irq_count         = 2592, /* T604x device trees use input 2583. */
    },
    [MAC_AIC_V3_T6050]     = {
        .size              = 0x1cc000,
        /* M5 Pro and M5 Max use inputs through 3503. */
        .irq_count         = 3520,
    },
    [MAC_AIC_V3_T6050_ULTRA] = {
        .size                = 0x1cc000,
        /* J775dAP uses inputs through 4059 on die 0. */
        .irq_count           = 4064,
    },
    [MAC_AIC_V3_T8132]     = {
        .size              = 0x1cc000,
        .irq_count         = 1536,
        .physical_timebase = true,
    },
    [MAC_AIC_V3_T8142]     = {
        .size              = 0x1cc000,
        .irq_count         = 1760, /* J704AP uses inputs through 1740. */
        .physical_timebase = true,
    },
};

struct MacAICState {
    SysBusDevice  parent_obj;
    MemoryRegion  mmio;
    ARMCPU*       cpu;
    MacAICVersion version;
    qemu_irq      irq;
    hwaddr        size;
    hwaddr        timebase;
    hwaddr        event;
    hwaddr        timestamp_base;
    hwaddr        bitmap_base;
    hwaddr        die_stride;
    unsigned      irq_count;
    unsigned      num_dies;
    unsigned      bank_words;
    unsigned      timestamp_count;
    uint32_t*     registers;
    MacAICDie     dies[MAC_AIC_MAX_DIES];
    uint32_t      routes[MAC_AIC_V1_CAPACITY / 32];
    uint32_t      ipi, deferred_ipi, ipi_mask;
    QEMUTimer*    deferred_timer;
    uint32_t      timestamp_select[MAC_AIC_TS_COUNT];
    uint64_t      timestamp[MAC_AIC_TS_COUNT];
};

static MacAICBank mac_aic_bank(MacAICState* s,
                               hwaddr       offset,
                               MacAICDie**  die,
                               unsigned*    word) {
    hwaddr relative, idx;

    unsigned stride = s->bank_words * sizeof(uint32_t);

    if (offset < s->bitmap_base)
        return AIC_BANKS;

    /* Only AICv2 and AICv3 include configuration space in the die stride. */
    relative  = offset   - s->bitmap_base;
    idx     = relative / s->die_stride;
    relative %= s->die_stride;

    if (idx >= s->num_dies || relative >= AIC_BANKS * stride)
        return AIC_BANKS;

    *die  = &s->dies[idx];
    *word = relative % stride / sizeof(uint32_t);

    return relative / stride;
}

static uint32_t mac_aic_pending(MacAICState*     s,
                                const MacAICDie* die,
                                unsigned         word) {
    /* Ignore padding bits in a die's final active word. */
    unsigned count   = MIN(32, s->irq_count - word * 32);
    uint32_t pending = (die->level[word] | die->software[word]) &
                       ~die->mask[word] & MAKE_64BIT_MASK(0, count);

    /* AICv1 sources also need an explicit route to CPU 0. */
    return s->version == MAC_AIC_V1 ? pending & s->routes[word] : pending;
}

static uint32_t mac_aic_peek_event(MacAICState* s) {

    if (s->version == MAC_AIC_V2 && !(s->registers[AIC2_CONFIG / 4] & 1))
        return 0;

    /* Deliver an enabled IPI first, then scan external inputs in die order. */
    if (s->ipi & ~s->ipi_mask & AIC1_IPI_SELF)
        return AIC1_EVENT_SELF_IPI;
    if (s->ipi & ~s->ipi_mask & AIC1_IPI_NORMAL)
        return AIC1_EVENT_NORMAL_IPI;

    for (unsigned die = 0; die < s->num_dies; die++) {
        for (unsigned word = 0; word < DIV_ROUND_UP(s->irq_count, 32); word++) {
            uint32_t pending = mac_aic_pending(s, &s->dies[die], word);

            if (pending)
                return (die << MAC_AIC_DIE_SHIFT) |
                       MAC_AIC_EVENT_IRQ          |
                       (word * 32 + ctz32(pending));
        }
    }

    return 0;
}

static void mac_aic_update(MacAICState* s) {
    qemu_set_irq(s->irq, mac_aic_peek_event(s) != 0);
}

static uint32_t mac_aic_ack(MacAICState* s) {
    uint32_t event = mac_aic_peek_event(s);
    unsigned irq   = event & 0xffff;

    /* Reading IACK masks the selected source until the guest re-enables it. */
    if (event & MAC_AIC_EVENT_IRQ) {
        MacAICDie* die = &s->dies[event >> MAC_AIC_DIE_SHIFT];

        die->mask[irq / 32] |= BIT(irq % 32);
    }
    else if (event) {
        s->ipi_mask |= event == AIC1_EVENT_SELF_IPI ? AIC1_IPI_SELF
                                                    : AIC1_IPI_NORMAL;
    }
    mac_aic_update(s);
    return event;
}

static void mac_aic_input(void* opaque, int input, int level) {
    MacAICState* s   = opaque;
    unsigned     die = input   / s->irq_count;
    unsigned     irq = input   % s->irq_count;
    uint32_t     bit = BIT(irq % 32);

    uint32_t* levels = &s->dies[die].level[irq / 32];
    uint32_t  select = MAC_AIC_TS_ENABLE | (die << MAC_AIC_DIE_SHIFT) | irq;

    /* UART polling can re-drive an unchanged line. Avoid scanning every die. */
    if (!!(*levels & bit) == !!level)
        return;
    /* All slots capturing the same rising edge see the same counter value. */
    if (level) {
        bool     sampled = false;
        uint64_t counter = 0;

        for (unsigned slot = 0; slot < s->timestamp_count; slot++) {
            if (s->timestamp_select[slot] == select) {
                if (!sampled) {
                    counter = gt_get_countervalue(&s->cpu->env);
                    sampled = true;
                }
                s->timestamp[slot] = counter;
            }
        }
    }

    *levels = level ? *levels | bit : *levels & ~bit;

    mac_aic_update(s);
}

static void mac_aic_deliver_deferred(void* opaque) {
    MacAICState* s = opaque;

    s->ipi         |= s->deferred_ipi;
    s->deferred_ipi = 0;

    mac_aic_update(s);
}

static void mac_aic_reset(DeviceState* dev) {
    MacAICState* s = MAC_AIC(dev);

    /* Reset the guest programmed state. Input levels follow the attached
     * devices.
     */
    memset(s->registers, 0, s->size);
    for (unsigned die = 0; die < s->num_dies; die++) {
        memset(s->dies[die].mask,     0xff, sizeof(s->dies[die].mask));
        memset(s->dies[die].software, 0,    sizeof(s->dies[die].software));
    }
    memset(s->routes,           0, sizeof(s->routes));
    memset(s->timestamp_select, 0, sizeof(s->timestamp_select));
    memset(s->timestamp,        0, sizeof(s->timestamp));
    s->ipi          = 0;
    s->deferred_ipi = 0;
    s->ipi_mask     = AIC1_IPI_BITS;
    timer_del(s->deferred_timer);
    mac_aic_update(s);
}

static hwaddr mac_aic_offset(MacAICState* s, hwaddr address) {
    /* The CPU-local window and the current-CPU window both address CPU 0. */
    if (s->version == MAC_AIC_V1 &&
        address >= AIC1_CPU0     &&
        address < AIC1_CPU0 + 0x80)
        return address - AIC1_CPU0 + AIC1_WHOAMI;
    return address;
}

static uint64_t mac_aic_read(void* opaque, hwaddr address, unsigned size) {
    MacAICDie*   die;
    unsigned     word;

    MacAICState* s      = opaque;
    hwaddr       offset = mac_aic_offset(s, address);
    hwaddr       ts     = offset - s->timestamp_base;

    if (offset == s->event)
        return mac_aic_ack(s);
    /* Expose the guest counter through the AIC timebase's split registers. */
    if (offset == s->timebase + MAC_AIC_TIMEBASE_LOW ||
        offset == s->timebase + MAC_AIC_TIMEBASE_HIGH) {
        uint64_t counter = gt_get_countervalue(&s->cpu->env);

        return offset == s->timebase + MAC_AIC_TIMEBASE_LOW ? (uint32_t)counter
                                                            : counter >> 32;
    }

    if (ts < s->timestamp_count * MAC_AIC_TS_STRIDE) {
        unsigned slot = ts / MAC_AIC_TS_STRIDE;

        switch (ts % MAC_AIC_TS_STRIDE) {
        case 0:
            return s->timestamp_select[slot];
        case 8:
            return (uint32_t)s->timestamp[slot];
        case 12:
            return s->timestamp[slot] >> 32;
        default:
            return 0;
        }
    }

    switch (mac_aic_bank(s, offset, &die, &word)) {
    case AIC_MASK_SET:
    case AIC_MASK_CLEAR:
        return die->mask[word];
    case AIC_IRQ_STATE:
        return die->level[word] | die->software[word];
    default:
        break;
    }
    switch (offset) {
    case AIC_REVISION:
        return s->version == MAC_AIC_V1 ? 2 : 4;
    case AIC_INFO:
        /* Encode the highest die index and the active input count per die. */
        return ((s->num_dies - 1) << MAC_AIC_DIE_SHIFT) | s->irq_count;
    case AIC2_CAPACITY:
        if (s->version == MAC_AIC_V2)
            return (s->num_dies << MAC_AIC_DIE_SHIFT)   | MAC_AIC_CAPACITY;
        break;
    case AIC2_RESET:
        if (s->version == MAC_AIC_V2)
            return 0;
        break;
    case AIC1_WHOAMI:
        if (s->version == MAC_AIC_V1)
            return 0;
        break;
    case AIC1_IPI_MASK_SET:
    case AIC1_IPI_MASK_CLEAR:
        if (s->version == MAC_AIC_V1)
            return s->ipi_mask;
        break;
    }

    /* Back the remaining configuration registers with simple readback storage. */
    return s->registers[offset / 4];
}

static void mac_aic_v1_write(MacAICState* s, hwaddr offset, uint32_t value) {
    uint32_t ipi = value & AIC1_IPI_BITS;

    if (offset >= AIC1_ROUTING &&
        offset <  AIC1_ROUTING + s->irq_count  * sizeof(uint32_t)) {
        unsigned irq = (offset - AIC1_ROUTING) / sizeof(uint32_t);

        /* Record the CPU 0 route for the pending-source scan. */
        if (value & 1)
            set_bit32(irq, s->routes);
        else
            clear_bit32(irq, s->routes);
        s->registers[offset / 4] = value;
        return;
    }
    switch (offset) {
    case AIC1_IPI_SET:
        s->ipi |= ipi;
        break;
    case AIC1_IPI_CLEAR:
        s->ipi &= ~ipi;
        break;
    case AIC1_IPI_MASK_SET:
        s->ipi_mask |= ipi;
        break;
    case AIC1_IPI_MASK_CLEAR:
        s->ipi_mask &= ~ipi;
        break;
    case AIC1_IPI_DEFER_SET:
        s->deferred_ipi |= ipi;
        /* Coalesce requests within the pending virtual timer interval. */
        if (ipi && !timer_pending(s->deferred_timer)) {
            int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

            timer_mod_ns(s->deferred_timer,
                         sadd64_saturate(now, MAC_AIC_DEFER_NS));
        }
        break;
    case AIC1_IPI_DEFER_CLEAR:
        s->deferred_ipi &= ~ipi;
        if (!s->deferred_ipi)
            timer_del(s->deferred_timer);
        break;
    default:
        s->registers[offset / 4] = value;
        break;
    }
}

static void mac_aic_write(void*    opaque,
                          hwaddr   address,
                          uint64_t data,
                          unsigned size) {
    MacAICDie*   die;
    unsigned     word;

    MacAICState* s      = opaque;
    hwaddr       offset = mac_aic_offset(s, address);
    hwaddr       ts     = offset - s->timestamp_base;
    uint32_t     value  = data;

    if ((s->version == MAC_AIC_V1 &&
         offset     == AIC1_RESET) ||
        (s->version == MAC_AIC_V2 &&
         offset     == AIC2_RESET &&
         (value & 1))) {
        mac_aic_reset(DEVICE(s));
        return;
    }

    /* Reprogramming a slot invalidates the previously captured timestamp. */
    if (ts < s->timestamp_count * MAC_AIC_TS_STRIDE) {
        if (ts % MAC_AIC_TS_STRIDE == 0) {
            uint32_t select_mask = s->version == MAC_AIC_V1 ? 0x303ff
                                                            : 0x070007ff;

            /* Larger AICv3 dies require all 12 bits of the IRQ number. */
            if (s->irq_count > BIT(11))
                select_mask |= BIT(11);
            s->timestamp_select[ts / MAC_AIC_TS_STRIDE] =
                value & (MAC_AIC_TS_ENABLE | select_mask);
            s->timestamp[ts / MAC_AIC_TS_STRIDE]        = 0;
        }
        return;
    }

    switch (mac_aic_bank(s, offset, &die, &word)) {
    case AIC_SOFTWARE_SET:
        die->software[word] |= value;
        break;
    case AIC_SOFTWARE_CLEAR:
        die->software[word] &= ~value;
        break;
    case AIC_MASK_SET:
        die->mask[word] |= value;
        break;
    case AIC_MASK_CLEAR:
        die->mask[word] &= ~value;
        break;
    case AIC_IRQ_STATE:
        return;
    case AIC_BANKS:
        if (s->version == MAC_AIC_V1)
            mac_aic_v1_write(s, offset, value);
        else {
            s->registers[offset / 4] = value;
            /* Only the enable bit affects delivery outside the banks. */
            if (offset != AIC2_CONFIG)
                return;
        }
        break;
    }

    mac_aic_update(s);
}

static const MemoryRegionOps mac_aic_ops = {
    .read       = mac_aic_read,
    .write      = mac_aic_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    /* QEMU splits accepted 64-bit accesses into
    *  32-bit register transactions. */
    .valid      = { .min_access_size = 4, .max_access_size = 8 },
    .impl       = { .min_access_size = 4, .max_access_size = 4 },
};

static void mac_aic_realize(DeviceState* dev, Error** errp) {
    MacAICState* s = MAC_AIC(dev);

    s->registers      = g_malloc0(s->size);
    s->deferred_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL,
                                     mac_aic_deliver_deferred,
                                     s);
    memory_region_init_io(&s->mmio,
                          OBJECT(dev),
                          &mac_aic_ops,
                          s,
                          TYPE_MAC_AIC,
                          s->size);
    sysbus_init_mmio(SYS_BUS_DEVICE(dev), &s->mmio);
    sysbus_init_irq(SYS_BUS_DEVICE(dev),  &s->irq);
    qdev_init_gpio_in(dev, mac_aic_input, s->num_dies * s->irq_count);
    mac_aic_reset(dev);
}

MacAICState* mac_aic_create(MachineState* machine,
                            ARMCPU*       cpu,
                            AppleDTNode*  soc,
                            hwaddr        io_base,
                            MacAICVersion version,
                            unsigned      num_dies) {
    DeviceState*         dev;
    MacAICState*         s;

    AppleDTNode*       node     = mac_dt_node(soc, "aic");
    AppleDTNode*       timebase = mac_dt_node(soc, "aic-timebase");
    const AppleDTProp* reg      = mac_dt_property(node,     "reg", 16);
    const AppleDTProp* time_reg = mac_dt_property(timebase, "reg", 16);

    hwaddr             offset = ldq_le_p(reg->data);
    hwaddr             size   = ldq_le_p(reg->data + 8);
    hwaddr             base   = mac_mmio_address("AIC", io_base, offset, size);

    hwaddr             timer      = ldq_le_p(time_reg->data);
    hwaddr             timer_size = ldq_le_p(time_reg->data + 8);
    hwaddr             timer_base;

    uint32_t timestamps = apple_dt_get_prop_u32(node,
                                                "#shared-timestamps",
                                                &error_fatal);

    const MacAIC3Layout* aic3              = NULL;
    hwaddr               expected_size     = 0x50000;
    bool                 physical_timebase = false;

    assert(num_dies >= 1 && num_dies <= MAC_AIC_MAX_DIES);
    assert(version != MAC_AIC_V1 || num_dies == 1);
    assert((unsigned)version < G_N_ELEMENTS(mac_aic3_layouts));

    if (version == MAC_AIC_V1)
        expected_size = 0xc000;
    else if (version == MAC_AIC_V2_T8112) {
        expected_size     = 0x20000;
        physical_timebase = true;
    }
    else if (version >= MAC_AIC_V3) {
        aic3              = &mac_aic3_layouts[version];
        expected_size     = aic3->size;
        physical_timebase = aic3->physical_timebase;
    }

    if (size != expected_size                    ||
        !QEMU_IS_ALIGNED(base, sizeof(uint32_t)) ||
        timestamps > MAC_AIC_TS_COUNT) {
        error_setg(&error_fatal,
                   "Invalid Mac AIC register or timestamp layout");
    }

    /* Compare in the address space used by this board before subtracting. */
    timer_base = physical_timebase ? base : offset;
    if (timer_size < MAC_AIC_TIMEBASE_HIGH + sizeof(uint32_t) ||
        timer_size > size                                     ||
        timer < timer_base                                    ||
        timer - timer_base > size - timer_size                ||
        !QEMU_IS_ALIGNED(timer - timer_base, sizeof(uint32_t)))
        error_setg(&error_fatal, "Invalid Mac AIC timebase range");

    if (physical_timebase)
        timer -= io_base;

    dev    = qdev_new(TYPE_MAC_AIC);
    s      = MAC_AIC(dev);
    s->cpu = cpu;

    /* AICv3 layouts reuse the AICv2 event and interrupt bitmap behavior. */
    s->version         = version == MAC_AIC_V1 ? MAC_AIC_V1 : MAC_AIC_V2;
    s->num_dies        = num_dies;
    s->size            = size;
    s->timebase        = timer - offset;
    s->timestamp_count = timestamps;

    if (version == MAC_AIC_V1) {
        AppleDTProp* ipid = mac_dt_property(node, "ipid-mask", 4);

        if (ipid->len % 4 || ipid->len > MAC_AIC_V1_CAPACITY / 8) {
            error_report("Invalid Mac AIC ipid-mask");
            exit(1);
        }
        /* The firmware mask gives the number of inputs it can address. */
        s->irq_count      = ipid->len * 8;
        s->bank_words     = MAC_AIC_V1_CAPACITY / 32;
        s->bitmap_base    = AIC1_BANKS;
        s->event          = AIC1_EVENT;
        s->timestamp_base = AIC1_TIMESTAMP;
    }
    else if (aic3) {
        s->irq_count      = aic3->irq_count;
        s->bitmap_base    = AIC3_IRQ_CONFIG + MAC_AIC_CAPACITY * sizeof(uint32_t);
        s->event          = AIC3_EVENT;
        s->timestamp_base = AIC3_TIMESTAMP;
    }
    else {
        s->irq_count      = mac_aic2_inputs[version];
        s->bitmap_base    = AIC2_IRQ_CONFIG + MAC_AIC_CAPACITY * sizeof(uint32_t);
        s->event          = version == MAC_AIC_V2_T8112 ? AIC2_T8112_EVENT
                                                        : AIC2_EVENT;
        s->timestamp_base = AIC2_TIMESTAMP;
    }

    if (s->version == MAC_AIC_V2) {
        s->bank_words = MAC_AIC_CAPACITY / 32;
        apple_dt_set_prop_u64(node, "aic-iack-offset", s->event);
    }

    s->die_stride = AIC_BANKS * s->bank_words * sizeof(uint32_t);
    /* Later revisions include a full per-input configuration table per die. */
    if (s->version == MAC_AIC_V2)
        s->die_stride += MAC_AIC_CAPACITY * sizeof(uint32_t);
    if (aic3) {
        /* Supply the die strides normally populated by the bootloader. */
        apple_dt_set_prop_u32(node, "extintrcfg-stride",   s->die_stride);
        apple_dt_set_prop_u32(node, "intmaskset-stride",   s->die_stride);
        apple_dt_set_prop_u32(node, "intmaskclear-stride", s->die_stride);
        apple_dt_set_prop_u32(node, "hwintmon-stride",     s->die_stride);
    }
    apple_dt_set_prop_u32(node, "#main-cpus", 1);
    object_property_add_child(OBJECT(machine), "aic", OBJECT(dev));
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, io_base + offset);
    sysbus_connect_irq(SYS_BUS_DEVICE(dev), 0,
                       qdev_get_gpio_in(DEVICE(cpu), ARM_CPU_IRQ));
    return s;
}

qemu_irq mac_aic_irq(MacAICState* s, unsigned specifier) {
    /* Apple device trees place the die number above the 12-bit input. */
    unsigned die = specifier / MAC_AIC_CAPACITY;
    unsigned irq = specifier % MAC_AIC_CAPACITY;

    if (die >= s->num_dies || irq >= s->irq_count) {
        error_report("Invalid Mac AIC input %u on die %u", irq, die);
        exit(1);
    }
    /* Number GPIO inputs consecutively, with irq_count inputs per die. */
    return qdev_get_gpio_in(DEVICE(s), die * s->irq_count + irq);
}

static void mac_aic_unrealize(DeviceState* dev) {
    MacAICState* s = MAC_AIC(dev);

    timer_free(s->deferred_timer);
    g_free(s->registers);
}

static void mac_aic_class_init(ObjectClass* klass, const void* data) {
    DeviceClass* dc = DEVICE_CLASS(klass);

    dc->realize        = mac_aic_realize;
    dc->unrealize      = mac_aic_unrealize;
    dc->user_creatable = false;
    device_class_set_legacy_reset(dc, mac_aic_reset);
}

static const TypeInfo mac_aic_types[] = {
    {
        .name          = TYPE_MAC_AIC,
        .parent        = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(MacAICState),
        .class_init    = mac_aic_class_init,
    },
};

DEFINE_TYPES(mac_aic_types)
