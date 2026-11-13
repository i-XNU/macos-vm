/*
 *
 * Registers the QEMU machines and their commandline properties. Coordinates
 * memory allocation, board selection, CPU creation, device initialization and
 * boot preparation.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Direct boot iPhone machines for iOS 11 through 16. */

#include "qemu/osdep.h"
#include "hw/arm/apple-silicon/mem.h"
#include "hw/arm/machines-qom.h"
#include "qapi/visitor.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "qemu/units.h"
#include "system/address-spaces.h"
#include "system/system.h"
#include "iphone-machine.h"

/*
 * Construct memory and device wiring first. .init_done loads the prepared
 * kernel only after those destinations are valid.
 */
static void iphone_machine_init(MachineState* machine) {
    IPhoneMachineState* s = IPHONE_MACHINE(machine);

    if (!machine->kernel_filename || !machine->dtb) {
        error_report("%s requires -kernel and -dtb",
                     MACHINE_GET_CLASS(machine)->name);
        exit(1);
    }

    memory_region_add_subregion(get_system_memory(),
                                IPHONE_DRAM_BASE,
                                machine->ram);
    /*
     * iphone_boot() initializes the AMCC readback words in RAM.
     * The board does not simulate cache operations.
     */
    allocate_ram(get_system_memory(),
                 "t8020.amcc-registers",
                 IPHONE_AMCC_BASE,
                 MiB,
                 0);

    /* Validate the model before constructing any tree dependent devices. */
    s->tree = apple_boot_load_dt_file(machine->dtb);
    if (!s->tree) {
        error_report("Cannot read device tree");
        exit(1);
    }
    iphone_select_board(s);
    s->kernel = apple_boot_load_kernel(machine->kernel_filename, NULL);
    if (!s->kernel) {
        error_report("Cannot read kernelcache");
        exit(1);
    }

    iphone_init_cpus(s, machine);
    iphone_init_devices(s, machine);

    s->init_done.notify = iphone_init_done;
    qemu_add_machine_init_done_notifier(&s->init_done);
}

/*
 * The base t8020 machine uses A12. Its SoC subtypes supply their own profile.
 */
static void iphone_soc_init(MachineState* machine) {
    IPhoneMachineState* s = IPHONE_MACHINE(machine);

    if (!s->soc)
        s->soc = &iphone_t8020_soc;
    iphone_machine_init(machine);
}

/*
 * QOM string getters return a newly allocated copy for the caller. Do not
 * expose the machine's owned filename buffer.
 */
static char* iphone_get_trustcache(Object* obj, Error** errp) {
    return g_strdup(IPHONE_MACHINE(obj)->trustcache_filename);
}

/*
 * Replace the owned property value, freeing the previous allocation before
 * keeping a copy of the caller's string.
 */
static void iphone_set_trustcache(Object*     obj,
                                  const char* value,
                                  Error**     errp) {
    g_free(IPHONE_MACHINE(obj)->trustcache_filename);
    IPHONE_MACHINE(obj)->trustcache_filename = g_strdup(value);
}

/* Expose the explicit root policy opt-in as a Boolean machine property. */
static bool iphone_get_development_ramdisk(Object* obj, Error** errp) {
    return IPHONE_MACHINE(obj)->development_ramdisk;
}

/* iphone_boot() checks for an initrd when this option is enabled. */
static void iphone_set_development_ramdisk(Object* obj,
                                           bool    value,
                                           Error** errp) {
    IPHONE_MACHINE(obj)->development_ramdisk = value;
}

/*
 * The QOM visitor supplies typed property serialization. Use a local value so
 * reads cannot mutate the stored board selection.
 */
static void iphone_get_board_id(Object*     obj,
                                Visitor*    visitor,
                                const char* name,
                                void*       opaque,
                                Error**     errp) {
    uint32_t value = IPHONE_MACHINE(obj)->board_id;
    visit_type_uint32(visitor, name, &value, errp);
}

/*
 * Let the visitor validate/convert a uint32 value directly into the machine
 * field and report malformed values through `errp`.
 */
static void iphone_set_board_id(Object*     obj,
                                Visitor*    visitor,
                                const char* name,
                                void*       opaque,
                                Error**     errp) {
    visit_type_uint32(visitor, name, &IPHONE_MACHINE(obj)->board_id, errp);
}

/*
 * Select the A11 identity while inheriting the shared RAM, UART, AIC and
 * Mach-O boot path.
 */
static void t8015_init(MachineState* machine) {
    IPHONE_MACHINE(machine)->soc = &iphone_t8015_soc;
    iphone_soc_init(machine);
}

/*
 * Only the single bootstrap CPU is validated for these headless iPhone X
 * console boots.
 */
static void t8015_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->desc     = "Minimal iPhone X T8015 machine";
    mc->init     = t8015_init;
    mc->max_cpus = 1;
}

static void t8030_iphone_init(MachineState* machine) {
    IPHONE_MACHINE(machine)->soc = &iphone_t8030_soc;
    iphone_soc_init(machine);
}

static void t8030_iphone_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->desc = "Minimal iPhone 11 family T8030 machine";
    mc->init = t8030_iphone_init;
}

static void t8101_init(MachineState* machine) {
    IPHONE_MACHINE(machine)->soc = &iphone_t8101_soc;
    iphone_soc_init(machine);
}

static void t8101_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->desc     = "Minimal iPhone 12 family T8101 machine";
    mc->init     = t8101_init;
    mc->max_cpus = 1;
}

static void t8110_init(MachineState* machine) {
    IPHONE_MACHINE(machine)->soc = &iphone_t8110_soc;
    iphone_soc_init(machine);
}

static void t8110_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->desc     = "Minimal iPhone 13 family T8110 machine";
    mc->init     = t8110_init;
    mc->max_cpus = 1;
}

static void t8110_ios16_init(MachineState* machine) {
    IPHONE_MACHINE(machine)->soc = &iphone_t8110_ios16_soc;
    iphone_soc_init(machine);
}

static void t8110_ios16_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->desc     = "Minimal iPhone 14 / 14 Plus T8110 machine";
    mc->init     = t8110_ios16_init;
    mc->max_cpus = 1;
}

static void t8120_init(MachineState* machine) {
    IPHONE_MACHINE(machine)->soc = &iphone_t8120_soc;
    iphone_soc_init(machine);
}

static void t8120_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->desc     = "Minimal iPhone 14 Pro family T8120 machine";
    mc->init     = t8120_init;
    mc->max_cpus = 1;
}

/*
 * Register common commandline properties and boot defaults. The reusable A13
 * CPU supplies implementation support, while profiles and the matched DT
 * select the guest visible handset identity.
 */
static void iphone_machine_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->desc             = "Experimental iPhone XS T8020";
    mc->init             = iphone_soc_init;
    mc->max_cpus         = A13_MAX_CPU;
    mc->default_cpu_type = TYPE_APPLE_A13;
    /*
     * Default RAM matches the established direct boot configuration. The
     * serialized DT/boot arguments use the actual configured machine size.
     */
    mc->default_ram_size = 4 * GiB;
    mc->default_ram_id   = "t8020.ram";
    /*
     * Internal TCG pages are 4 KiB. The guest still selects a 16 KiB
     * translation granule and the loader keeps its 16 KiB image alignment.
     */
    mc->minimum_page_bits = 12;
    /* Suppress unrelated legacy PC devices in this ARM handset machine. */
    mc->no_floppy   = true;
    mc->no_cdrom    = true;
    mc->no_parallel = true;
    object_class_property_add_str(klass,
                                  "trustcache",
                                  iphone_get_trustcache,
                                  iphone_set_trustcache);
    object_class_property_add_bool(klass,
                                   "development-ramdisk",
                                   iphone_get_development_ramdisk,
                                   iphone_set_development_ramdisk);
    object_class_property_add(klass,
                              "board-id",
                              "uint32",
                              iphone_get_board_id,
                              iphone_set_board_id,
                              NULL,
                              NULL);
}

/*
 * The base QOM type owns the full machine state allocation. Derived types
 * reuse it and specialize only their class/init behavior.
 */
static const TypeInfo iphone_machine_type = {
    .name          = TYPE_IPHONE_MACHINE,
    .parent        = TYPE_MACHINE,
    .instance_size = sizeof(IPhoneMachineState),
    /* QEMU 11 filters its machine list through target interfaces. */
    .interfaces    = aarch64_machine_interfaces,
    .class_init    = iphone_machine_class_init,
};

/*
 * The A11 selector inherits the base machine's persistent state and
 * commandline properties.
 */
static const TypeInfo t8015_type = {
    .name       = MACHINE_TYPE_NAME("t8015"),
    .parent     = TYPE_IPHONE_MACHINE,
    .class_init = t8015_class_init,
};

static const TypeInfo t8030_iphone_type = {
    .name       = MACHINE_TYPE_NAME("t8030"),
    .parent     = TYPE_IPHONE_MACHINE,
    .class_init = t8030_iphone_class_init,
};

static const TypeInfo t8101_type = {
    .name       = MACHINE_TYPE_NAME("t8101"),
    .parent     = TYPE_IPHONE_MACHINE,
    .class_init = t8101_class_init,
};

static const TypeInfo t8110_type = {
    .name       = MACHINE_TYPE_NAME("t8110"),
    .parent     = TYPE_IPHONE_MACHINE,
    .class_init = t8110_class_init,
};

static const TypeInfo t8110_ios16_type = {
    .name       = MACHINE_TYPE_NAME("t8110-ios16"),
    .parent     = TYPE_IPHONE_MACHINE,
    .class_init = t8110_ios16_class_init,
};

static const TypeInfo t8120_type = {
    .name       = MACHINE_TYPE_NAME("t8120"),
    .parent     = TYPE_IPHONE_MACHINE,
    .class_init = t8120_class_init,
};

/*
 * Inherit the SoC machine's properties and CPU limit, then select the board
 * from -dtb.
 */
static void iphone_family_class_init(ObjectClass* klass, const void* data) {
    MachineClass* mc = MACHINE_CLASS(klass);

    mc->desc = data;
    mc->init = iphone_machine_init;
}

#define IPHONE_FAMILY(name_, parent_, label_) {                 \
    .name       = MACHINE_TYPE_NAME(name_),                     \
    .parent     = MACHINE_TYPE_NAME(parent_),                   \
    .class_init = iphone_family_class_init,                     \
    .class_data = "iPhone " label_ " family (board from -dtb)", \
}

static const TypeInfo iphone_families[] = {
    IPHONE_FAMILY("iphonex",  "t8015",       "X"),
    IPHONE_FAMILY("iphonexs", "t8020",       "XS"),
    IPHONE_FAMILY("iphone11", "t8030",       "11"),
    IPHONE_FAMILY("iphone12", "t8101",       "12"),
    IPHONE_FAMILY("iphone13", "t8110",       "13"),
    IPHONE_FAMILY("iphone14", "t8110-ios16", "14"),
};
#undef IPHONE_FAMILY

/*
 * Register the base before its family selectors so QOM can resolve
 * inheritance when the user chooses -M.
 */
static void iphone_register_types(void) {
    type_register_static(&iphone_machine_type);
    type_register_static(&t8015_type);
    type_register_static(&t8030_iphone_type);
    type_register_static(&t8101_type);
    type_register_static(&t8110_type);
    type_register_static(&t8110_ios16_type);
    type_register_static(&t8120_type);
    type_register_static_array(iphone_families, ARRAY_SIZE(iphone_families));
}
/*
 * Run type registration during QEMU module initialization, before machine
 * creation.
 */
type_init(iphone_register_types)
