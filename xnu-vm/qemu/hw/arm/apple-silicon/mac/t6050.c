/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* M5 Pro, Max, and Ultra share the T6050 chip ID and SPTM handoff. */

#include "qemu/osdep.h"
#include "mac-machine.h"

/* The Pro uses a different boot core. Only the Ultra has two
 * interrupt banks.
 */
static MacBoardHardware t6050_hardware_for_chip(const char* chip) {
    bool ultra = g_str_equal(chip, "m5ultra");

    return (MacBoardHardware) {
        .aic_version   = ultra ? MAC_AIC_V3_T6050_ULTRA    : MAC_AIC_V3_T6050,
        .aic_dies      = ultra ? 2                         : 1,
        .sptm_cpu_part = g_str_equal(chip, "m5pro") ? 0x64 : 0x68,
    };
}

const MacBoard mac_t6050_board = {
    .description                 = "Experimental M5 Pro, M5 Max, and M5 Ultra Macs T6050",
    .platform                    = "t6050",
    .io_compatible               = "arm-io,t6050",
    .firmware_version            = "QEMU T6050",
    .sep_reg_property            = "reg-block",
    .chip_id                     = 0x6050,
    .dram_base                   = 0x10000000000ULL,
    .banked_nvram                = true,
    .ap_watchdog                 = true,
    .has_aes                     = true,
    .boot_nonce_hash             = true,
    .omit_pmgr_interrupt_clients = true,
    .sptm_version                = 26,
    .hardware_for_chip           = t6050_hardware_for_chip,
};
