/*
 * Declares the interfaces used to initialize the SEP, watchdogs and AES
 * hardware and connects them to the Mac machine.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef HW_ARM_APPLE_SILICON_MAC_DEVICES_H
#define HW_ARM_APPLE_SILICON_MAC_DEVICES_H

#include "hw/core/sysbus.h"
#include "mac-aic.h"

/* Map boot peripherals from `arm-io` and update the guests ADT to match. */
void mac_init_sep(MachineState* machine,
                  AppleDTNode*  soc,
                  MacAICState*  aic,
                  const char*   reg_property);
void mac_init_watchdog(MachineState* machine,
                       AppleDTNode*  soc,
                       MacAICState*  aic,
                       hwaddr        io_base,
                       bool          has_ap);
/* Use the mapper-aes stream on M1 boards booting from internal storage. */
void mac_init_legacy_aes(MachineState* machine,
                         AppleDTNode*  soc,
                         MacAICState*  aic,
                         hwaddr        io_base,
                         uint32_t      board_id);
void mac_init_aes(MachineState* machine,
                  AppleDTNode*  soc,
                  MacAICState*  aic,
                  hwaddr        io_base,
                  hwaddr        dram,
                  uint32_t      board_id);

/*
 * Attach the backend before realizing ANS. Return the controller so the
 * machine can start its I/O processor after device reset.
 */
SysBusDevice* mac_init_internal_ans(MachineState* machine,
                                    AppleDTNode*  soc,
                                    MacAICState*  aic,
                                    hwaddr        io_base,
                                    hwaddr        dram,
                                    BlockBackend* drive);

/* Map the AP watchdog words at the addresses supplied by the board. */
void mac_ap_watchdog_create(MachineState* machine,
                            hwaddr        deadline,
                            hwaddr        config,
                            hwaddr        panic_scratch);

#endif
