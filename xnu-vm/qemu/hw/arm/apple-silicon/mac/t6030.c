/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* M3 Pro direct boot profile for the two MacBook Pro board sizes. */

#include "qemu/osdep.h"
#include "mac-machine.h"

const MacBoard mac_t6030_board = {
    .description      = "Experimental M3 Pro MacBook Pro T6030",
    .platform         = "t6030",
    .io_compatible    = "arm-io,t6030",
    .firmware_version = "QEMU T6030",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x6030,
    .efficiency_part  = 0x44,
    .performance_part = 0x45,
    .dram_base        = 0x10000000000ULL,
    /* The interrupt layout covers the higher input IDs used by both boards. */
    .aic_version      = MAC_AIC_V3_T6030,
    .aic_dies         = 1,
    .cpu_profile      = MAC_CPU_M3,
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .boot_nonce_hash  = true,
    .ioa_lock_regs    = true,
    .has_aes          = true,
};
