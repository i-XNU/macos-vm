/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* Direct boot profiles for the M3 Max notebooks and M3 Ultra Mac Studio. */

#include "qemu/osdep.h"
#include "mac-machine.h"

const MacBoard mac_t6031_board = {
    .description                 = "Experimental M3 Max MacBook Pro T6031",
    .platform                    = "t6031",
    .io_compatible               = "arm-io,t6031",
    .firmware_version            = "QEMU T6031",
    .sep_reg_property            = "reg-block",
    .chip_id                     = 0x6031,
    .efficiency_part             = 0x48,
    .performance_part            = 0x49,
    .dram_base                   = 0x10000000000ULL,
    .aic_version                 = MAC_AIC_V3_T6031,
    .aic_dies                    = 1,
    .cpu_profile                 = MAC_CPU_M3,
    .banked_nvram                = true,
    .ap_watchdog                 = true,
    .boot_nonce_hash             = true,
    .ioa_lock_regs               = true,
    .omit_pmgr_interrupt_clients = true,
    .has_aes                     = true,
};

/*
 * J575d uses the T6031 AIC layout on two dies, with physical I/O lock bounds
 * and the timer aliases needed by its Sequoia kernel.
 */
const MacBoard mac_t6032_board = {
    .description                 = "Experimental M3 Ultra Mac Studio T6032",
    .platform                    = "t6032",
    .io_compatible               = "arm-io,t6031",
    .firmware_version            = "QEMU T6032",
    .sep_reg_property            = "reg-block",
    .chip_id                     = 0x6032,
    .efficiency_part             = 0x48,
    .performance_part            = 0x49,
    .dram_base                   = 0x10000000000ULL,
    .aic_version                 = MAC_AIC_V3_T6031,
    .aic_dies                    = 2,
    .cpu_profile                 = MAC_CPU_T6032,
    .banked_nvram                = true,
    .ap_watchdog                 = true,
    .boot_nonce_hash             = true,
    .ioa_lock_regs               = true,
    .ioa_physical_bounds         = true,
    .omit_pmgr_interrupt_clients = true,
    .has_aes                     = true,
};

const MacBoard mac_t6034_board = {
    .description                 = "Experimental M3 Max MacBook Pro T6034",
    .platform                    = "t6034",
    .io_compatible               = "arm-io,t6031",
    .firmware_version            = "QEMU T6034",
    .sep_reg_property            = "reg-block",
    .chip_id                     = 0x6034,
    .efficiency_part             = 0x48,
    .performance_part            = 0x49,
    .dram_base                   = 0x10000000000ULL,
    .aic_version                 = MAC_AIC_V3_T6031,
    .aic_dies                    = 1,
    .cpu_profile                 = MAC_CPU_M3,
    .banked_nvram                = true,
    .ap_watchdog                 = true,
    .boot_nonce_hash             = true,
    .ioa_lock_regs               = true,
    .omit_pmgr_interrupt_clients = true,
    .has_aes                     = true,
};
