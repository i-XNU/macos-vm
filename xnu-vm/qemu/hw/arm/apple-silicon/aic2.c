/* Minimal AIC2 MMIO, pending state and IRQ delivery for one CPU.
 *
 * Implements memory mapped interrupt controller registers, pending interrupts,
 * interrupt masking, acknowledgement, timebase reads and interrupt delivery to
 * the CPU.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

 /* QEMU configuration, platform and standard-library declarations. */
#include "qemu/osdep.h"
/* AIC2 state and device facing interrupt inputs. */
#include "aic2.h"
/* ARM kernel boot interfaces. */
#include "hw/arm/boot.h"
/* gt_get_countervalue() for timebase reads. */
#include "target/arm/internals.h"

/*
 * Small register surface used by the pinned kernel drivers. Generic backing
 * words retain ordinary writes. Pending/mask banks and acknowledge/timebase
 * reads require explicit behavior below.
 */
enum {
    /* Revision read by the driver during probe.                    */
    AIC2_REVISION      = 0x0000,
    /* Advertises input count for the single modeled die.           */
    AIC2_INFO          = 0x0004,
    /* Capability word combines count with the chosen model flag.   */
    AIC2_CAPABILITIES  = 0x000c,
    /* Reset request/status; this model completes it synchronously. */
    AIC2_RESET         = 0x0010,
    /* Bit 0 gates the CPU IRQ line.                                */
    AIC2_CONFIG        = 0x0014,
    /* Start of one configuration word per interrupt.               */
    AIC2_IRQ_CONFIG    = 0x2000,
    /* Low counter word.                                            */
    AIC2_TIMEBASE_LOW  = 0x1c000,
    /* High counter word from the same CPU timebase.                */
    AIC2_TIMEBASE_HIGH = 0x1c004,
};

/*
 * The first five enum values are deliberately contiguous in memory: Their
 * numeric value is the bank index decoded from the MMIO offset.
 * OTHER_REGISTERS is both the bank count limit and the fallback sentinel.
 */
typedef enum Aic2Bank {
    AIC2_SOFTWARE_SET,
    AIC2_SOFTWARE_CLEAR,
    AIC2_MASK_SET,
    AIC2_MASK_CLEAR,
    AIC2_IRQ_STATE,
    AIC2_OTHER_REGISTERS,
} Aic2Bank;

/*
 * Decode a bitmap bank access after the per interrupt configuration array.
 * Each bank contains irq_count bits, or irq_count/8 bytes. Return
 * its 32-bit word index separately so read/write handlers share exactly the
 * same address arithmetic.
 */
static Aic2Bank aic2_bank(const AppleAIC2* s, hwaddr offset, unsigned* word) {
    /* A profile supplies one configuration word per interrupt. */
    hwaddr first = AIC2_IRQ_CONFIG + s->irq_count * sizeof(uint32_t);
    /* Convert the number of interrupt bits into bytes occupied by one complete
     *bank. */
    unsigned stride = s->irq_count / 8;

    /* Return a sentinel if this offset is outside the bitmap banks. */
    if (offset < first || offset >= first + AIC2_OTHER_REGISTERS * stride)
        return AIC2_OTHER_REGISTERS;
    /* Modulo selects the position within a bank; divide by four to address a
     * uint32_t word. */
    *word = (offset - first) % stride / sizeof(uint32_t);
    /* The remaining quotient selects SOFTWARE_SET through IRQ_STATE in enum
     * order. */
    return (offset - first) / stride;
}

/*
 * Software requests and active external levels are independent sources.
 * Combine them before applying the mask so acknowledging one source never
 * loses another source on the same IRQ.
 */
static uint32_t aic2_pending(const AppleAIC2* s, unsigned group) {
    return (s->software[group] | s->level[group]) & ~s->mask[group];
}

/*
 * Recompute a level sensitive CPU IRQ from all active groups. Keep the input
 * state even when global delivery is disabled; enabling CONFIG later must
 * expose already pending interrupts.
 */
static void aic2_update(AppleAIC2* s) {
    if (s->registers[AIC2_CONFIG / 4] & 1) {
        for (unsigned i = 0; i < s->irq_count / 32; ++i) {
            if (aic2_pending(s, i)) {
                qemu_irq_raise(s->cpu_irq);
                return;
            }
        }
    }
    qemu_irq_lower(s->cpu_irq);
}

/*
 * QEMU invokes this callback when a device changes its interrupt pin.
 * The callback argument identifies the input; level is its new state, not an
 * acknowledge command.
 */
static void aic2_input(void* opaque, int irq, int level) {
    AppleAIC2* s = opaque;
    /* Select the bit within the input's group of 32; the quotient below
     * selects its word. */
    uint32_t bit = 1U << (irq & 31);

    /* Validate the wiring before using the interrupt number as an
     * array index. */
    assert(irq >= 0 && (unsigned)irq < s->irq_count);
    /* Replace only this external pin's level. Software state and all other
     * pins survive. */
    s->level[irq / 32] &= ~bit;
    /* A high pin sets the bit back; a low pin leaves it cleared. */
    if (level)
        s->level[irq / 32] |= bit;
    aic2_update(s);
}

/*
 * Reads with side effects are confined to the acknowledge word. Status reads
 * report current state, and timebase reads reuse the architectural counter
 * that also drives the CPU timers.
 */
static uint64_t aic2_read(void* opaque, hwaddr offset, unsigned size) {
    unsigned word;

    AppleAIC2* s = opaque;

    switch (offset) {
    case AIC2_REVISION:
        return 4; /* Revision reported by this model. */
    case AIC2_INFO:
        /* Number of IRQ inputs on the single modeled die. */
        return s->irq_count;
    /*
     * The profile dependent count occupies the low bits; bit 24 is the
     * model's advertised capability flag.
     */
    case AIC2_CAPABILITIES:
        return (1U << 24) | s->irq_count;
    case AIC2_RESET:
        return 0; /* Reset completes synchronously. */
    /*
     * Scan low input numbers first. An acknowledged IRQ is masked until the
     * driver unmasks it. The underlying level/software request is not silently
     * consumed.
     */
    case AIC2_ACK_OFFSET:
        for (unsigned i = 0; i < s->irq_count / 32; ++i) {
            uint32_t pending = aic2_pending(s, i);
            if (pending) {
                /* pending is nonzero, so counting trailing zeros safely
                 * selects its lowest set bit. */
                unsigned bit = ctz32(pending);
                /*
                 * Auto masking prevents immediate redispatch while the handler
                 * services this source.
                 */
                s->mask[i] |= 1U << bit;
                aic2_update(s);
                /* Encode a valid normal IRQ event in bit 16 plus the flattened
                 * interrupt number. */
                return 0x10000 | (i * 32 + bit);
            }
        }
        /*
         * The scan found no unmasked request. CONFIG controls the CPU IRQ line
         * separately from this acknowledge register.
         */
        return 0;
    case AIC2_TIMEBASE_LOW:
    case AIC2_TIMEBASE_HIGH: {
        /* The MMIO layer splits wide reads into two 32-bit callbacks. */
        uint64_t count = gt_get_countervalue(&s->counter_cpu->env);

        return offset == AIC2_TIMEBASE_HIGH ? count >> 32 : (uint32_t)count;
    }
    default:
        /*
         * Both mask aliases read the same state. IRQ_STATE includes masked
         * sources because masking changes delivery, not the device's physical
         * level.
         */
        switch (aic2_bank(s, offset, &word)) {
        case AIC2_MASK_SET:
        case AIC2_MASK_CLEAR:
            return s->mask[word];
        case AIC2_IRQ_STATE:
            return s->level[word] | s->software[word];
        default:
            /*
             * All other in-range addresses are passive 32-bit backing words.
             * No unspecified hardware action is inferred.
             */
            return s->registers[offset / 4];
        }
    }
}

/*
 * The SET/CLEAR aliases are write-one operations, not assignments to the full
 * bitmap. Recompute the CPU line after every write so pending IRQs become
 * visible immediately after unmasking.
 */
static void aic2_write(void*    opaque,
                       hwaddr   offset,
                       uint64_t value,
                       unsigned size) {
    unsigned word;

    AppleAIC2* s = opaque;

    /*
     * Reset configuration and software requests, then mask every input.
     * Preserve external levels: reset does not make an attached device
     * deassert its wire.
     */
    if (offset == AIC2_RESET && (value & 1)) {
        memset(s->registers, 0, sizeof(s->registers));
        memset(s->software,  0, sizeof(s->software));
        /* All one masks hold requests until the guest has installed its
         * handlers. */
        memset(s->mask, 0xff, sizeof(s->mask));
    }
    else {
        switch (aic2_bank(s, offset, &word)) {
        /* OR sets only written one bits. Writing zero does not discard an
         * existing request. */
        case AIC2_SOFTWARE_SET:
            s->software[word] |= value;
            break;
        /*
         * AND with the complement clears only requested software bits,
         * independently of external pins.
         */
        case AIC2_SOFTWARE_CLEAR:
            s->software[word] &= ~value;
            break;
        /* Masking suppresses delivery but preserves pending state for a later
         * unmask. */
        case AIC2_MASK_SET:
            s->mask[word] |= value;
            break;
        /* Unmask the selected inputs. aic2_update() can reassert the IRQ. */
        case AIC2_MASK_CLEAR:
            s->mask[word] &= ~value;
            break;
        default:
            /*
             * Ordinary configuration words keep the low 32 bits, matching the
             * implemented access width.
             */
            s->registers[offset / 4] = value;
            break;
        }
    }
    aic2_update(s);
}

/*
 * Guest registers are little-endian. Allow guest requests of four or eight
 * bytes, but ask QEMU to implement them as four-byte callbacks so bitmap
 * aliases retain word-sized write semantics.
 */
static const MemoryRegionOps aic2_ops = {
    .read       = aic2_read,
    .write      = aic2_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid      = {.min_access_size = 4, .max_access_size = 8},
    .impl       = {.min_access_size = 4, .max_access_size = 4},
};

/*
 * Install an embedded device rather than allocating a second machine owned
 * object. The machine owns this state and QEMU retains its address as the MMIO
 * callback opaque pointer.
 */
void apple_aic2_init(AppleAIC2*    aic,
                     Object*       owner,
                     MemoryRegion* memory,
                     hwaddr        base,
                     ARMCPU*       cpu,
                     unsigned      irq_count) {
    /*
     * Bitmap arithmetic requires a positive multiple of 32 and cannot exceed
     * the fixed storage capacity.
     */
    assert(irq_count > 0  && irq_count <= AIC2_MAX_IRQ_COUNT &&
           irq_count % 32 == 0);

    aic->irq_count   = irq_count;
    aic->counter_cpu = cpu;
    /*
     * AIC2 normal interrupts drive IRQ. The board wires architectural timer
     * FIQ outputs separately.
     */
    aic->cpu_irq = qdev_get_gpio_in(DEVICE(cpu), ARM_CPU_IRQ);
    memset(aic->mask, 0xff, sizeof(aic->mask));
    /* Map the fixed 128 KiB AIC2 window at the device tree base. */
    memory_region_init_io(&aic->iomem,
                          owner,
                          &aic2_ops,
                          aic,
                          "t8110.aic2",
                          AIC2_MMIO_SIZE);
    memory_region_add_subregion(memory, base, &aic->iomem);
}

/*
 * Allocate a device facing input line carrying the interrupt number as
 * callback data. Its state pointer remains valid for the enclosing machine's
 * lifetime.
 */
qemu_irq apple_aic2_input(AppleAIC2* aic, unsigned irq) {
    assert(irq < aic->irq_count);
    return qemu_allocate_irq(aic2_input, aic, irq);
}
