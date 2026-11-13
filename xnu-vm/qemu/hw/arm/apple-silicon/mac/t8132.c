/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* The M4 Mac mini and notebooks share the version 18 SPTM handoff. */

#include "qemu/osdep.h"
#include "mac-machine.h"

const MacBoard mac_t8132_board = {
    .description                 = "Experimental M4 Mac mini, MacBook Pro and "
                                   "MacBook Air T8132",
    .platform                    = "t8132",
    .io_compatible               = "arm-io,t8132",
    .firmware_version            = "QEMU T8132",
    .sep_reg_property            = "reg-block",
    .chip_id                     = 0x8132,
    .efficiency_part             = 0x52,
    .dram_base                   = 0x10000000000ULL,
    .aic_version                 = MAC_AIC_V3_T8132,
    .aic_dies                    = 1,
    .banked_nvram                = true,
    .ap_watchdog                 = true,
    .has_aes                     = true,
    .boot_nonce_hash             = true,
    .omit_pmgr_interrupt_clients = true,
    .sptm_version                = 18,
};
