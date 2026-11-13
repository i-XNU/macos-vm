/*
*
* Defines the supported SoCs and maps the 20 supported device identifiers to
* their corresponding chip and board IDs. Validates the supplied device tree
* against the selected machine.
*
* SPDX-License-Identifier: AGPL-3.0-or-later
*/

/* Direct boot iPhone SoC profiles and device tree validation. */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "iphone-machine.h"

/* Monsoon/Mistral MIDR parts match XNU osfmk/arm/cpuid.h. */
const IPhoneSoC iphone_t8015_soc = {
    .generation       = IPHONE_A11,
    .family           = "iphonex",
    .platform         = "t8015",
    .firmware_version = "QEMU T8015",
    .display_name     = "T8015",
    .chip_id          = 0x8015,
    .ios_major        = 11,
    .efficiency_part  = 0x9,
    .performance_part = 0x8,
};

const IPhoneSoC iphone_t8020_soc = {
    .generation       = IPHONE_A12,
    .family           = "iphonexs",
    .platform         = "t8020",
    .firmware_version = "QEMU T8020",
    .display_name     = "T8020",
    .chip_id          = 0x8020,
    .ios_major        = 12,
    .efficiency_part  = 0x23,
    .performance_part = 0x22,
};

const IPhoneSoC iphone_t8030_soc = {
    .generation       = IPHONE_A13,
    .family           = "iphone11",
    .platform         = "t8030",
    .firmware_version = "QEMU T8030",
    .display_name     = "T8030",
    .chip_id          = 0x8030,
    .ios_major        = 13,
    .efficiency_part  = 0x13,
    .performance_part = 0x12,
};

const IPhoneSoC iphone_t8101_soc = {
    .generation       = IPHONE_A14,
    .family           = "iphone12",
    .platform         = "t8101",
    .firmware_version = "QEMU T8101",
    .display_name     = "T8101",
    .chip_id          = 0x8101,
    .ios_major        = 14,
    .efficiency_part  = 0x20,
    .performance_part = 0x21,
};

const IPhoneSoC iphone_t8110_soc = {
    .generation       = IPHONE_A15,
    .family           = "iphone13",
    .platform         = "t8110",
    .firmware_version = "QEMU T8110",
    .display_name     = "T8110",
    .chip_id          = 0x8110,
    .ios_major        = 15,
    .efficiency_part  = 0x30,
    .performance_part = 0x31,
};

/* The iPhone 14 and 14 Plus reuse the A15 with iOS 16 boot metadata. */
const IPhoneSoC iphone_t8110_ios16_soc = {
    .generation       = IPHONE_A15,
    .family           = "iphone14",
    .machine_alias    = "t8110-ios16",
    .platform         = "t8110",
    .firmware_version = "QEMU T8110",
    .display_name     = "T8110",
    .chip_id          = 0x8110,
    .ios_major        = 16,
    .efficiency_part  = 0x30,
    .performance_part = 0x31,
};

const IPhoneSoC iphone_t8120_soc = {
    .generation       = IPHONE_A16,
    .family           = "iphone14",
    .platform         = "t8120",
    .firmware_version = "QEMU T8120",
    .display_name     = "T8120",
    .chip_id          = 0x8120,
    .ios_major        = 16,
    .efficiency_part  = 0x36,
    .performance_part = 0x37,
};

/*
 * Resolve a required node from the matching firmware tree. A missing node is
 * a profile/input error. Guessing a replacement could wire devices to
 * invalid addresses.
 */
AppleDTNode* iphone_dt_node(AppleDTNode* tree,
                            const char*  path) {
    AppleDTNode* node = apple_dt_get_node(tree, path);

    if (!node) {
        error_report("iPhone machine requires device-tree node '%s'", path);
        exit(1);
    }

    return node;
}

/*
 * Check a required properties' byte length before callers decode
 * address/interrupt cells from its data pointer.
 */
AppleDTProp* iphone_dt_property(AppleDTNode* node,
                                const char*  name,
                                size_t       minimum_size) {
    AppleDTProp* property = apple_dt_get_prop(node, name);

    if (!property || property->len < minimum_size) {
        error_report("Missing or truncated device-tree property '%s'", name);
        exit(1);
    }

    return property;
}

/* Stock trees identify the product in /model and may leave board-id zero. */
typedef struct IPhoneBoard {
    const char*      model;
    const IPhoneSoC* soc;
    uint32_t         board_id;
} IPhoneBoard;

static const IPhoneBoard* iphone_find_board(const char* model) {
    static const IPhoneBoard boards[] = {
        { "iPhone10,3", &iphone_t8015_soc,        6 },
        { "iPhone10,6", &iphone_t8015_soc,       14 },
        { "iPhone11,2", &iphone_t8020_soc,       14 },
        { "iPhone11,4", &iphone_t8020_soc,       10 },
        { "iPhone11,6", &iphone_t8020_soc,       26 },
        { "iPhone12,1", &iphone_t8030_soc,        4 },
        { "iPhone12,3", &iphone_t8030_soc,        6 },
        { "iPhone12,5", &iphone_t8030_soc,        2 },
        { "iPhone13,1", &iphone_t8101_soc,       10 },
        { "iPhone13,2", &iphone_t8101_soc,       12 },
        { "iPhone13,3", &iphone_t8101_soc,       14 },
        { "iPhone13,4", &iphone_t8101_soc,        8 },
        { "iPhone14,2", &iphone_t8110_soc,       12 },
        { "iPhone14,3", &iphone_t8110_soc,       14 },
        { "iPhone14,4", &iphone_t8110_soc,        8 },
        { "iPhone14,5", &iphone_t8110_soc,       10 },
        { "iPhone14,7", &iphone_t8110_ios16_soc, 24 },
        { "iPhone14,8", &iphone_t8110_ios16_soc, 26 },
        { "iPhone15,2", &iphone_t8120_soc,       12 },
        { "iPhone15,3", &iphone_t8120_soc,       14 },
    };

    for (size_t i = 0; i < ARRAY_SIZE(boards); ++i)
        if (g_str_equal(model, boards[i].model))
            return &boards[i];

    return NULL;
}

void iphone_select_board(IPhoneMachineState* s) {
    const IPhoneSoC* soc;
    AppleDTNode*     io;
    const char*      compat;

    const char* machine = MACHINE_GET_CLASS(s)->name;
    const char* model   = apple_dt_get_prop_str(s->tree, "model", &error_fatal);

    const IPhoneBoard* board = iphone_find_board(model);

    if (!board) {
        error_report("Unsupported device-tree model '%s' for -M %s",
                     model, machine);
        exit(1);
    }
    soc = board->soc;
    /* Explicit SoC names fix the profile. A family can span multiple SoCs. */
    if (s->soc ? s->soc != soc : !g_str_equal(machine, soc->family)) {
        const char* legacy = soc->machine_alias ? soc->machine_alias
                                                : soc->platform;

        error_report("-M %s does not match device-tree model %s. "
                     "Use -M %s or -M %s,board-id=%u.",
                     machine, model, soc->family, legacy, board->board_id);
        exit(1);
    }
    io     = iphone_dt_node(s->tree, "arm-io");
    compat = apple_dt_get_prop_str(io, "compatible", &error_fatal);
    if (!g_str_has_prefix(compat, "arm-io,") ||
        !g_str_equal(compat + strlen("arm-io,"), soc->platform)) {
        error_report("Device tree for %s requires arm-io,%s, got %s",
                     model, soc->platform, compat);
        exit(1);
    }
    if (s->board_id && s->board_id != board->board_id) {
        error_report("%s requires board-id=%u, got %u",
                     model, board->board_id, s->board_id);
        exit(1);
    }
    /* The iPhone 14 family inherits the A15 limit, but Pro models use A16. */
    if (soc->generation == IPHONE_A16 &&
        MACHINE(s)->smp.max_cpus > A13_MAX_CPU) {
        error_report("%s supports at most %u CPUs", model, A13_MAX_CPU);
        exit(1);
    }
    s->soc      = soc;
    s->board_id = board->board_id;
}
