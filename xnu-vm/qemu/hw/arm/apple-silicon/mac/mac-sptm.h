/*
 * Defines the shared SPTM machine state, monitor image paths, CPU register
 * storage, memory tagging regions and interfaces for device preparation,
 * CPU creation and monitor boot.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef HW_ARM_APPLE_SILICON_MAC_SPTM_H
#define HW_ARM_APPLE_SILICON_MAC_SPTM_H

#include "hw/arm/apple-silicon/dt.h"
#include "hw/core/boards.h"
#include "qemu/error-report.h"
#include "target/arm/cpu.h"

static inline void mac_sptm_require(bool condition, const char* reason) {
    if (!condition) {
        error_report("Mac SPTM boot: %s", reason);
        exit(1);
    }
}

/* Machine owned state for the monitor handoff and its CPU visible registers. */
typedef struct MacSPTM {
    char*           sptm;
    char*           txm;
    struct SptmCpu* registers;
    uint64_t        agtcnthctl;
    MemoryRegion    tag_memory;
    MemoryRegion    tag_ram;
    unsigned        version;
} MacSPTM;

/* Map the storage, page state and GPU windows used during monitor startup. */
void mac_sptm_prepare_devices(MachineState* machine, AppleDTNode* tree);

ARMCPU* mac_sptm_create_cpu(MachineState* machine,
                            MacSPTM*      sptm,
                            AppleDTNode*  cpu_node,
                            unsigned      part,
                            hwaddr        dram);

/* Lay out decoded images in guest RAM and seed the CPU for monitor entry. */
void mac_sptm_boot(MachineState* machine,
                   MacSPTM*      sptm,
                   ARMCPU*       cpu,
                   AppleDTNode*  tree,
                   hwaddr        dram,
                   const char*   trustcache);

#endif
