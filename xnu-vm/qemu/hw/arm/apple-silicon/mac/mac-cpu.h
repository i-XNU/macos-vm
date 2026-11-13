/*
 * Defines the supported direct boot CPU profiles, register storage structures
 * and interfaces for creating and initializing Mac CPUs.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef HW_ARM_APPLE_SILICON_MAC_CPU_H
#define HW_ARM_APPLE_SILICON_MAC_CPU_H

#include "hw/arm/apple-silicon/a13.h"
#include "target/arm/cpu.h"

/* Ordered by the additions to the direct boot CPU register interface. */
typedef enum MacCPUProfile {
    MAC_CPU_M1,
    MAC_CPU_T600X,
    MAC_CPU_M2,
    MAC_CPU_T6021,
    MAC_CPU_M3,
    MAC_CPU_T6032,
} MacCPUProfile;

/* Storage for implementation registers that retain guest writes for
 * readback.
 */
typedef struct MacCPURegisters {
    uint64_t tuning[6];
    uint64_t predictor[5];
    uint64_t m2[11];
    uint64_t m3[5];
    uint64_t agtcnthctl;
} MacCPURegisters;

AppleA13State* mac_cpu_from_node(AppleDTNode* node, MacCPUProfile profile);

void mac_cpu_registers_init(ARMCPU*          cpu,
                            MacCPURegisters* state,
                            MacCPUProfile    profile);

#endif
