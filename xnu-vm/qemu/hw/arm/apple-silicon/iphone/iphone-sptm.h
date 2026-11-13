/*
 * Defines the private SPTM machine state, firmware paths, CPU register state,
 * memory regions, boot addresses and interfaces shared between machine
 * initialization and the boot loader.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later */

#ifndef HW_ARM_APPLE_SILICON_IPHONE_SPTM_H
#define HW_ARM_APPLE_SILICON_IPHONE_SPTM_H

#include "hw/arm/apple-silicon/dt.h"
#include "hw/core/boards.h"
#include "qemu/error-report.h"
#include "qemu/notify.h"
#include "../aic2.h"
#include "../sptm.h"
#include "../sptm-cpu.h"

#define TYPE_IPHONE_SPTM_MACHINE MACHINE_TYPE_NAME("iphone15")
OBJECT_DECLARE_SIMPLE_TYPE(IPhoneSptmMachine, IPHONE_SPTM_MACHINE)

#define SPTM_DRAM_BASE 0x10000000000ULL

typedef struct IPhoneSptmRegion {
    const char* name;
    uint64_t    address, size;
} IPhoneSptmRegion;

struct IPhoneSptmMachine {
    MachineState     parent;
    ARMCPU*          cpu;
    SptmCpu*         registers;
    AppleAIC2        aic;
    AppleDTNode*     tree;
    /* Tag storage has its own address space. */
    MemoryRegion     tag_memory;
    MemoryRegion     tag_ram;
    char*            sptm_filename;
    char*            txm_filename;
    char*            trustcache_filename;
    char*            dtb_out_filename;
    /* Physical ranges recorded for the current boot. */
    IPhoneSptmRegion regions[40];
    unsigned         region_count;
    unsigned         ios_major;
    uint64_t         entry, args;
    Notifier         ready;
};

static inline void iphone_sptm_require(bool        condition,
                                       const char* description) {
    if (!condition) {
        error_report("Inferno SPTM boot: %s", description);
        exit(1);
    }
}

static inline AppleDTNode* iphone_sptm_node(AppleDTNode* tree,
                                            const char*  path) {
    AppleDTNode* node = apple_dt_get_node(tree, path);

    iphone_sptm_require(node != NULL, path);
    return node;
}

/* Called once the CPU, RAM and device mappings are ready. */
void iphone_sptm_boot(IPhoneSptmMachine* s);

#endif
