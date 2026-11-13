/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* Base M3 profile shared by the J504, J613, and J615 Mac notebooks. */

#include "qemu/osdep.h"
#include "mac-machine.h"

const MacBoard mac_t8122_board = {
    .description      = "Experimental M3 MacBook Pro and MacBook Air T8122",
    .platform         = "t8122",
    .io_compatible    = "arm-io,t8122",
    .firmware_version = "QEMU T8122",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x8122,
    .efficiency_part  = 0x42,
    .performance_part = 0x43,
    .dram_base        = 0x10000000000ULL,
    .aic_version      = MAC_AIC_V3,
    .aic_dies         = 1,
    .cpu_profile      = MAC_CPU_M3,
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .boot_nonce_hash  = true,
    .ioa_lock_regs    = true,
    .has_aes          = true,
};
