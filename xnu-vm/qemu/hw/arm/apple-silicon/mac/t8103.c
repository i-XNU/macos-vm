/* SPDX-License-Identifier: AGPL-3.0-or-later */

/* J274 Mac mini profile for the M1 direct boot firmware layout. */

#include "qemu/osdep.h"
#include "mac-machine.h"

const MacBoard mac_t8103_board = {
    .description      = "Experimental M1 Mac mini T8103",
    .platform         = "t8103",
    .io_compatible    = "arm-io,t8103",
    .firmware_version = "QEMU T8103",
    /* J274 supplies the SEP bootstrap mailbox range in ascwrap-reg. */
    .sep_reg_property = "ascwrap-reg",
    .chip_id          = 0x8103,
    .efficiency_part  = 0x20,
    .performance_part = 0x21,
    .dram_base        = 0x800000000ULL,
    .aic_version      = MAC_AIC_V1,
    .aic_dies         = 1,
};
