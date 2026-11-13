/*
 *
 * Exposes the interfaces for installing SPTM CPU registers, initializing
 * DRAM metadata and configuring protected memory boundaries. Keeps the
 * internal register implementation private.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef HW_ARM_APPLE_SILICON_SPTM_CPU_H
#define HW_ARM_APPLE_SILICON_SPTM_CPU_H

#include "target/arm/cpu.h"

/* Register callbacks retain this state for the lifetime of the machine. */
typedef struct SptmCpu SptmCpu;

/*
 * Install the monitor register views on an existing CPU. Mac boards select
 * the monitor interface version independently of the macOS version.
 */
SptmCpu* sptm_cpu_init(ARMCPU* cpu, unsigned sptm_version);

/* Seed the DRAM metadata register after reset by using guest physical bytes. */
void sptm_cpu_dram(SptmCpu* state, uint64_t base, uint64_t size);

/*
 * Set one of four protected ranges. The upper bound is the last 4 KiB
 * block base or the last byte address, depending on the bank.
 */
void sptm_cpu_bounds(SptmCpu* state,
                     unsigned bank,
                     uint64_t lower,
                     uint64_t upper);

#endif
