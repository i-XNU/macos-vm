/*
 *
 * Defines the shared machine state, chip profiles, memory addresses,
 * CPU configuration and interfaces used by the direct boot implementation.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Internal state shared by the A11 through A16 iPhone machines. */

#ifndef HW_ARM_APPLE_SILICON_IPHONE_MACHINE_H
#define HW_ARM_APPLE_SILICON_IPHONE_MACHINE_H

#include "hw/arm/apple-silicon/a13.h"
#include "hw/arm/apple-silicon/boot.h"
#include "hw/core/boards.h"
#include "hw/core/sysbus.h"
#include "qemu/notify.h"
#include "../aic2.h"

/* Keep the original QOM parent and its public -M t8020 selector. */
#define TYPE_IPHONE_MACHINE MACHINE_TYPE_NAME("t8020")
OBJECT_DECLARE_SIMPLE_TYPE(IPhoneMachineState, IPHONE_MACHINE)

/* Both the memory map and the boot handoff use these physical addresses. */
#define IPHONE_DRAM_BASE 0x800000000ULL
#define IPHONE_AMCC_BASE 0x200000000ULL

#define T8015_TUNING_COUNT 6
#define T8101_TUNING_COUNT 6
#define T8110_TUNING_COUNT 15
#define T8120_TUNING_COUNT 4

/* A15 uses two boot ABIs, so ios_major is separate from the generation. */
typedef enum IPhoneGeneration {
    IPHONE_A11 = 11,
    IPHONE_A12 = 12,
    IPHONE_A13,
    IPHONE_A14,
    IPHONE_A15,
    IPHONE_A16,
} IPhoneGeneration;

typedef struct IPhoneSoC {
    IPhoneGeneration generation;
    const char*      family;        /* Public -M selector. */
    /* SoC in the arm-io compatibility string. */
    const char*      platform;
    const char*      machine_alias; /* Override for the explicit SoC name. */
    const char*      firmware_version;
    const char*      display_name;
    uint32_t         chip_id;
    /* Boot ABI, independent of SoC generation. */
    uint32_t         ios_major;
    /* MIDR part numbers for each cluster type. */
    uint16_t         efficiency_part;
    uint16_t         performance_part;
} IPhoneSoC;

/* Explicit SoC selectors and the board table share these immutable profiles. */
extern const IPhoneSoC iphone_t8015_soc;
extern const IPhoneSoC iphone_t8020_soc;
extern const IPhoneSoC iphone_t8030_soc;
extern const IPhoneSoC iphone_t8101_soc;
extern const IPhoneSoC iphone_t8110_soc;
extern const IPhoneSoC iphone_t8110_ios16_soc;
extern const IPhoneSoC iphone_t8120_soc;

/* Register callbacks retain pointers to the per-CPU tuning words. */
struct IPhoneMachineState {
    MachineState     parent;
    AppleA13Cluster  clusters[A13_MAX_CLUSTER];
    AppleA13State*   cpus[A13_MAX_CPU];
    SysBusDevice*    aic; /* A11 through A14 */
    AppleDTNode*     tree;
    MachoHeader64*   kernel;
    char*            trustcache_filename;
    bool             development_ramdisk;
    const IPhoneSoC* soc; /* NULL until board selection for family names. */
    uint64_t         a11_tuning[A13_MAX_CPU][T8015_TUNING_COUNT];
    uint64_t         a16_tuning[A13_MAX_CPU][T8120_TUNING_COUNT];
    uint32_t         board_id; /* Zero requests the board ID from the model. */
    uint64_t         a14_tuning[A13_MAX_CPU][T8101_TUNING_COUNT];
    uint64_t         a15_tuning[A13_MAX_CPU][T8110_TUNING_COUNT];
    AppleAIC2        aic2; /* A15 and A16 */
    AppleBootInfo    boot;
    Notifier         init_done;
};

AppleDTNode* iphone_dt_node(AppleDTNode* tree,
                            const char*  path);

AppleDTProp* iphone_dt_property(AppleDTNode* node,
                                const char*  name,
                                size_t       minimum_size);

void iphone_select_board(IPhoneMachineState* s);

void iphone_init_cpus(IPhoneMachineState* s,
                      MachineState*       machine);

void iphone_init_devices(IPhoneMachineState* s,
                         MachineState*       machine);

void iphone_init_done(Notifier* notifier,
                      void*     data);

#endif
