/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* M4 Max MacBook Pro and Mac Studio profile for the SPTM handoff. */

#include "qemu/osdep.h"
#include "mac-machine.h"

const MacBoard mac_t6041_board = {
    .description                 = "Experimental M4 Max MacBook Pro and Mac Studio T6041",
    .platform                    = "t6041",
    .io_compatible               = "arm-io,t6041",
    .firmware_version            = "QEMU T6041",
    .sep_reg_property            = "reg-block",
    .chip_id                     = 0x6041,
    .efficiency_part             = 0x52,
    .dram_base                   = 0x10000000000ULL,
    .aic_version                 = MAC_AIC_V3_T604X,
    .aic_dies                    = 1,
    .banked_nvram                = true,
    .ap_watchdog                 = true,
    .has_aes                     = true,
    .boot_nonce_hash             = true,
    .omit_pmgr_interrupt_clients = true,
    .sptm_version                = 18,
};
