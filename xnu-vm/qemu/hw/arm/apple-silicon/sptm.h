/*
 *
 * Defines the 16 KiB monitor page size, AMCC base address, register offsets,
 * bank spacing and memory controller configuration interfaces.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef HW_ARM_APPLE_SILICON_SPTM_H
#define HW_ARM_APPLE_SILICON_SPTM_H

#include "hw/arm/apple-silicon/dt.h"

/* Layout shared by the iPhone and Mac monitor handoffs. */
#define SPTM_PAGE_SIZE        0x4000ULL
#define SPTM_AMCC_BASE        0x220000000ULL
#define SPTM_AMCC_BANK_STRIDE 0x100
#define SPTM_AMCC_LOWER       0x10
#define SPTM_AMCC_UPPER       0x20

void sptm_amcc_describe(AppleDTNode* amcc);

void sptm_amcc_describe_bank(AppleDTNode* node,
                             unsigned     bank,
                             unsigned     sptm_version);

#endif
