/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* Shared direct boot profile for the M2 Mac mini and notebooks. */

#include "qemu/osdep.h"
#include "mac-machine.h"

#define J473_BOARD_ID 0x24

const MacBoard mac_t8112_board = {
    .description      = "Experimental M2 Mac mini, MacBook Air and "
                        "MacBook Pro T8112",
    .platform         = "t8112",
    .io_compatible    = "arm-io,t8110",
    .firmware_version = "QEMU T8112",
    .sep_reg_property = "reg-block",
    .chip_id          = 0x8112,
    .efficiency_part  = 0x32,
    .performance_part = 0x33,
    .dram_base        = 0x800000000ULL,
    /* T8112 uses a compact AIC aperture and an absolute timebase address. */
    .aic_version      = MAC_AIC_V2_T8112,
    .aic_dies         = 1,
    .cpu_profile      = MAC_CPU_M2,
    .banked_nvram     = true,
    .ap_watchdog      = true,
    .boot_nonce_hash  = true,
    /* Ventura on J473 uses the SIO AES engine during early userspace. */
    .aes_board_id     = J473_BOARD_ID,
    .has_internal_ans = true,
};
