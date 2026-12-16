/*
 * Defines the supported interrupt controller versions and provides interfaces
 * for creating the controller and connecting peripheral interrupts to it.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef HW_ARM_APPLE_SILICON_MAC_AIC_H
#define HW_ARM_APPLE_SILICON_MAC_AIC_H

#include "hw/arm/apple-silicon/dt.h"
#include "hw/core/boards.h"
#include "hw/core/irq.h"
#include "target/arm/cpu.h"

/* Controller generation and SoC specific register layouts. */
typedef enum MacAICVersion {
    MAC_AIC_V1,
    MAC_AIC_V2,
    MAC_AIC_V2_T8112,
    MAC_AIC_V2_T6020,
    MAC_AIC_V3,
    MAC_AIC_V3_T6030,
    MAC_AIC_V3_T6031,
    MAC_AIC_V3_T604X,
    MAC_AIC_V3_T6050,
    MAC_AIC_V3_T6050_ULTRA,
    MAC_AIC_V3_T8132,
    MAC_AIC_V3_T8142,
} MacAICVersion;

typedef struct MacAICState MacAICState;

MacAICState* mac_aic_create(MachineState* machine,
                            ARMCPU*       cpu,
                            AppleDTNode*  soc,
                            hwaddr        io_base,
                            MacAICVersion version,
                            unsigned      num_dies);

/* Resolve a firmware interrupt specifier to a GPIO input on the controller. */
qemu_irq mac_aic_irq(MacAICState* s, unsigned specifier);

#endif
