/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* M5 notebooks share the T8142 boot core and version-26 SPTM handoff. */

#include "qemu/osdep.h"
#include "mac-machine.h"

const MacBoard mac_t8142_board = {
    .description                 = "Experimental M5 MacBook Pro and MacBook Air T8142",
    .platform                    = "t8142",
    .io_compatible               = "arm-io,t8142",
    .firmware_version            = "QEMU T8142",
    .sep_reg_property            = "reg-block",
    .chip_id                     = 0x8142,
    .efficiency_part             = 0x62,
    .dram_base                   = 0x10000000000ULL,
    .aic_version                 = MAC_AIC_V3_T8142,
    .aic_dies                    = 1,
    .banked_nvram                = true,
    .ap_watchdog                 = true,
    .has_aes                     = true,
    .boot_nonce_hash             = true,
    .omit_pmgr_interrupt_clients = true,
    .sptm_version                = 26,
};
