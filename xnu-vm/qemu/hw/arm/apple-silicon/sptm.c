/*
 *
 * Constructs the device tree description of the AMCC memory controller
 * registers, including protected memory boundaries, locking, register
 * enabling and write disable controls.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Device tree description of the SPTM memory-controller registers. */

#include "qemu/osdep.h"
#include "sptm.h"

void sptm_amcc_describe(AppleDTNode* amcc) {
    /* A single RAM-backed plane reports an idle cache controller. */
    apple_dt_set_prop_u32(amcc, "aperture-count", 1);
    apple_dt_set_prop_u32(amcc, "aperture-size", SPTM_PAGE_SIZE);
    apple_dt_set_prop_u32(amcc, "plane-count", 1);
    apple_dt_set_prop_u32(amcc, "plane-stride", 0);
    apple_dt_set_prop_u32(amcc, "plane-size", SPTM_PAGE_SIZE);
    apple_dt_set_prop_u32(amcc, "cache-status-reg-offset", 0);
    apple_dt_set_prop_u32(amcc, "cache-status-reg-mask", 0);
    apple_dt_set_prop_u32(amcc, "cache-status-reg-value", 0);
}

void sptm_amcc_describe_bank(AppleDTNode* node,
                             unsigned     bank,
                             unsigned     sptm_version) {
    unsigned off      = bank * SPTM_AMCC_BANK_STRIDE;
    bool     controls = sptm_version >= 18;

    /* SPTM 17 uses zero offsets for the three per-bank controls. */
    apple_dt_set_prop_u32(node, "page-size-shift", 0);
    apple_dt_set_prop_u32(node, "lower-limit-reg-offset",
                          off + SPTM_AMCC_LOWER);
    apple_dt_set_prop_u32(node, "upper-limit-reg-offset",
                          off + SPTM_AMCC_UPPER);
    apple_dt_set_prop_u32(node, "lower-limit-reg-mask", UINT32_MAX);
    apple_dt_set_prop_u32(node, "upper-limit-reg-mask", UINT32_MAX);
    apple_dt_set_prop_u32(node, "lock-reg-offset", controls ? off + 0x30 : 0);
    apple_dt_set_prop_u32(node, "lock-reg-mask", controls);
    apple_dt_set_prop_u32(node, "lock-reg-value", controls);
    apple_dt_set_prop_u32(node, "enable-reg-offset", controls ? off + 0x40 : 0);
    apple_dt_set_prop_u32(node, "enable-reg-mask", 1);
    apple_dt_set_prop_u32(node, "enable-reg-value", 1);
    apple_dt_set_prop_u32(node, "write-disable-reg-offset",
                          controls ? off + 0x50 : 0);
    apple_dt_set_prop_u32(node, "write-disable-reg-mask", 1);
    apple_dt_set_prop_u32(node, "write-disable-reg-value", 1);
}
