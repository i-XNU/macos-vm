/* Minimal single die AIC2 model for iPhone machines.
 *
 * Defines the controller state, register window size, interrupt capacity and
 * interfaces for initializing the controller and connecting peripheral
 * interrupt lines.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#ifndef HW_ARM_APPLE_SILICON_AIC2_H
#define HW_ARM_APPLE_SILICON_AIC2_H

/* MemoryRegion types and guest MMIO mapping interfaces. */
#include "system/memory.h"
/* QEMU interrupt lines and callback adapters. */
#include "hw/core/irq.h"
/* ARMCPU type shared by board/register interfaces. */
#include "target/arm/cpu.h"

/*
 * AIC2 models: 1024 inputs on the A15/A16 and iOS 17 profiles,
 *              2048 on iOS 18 and later.
 * The input count determines each bitmap bank's size.
 */
/* A15/A16 and iOS 17 input count. */
#define AIC2_IRQ_COUNT     1024
/* Capacity also covering newer monitor guests. */
#define AIC2_MAX_IRQ_COUNT 2048
/* Fixed 128 KiB model window. */
#define AIC2_MMIO_SIZE     0x20000
/* The boot CPU can acknowledge one unmasked IRQ per read. */
#define AIC2_ACK_OFFSET    0xc000

typedef struct AppleAIC2 {
    /* MMIO object embedded in the owning machine.                  */
    MemoryRegion iomem;
    /* Borrowed CPU used for the architectural timebase.            */
    ARMCPU*      counter_cpu;
    /* Output connected to the CPU normal IRQ input.                */
    qemu_irq     cpu_irq;
    /* Backing words for modeled configuration/passive registers.   */
    uint32_t registers[AIC2_MMIO_SIZE / sizeof(uint32_t)];
    /* Active input count; always a whole number of bitmap words.   */
    unsigned irq_count;
    /* One bit suppresses delivery of the corresponding IRQ.        */
    uint32_t mask[AIC2_MAX_IRQ_COUNT / 32];
    /* Software generated pending bits persist until cleared.       */
    uint32_t software[AIC2_MAX_IRQ_COUNT / 32];
    /* Current external pin levels, independent of acknowledgement. */
    uint32_t level[AIC2_MAX_IRQ_COUNT / 32];
} AppleAIC2;

/* The containing machine owns the state and must outlive the memory region. */
/*
 * Map `aic` into memory at the provided `base` address and connect it to
 * the `cpu`.
 * `owner`, `memory` and `cpu` are borrowed QEMU objects. The enclosing
 * machine keeps them and the embedded AIC state alive.
 * Initialization masks all inputs so the driver explicitly enables delivery.
 */
void apple_aic2_init(AppleAIC2*    aic,
                     Object*       owner,
                     MemoryRegion* memory,
                     hwaddr        base,
                     ARMCPU*       cpu,
                     unsigned      irq_count);
/*
 * Return a QEMU input callback for one IRQ number. Per-device callers wire
 * this to their output. Changes update the shared bitmap and immediately
 * recomputes CPU IRQ level.
 */
qemu_irq apple_aic2_input(AppleAIC2* aic, unsigned irq);

#endif
