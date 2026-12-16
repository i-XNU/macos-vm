/*
 * Defines the shared Mac board configurations, hardware capabilities and
 * machine initialization interfaces, including helper functions for memory
 * management, device tree manipulation and RAM disk loading.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#ifndef HW_ARM_APPLE_SILICON_MAC_MACHINE_H
#define HW_ARM_APPLE_SILICON_MAC_MACHINE_H

#include "mac-aic.h"
#include "mac-cpu.h"

#define TYPE_MAC_MACHINE MACHINE_TYPE_NAME("mac")

/* Fields that can vary by board ID within a single QEMU machine type. */
typedef struct MacBoardHardware {
    MacAICVersion aic_version;
    unsigned      aic_dies;
    uint16_t      sptm_cpu_part;
} MacBoardHardware;

/* Firmware identity and the boot time hardware contract for a Mac profile. */
typedef struct MacBoard {
    const char*      description;
    const char*      platform;
    /* Several distinct chips can use the same `arm-io` layout. */
    const char*      io_compatible;
    const char*      firmware_version;
    const char*      sep_reg_property;
    uint32_t         chip_id;
    uint16_t         efficiency_part;
    uint16_t         performance_part;
    hwaddr           dram_base;
    MacAICVersion    aic_version;
    unsigned         aic_dies;
    MacCPUProfile    cpu_profile;
    /* Bootloader formats and lock register conventions expected by the guest. */
    bool             banked_nvram;
    bool             ap_watchdog;
    bool             boot_nonce_hash;
    bool             ioa_lock_regs;
    bool             ioa_physical_bounds;
    bool             omit_pmgr_interrupt_clients;
    bool             has_aes;
    /* Support internal-drive on this board when a backend is supplied. */
    bool             has_internal_ans;
    /* A non-zero version selects the SPTM handoff ABI. */
    unsigned         sptm_version;
    /* A non-zero ID can enable AES on one board in this profile. */
    uint32_t         aes_board_id;
    /* T6050 has different CPU and interrupt layouts across chip variants. */
    MacBoardHardware (*hardware_for_chip)(const char* chip);
} MacBoard;

extern const MacBoard mac_t6000_board;
extern const MacBoard mac_t6001_board;
extern const MacBoard mac_t6002_board;
extern const MacBoard mac_t6020_board;
extern const MacBoard mac_t6021_board;
extern const MacBoard mac_t6022_board;
extern const MacBoard mac_t6030_board;
extern const MacBoard mac_t6031_board;
extern const MacBoard mac_t6032_board;
extern const MacBoard mac_t6034_board;
extern const MacBoard mac_t6040_board;
extern const MacBoard mac_t6041_board;
extern const MacBoard mac_t6050_board;
extern const MacBoard mac_t8103_board;
extern const MacBoard mac_t8112_board;
extern const MacBoard mac_t8122_board;
extern const MacBoard mac_t8132_board;
extern const MacBoard mac_t8142_board;

void mac_machine_init(MachineState* machine, const MacBoard* board);

/* Translate an `arm-io` register range, rejecting empty or wrapping windows. */
hwaddr mac_mmio_address(const char* device,
                        hwaddr      io_base,
                        hwaddr      offset,
                        hwaddr      size);

/* Call with CPUs stopped. A short read can write a prefix before
 * returning false.
 */
bool mac_read_ram(FILE* stream, hwaddr pa, size_t size);

/* Fit the disk rounded up to 16 KiB in [pa, end). Return its unpadded size. */
hwaddr mac_load_ramdisk(const char* filename, hwaddr pa, hwaddr end);

/* Abort machine setup when a required ADT item is missing or undersized. */
AppleDTNode* mac_dt_node(AppleDTNode* tree, const char* path);
AppleDTProp* mac_dt_property(AppleDTNode* node,
                             const char*  name,
                             size_t       minimum_size);

/* An Apple memory map record is a pair of little-endian 64-bit cells. */
void mac_dt_set_range(AppleDTNode* node,
                      const char*  name,
                      uint64_t     address,
                      uint64_t     size);

/* Seal the tree and check its size before reserving whole pages for it. */
uint32_t mac_dt_finalise(AppleDTNode* tree);

#endif
