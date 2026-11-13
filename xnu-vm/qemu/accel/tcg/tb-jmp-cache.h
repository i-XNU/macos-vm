/*
 * The per-CPU TranslationBlock jump cache.
 *
 *  Copyright (c) 2003 Fabrice Bellard
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef ACCEL_TCG_TB_JMP_CACHE_H
#define ACCEL_TCG_TB_JMP_CACHE_H

#include "qemu/rcu.h"
#include "exec/cpu-common.h"

#define TB_JMP_CACHE_BITS 12
#define TB_JMP_CACHE_SIZE (1 << TB_JMP_CACHE_BITS)

/*
 * Invalidated in parallel; all accesses to 'tb' must be atomic.
 * A valid entry is read/written by a single CPU, therefore there is
 * no need for qatomic_rcu_read() and pc is always consistent with a
 * non-NULL value of 'tb'.  Strictly speaking pc is only needed for
 * CF_PCREL, but it's used always for simplicity.
 */
typedef struct CPUJumpCache {
    struct rcu_head rcu;
    struct {
        TranslationBlock *tb;
        vaddr pc;
    } array[TB_JMP_CACHE_SIZE];
#ifndef CONFIG_USER_ONLY
    /* Private hints into the TB table, used only after translating the PC. */
    TranslationBlock** phys;
    /* Only the owning vCPU tracks publications between cache flushes. */
    unsigned int n_published;
    uint16_t published[TB_JMP_CACHE_SIZE / 8];
#endif
} CPUJumpCache;

#define TB_PHYS_CACHE_BITS 15
#define TB_PHYS_CACHE_SIZE (1u << TB_PHYS_CACHE_BITS)

#endif /* ACCEL_TCG_TB_JMP_CACHE_H */
