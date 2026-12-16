/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* Direct boot profiles for the M1 and M2 Pro, Max, and Ultra Macs. */

#include "qemu/osdep.h"
#include "mac-machine.h"

/* These M1 profiles share the CPU and lock register layout. */
const MacBoard mac_t6000_board = {
    .description      = "Experimental M1 Pro MacBook Pro T6000",
    .platform         = "t6000",
    .io_compatible    = "arm-io,t6000",
    .firmware_version = "QEMU T6000",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x6000,
    .efficiency_part  = 0x24,
    .performance_part = 0x25,
    .dram_base        = 0x10000000000ULL,
    .aic_version      = MAC_AIC_V2,
    .aic_dies         = 1,
    .cpu_profile      = MAC_CPU_T600X,
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .ioa_lock_regs    = true,
    .has_internal_ans = true,
};

const MacBoard mac_t6001_board = {
    .description      = "Experimental M1 Max MacBook Pro and Mac Studio T6001",
    .platform         = "t6001",
    .io_compatible    = "arm-io,t6000",
    .firmware_version = "QEMU T6001",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x6001,
    .efficiency_part  = 0x24,
    .performance_part = 0x25,
    .dram_base        = 0x10000000000ULL,
    .aic_version      = MAC_AIC_V2,
    .aic_dies         = 1,
    .cpu_profile      = MAC_CPU_T600X,
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .ioa_lock_regs    = true,
    .has_internal_ans = true,
};

const MacBoard mac_t6002_board = {
    .description      = "Experimental M1 Ultra Mac Studio T6002",
    .platform         = "t6002",
    .io_compatible    = "arm-io,t6000",
    .firmware_version = "QEMU T6002",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x6002,
    .efficiency_part  = 0x24,
    .performance_part = 0x25,
    .dram_base        = 0x10000000000ULL,
    .aic_version      = MAC_AIC_V2,
    /* A separate interrupt bank serves the second die. */
    .aic_dies         = 2,
    .cpu_profile      = MAC_CPU_T600X,
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .ioa_lock_regs    = true,
    .has_internal_ans = true,
};

/* These M2 profiles also publish a boot nonce hash and expose SIO AES. */
const MacBoard mac_t6020_board = {
    .description      = "Experimental M2 Pro MacBook Pro and Mac mini T6020",
    .platform         = "t6020",
    .io_compatible    = "arm-io,t6020",
    .firmware_version = "QEMU T6020",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x6020,
    .efficiency_part  = 0x34,
    .performance_part = 0x35,
    .dram_base        = 0x10000000000ULL,
    /* The T6020 profile includes the ANS completion interrupt at 1832. */
    .aic_version      = MAC_AIC_V2_T6020,
    .aic_dies         = 1,
    .cpu_profile      = MAC_CPU_M2,
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .boot_nonce_hash  = true,
    .ioa_lock_regs    = true,
    .has_aes          = true,
    .has_internal_ans = true,
};

const MacBoard mac_t6021_board = {
    .description      = "Experimental M2 Max MacBook Pro and Mac Studio T6021",
    .platform         = "t6021",
    .io_compatible    = "arm-io,t6020",
    .firmware_version = "QEMU T6021",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x6021,
    .efficiency_part  = 0x38,
    .performance_part = 0x39,
    .dram_base        = 0x10000000000ULL,
    .aic_version      = MAC_AIC_V2,
    .aic_dies         = 1,
    .cpu_profile      = MAC_CPU_T6021,
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .boot_nonce_hash  = true,
    .ioa_lock_regs    = true,
    .has_aes          = true,
};

const MacBoard mac_t6022_board = {
    .description      = "Experimental M2 Ultra Mac Studio T6022",
    .platform         = "t6022",
    .io_compatible    = "arm-io,t6020",
    .firmware_version = "QEMU T6022",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x6022,
    .efficiency_part  = 0x38,
    .performance_part = 0x39,
    .dram_base        = 0x10000000000ULL,
    .aic_version      = MAC_AIC_V2,
    .aic_dies         = 2,
    .cpu_profile      = MAC_CPU_T6021, /* M2 Max cores on each die. */
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .boot_nonce_hash  = true,
    .ioa_lock_regs    = true,
    .has_aes          = true,
};
