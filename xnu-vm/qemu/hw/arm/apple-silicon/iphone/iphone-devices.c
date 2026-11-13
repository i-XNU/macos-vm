/*
 *
 * Initializes the interrupt controller and serial console.
 * Configures AIC for A11-A14 and AIC2 for A15-A16. Removes or disables
 * unsupported hardware from the device tree.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Direct boot iPhone interrupt controllers, serial console and device tree. */

#include "qemu/osdep.h"
#include "hw/arm/apple-silicon/mem.h"
#include "hw/char/apple_uart.h"
#include "hw/core/irq.h"
#include "hw/intc/apple_aic.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "system/address-spaces.h"
#include "system/system.h"
#include "iphone-machine.h"

#define IPHONE_CPU_REGISTERS_BASE 0x210000000ULL

/*
 * Keep the nodes required for boot and device tree references. Disable
 * bindings for retained devices that the board does not implement so
 * their drivers do not probe missing registers or wait for services.
 */
static void iphone_select_devices(IPhoneMachineState* s) {
    static const char* const root_nodes[] = {
        "chosen",
        "options",
        "cpus",
        "aliases",
        "memory",
        "arm-io",
        "defaults",
        "product",
        NULL,
    };
    static const char* const io_nodes[] = {
        "aic",
        "aic-timebase",
        "uart0",
        "pmgr",
        NULL,
    };
    AppleDTNode* tree = s->tree;
    GList*       item;
    GList*       next;

    for (item = tree->children; item; item = next) {
        AppleDTNode* node = item->data;
        const char*  name = apple_dt_get_prop_str(node, "name", &error_fatal);
        /*
         * Cache the next link before potentially deleting the current node
         * from the GList.
         */
        next = item->next;
        if (!g_strv_contains(root_nodes, name))
            apple_dt_del_node(tree, node);
    }
    AppleDTNode* soc = iphone_dt_node(tree, "arm-io");
    /*
     * Older profiles select the minimal I/O binding. A15 and later retain the
     * factory SoC binding used by their platform path.
     */
    if (s->soc->generation < IPHONE_A15)
        apple_dt_set_prop_str(soc, "compatible", "qemu,minimal-io");
    for (item = soc->children; item; item = next) {
        AppleDTNode* node = item->data;
        const char*  name = apple_dt_get_prop_str(node, "name", &error_fatal);
        /*
         * Cache the next link before potentially deleting the current node
         * from the GList.
         */
        next = item->next;
        if (!g_strv_contains(io_nodes, name)   &&
            !(s->soc->generation == IPHONE_A11 &&
              g_str_equal(name, "mcc")))
            apple_dt_del_node(soc, node);
    }
    if (s->soc->generation == IPHONE_A11) {
        /*
         * The early kernel searches the firmware's "mcc" node by name before
         * drivers start. Retain it and redirect its range to our passive
         * readback map. Suppress the physical controller's driver binding
         * because this board implements only the boot-time bounds.
         */
        AppleDTNode* mcc = iphone_dt_node(soc, "mcc");
        /* The arm-io ranges property supplies the physical base. */
        uint64_t reg[]   = { 0, cpu_to_le64(MiB) };
        apple_dt_set_prop(mcc, "reg", sizeof(reg), reg);
        apple_dt_set_prop_str(mcc, "compatible", "qemu,unimplemented-mcc");
    }
    /*
     * Retain the PMGR node for tree references but mark its hardware binding
     * unimplemented. This board does not construct a full power manager.
     */
    apple_dt_set_prop_str(iphone_dt_node(soc, "pmgr"), "compatible",
                          "qemu,unimplemented-pmgr");
}

/*
 * A11-A14 use AIC and A15-A16 use AIC2. Controller addresses are relative
 * to arm-io. The older AIC also accepts an absolute timebase address.
 */
static void iphone_init_interrupts(IPhoneMachineState* s,
                                   MachineState*       machine,
                                   AppleDTNode*        soc,
                                   hwaddr              io_base) {
    AppleDTNode* node;
    AppleDTNode* timebase;
    AppleDTProp* prop;
    hwaddr       base, size;

    node     = iphone_dt_node(soc, "aic");
    timebase = apple_dt_get_node(soc, "aic-timebase");
    prop     = iphone_dt_property(node, "reg", 16);
    base     = io_base + ldq_le_p(prop->data);
    size     = ldq_le_p(prop->data + 8);
    /*
     * AIC2 has a fixed 128 KiB aperture here. Reject a different DT layout
     * instead of exposing only a silently truncated window.
     */
    if (s->soc->generation >= IPHONE_A15) {
        if (size != AIC2_MMIO_SIZE) {
            error_report("%s requires a 128 KiB AIC2 window", s->soc->platform);
            exit(1);
        }
        /*
         * The AIC2 model exposes one CPU and no shared timestamp slots; its
         * DT description must match that capability surface.
         */
        apple_dt_set_prop_u32(node, "#main-cpus", 1);
        apple_dt_set_prop_u32(node, "#shared-timestamps", 0);
        apple_dt_set_prop_u64(node, "aic-iack-offset", AIC2_ACK_OFFSET);
        apple_aic2_init(&s->aic2, OBJECT(s), get_system_memory(), base,
                        &s->cpus[0]->parent_obj, AIC2_IRQ_COUNT);
    }
    else {
        s->aic = apple_aic_create(machine->smp.cpus,
                                  node,
                                  timebase,
                                  io_base);
        object_property_add_child(OBJECT(s), "aic", OBJECT(s->aic));
        sysbus_realize(s->aic, &error_fatal);
        /*
         * The older AIC backend exposes per-CPU MMIO views. Map each view in
         * that CPU's address space and connect the matching normal IRQ
         * output.
         */
        for (unsigned index = 0; index < machine->smp.cpus; ++index) {
            memory_region_add_subregion_overlap(
                &s->cpus[index]->memory,
                base,
                sysbus_mmio_get_region(s->aic, index),
                0);
            sysbus_connect_irq(
                s->aic,
                index,
                qdev_get_gpio_in(DEVICE(s->cpus[index]), ARM_CPU_IRQ));
        }
    }
}

/*
 * Check the UART interrupt against the selected controller before looking up
 * its input. The older controller derives its input count from the device
 * tree's ipid-mask.
 */
static void iphone_init_uart(IPhoneMachineState* s,
                             AppleDTNode*        soc,
                             hwaddr              io_base) {
    AppleDTNode* node;
    AppleDTProp* prop;
    hwaddr       base;
    uint32_t     irq_number;

    node               = iphone_dt_node(soc, "uart0");
    prop               = iphone_dt_property(node, "reg", 16);
    base               = io_base + ldq_le_p(prop->data);
    prop               = iphone_dt_property(node, "interrupts", 4);
    irq_number         = ldl_le_p(prop->data);
    uint32_t irq_count = s->soc->generation >= IPHONE_A15
                             ? AIC2_IRQ_COUNT : APPLE_AIC(s->aic)->numIRQ;
    if (irq_number >= irq_count) {
        error_report("UART interrupt %u exceeds the controller's %u inputs",
                     irq_number, irq_count);
        exit(1);
    }
    /*
     * Select only the controller input adapter. The existing UART device
     * implements the console registers and serial transport.
     */
    qemu_irq uart_irq = s->soc->generation >= IPHONE_A15
                            ? apple_aic2_input(&s->aic2, irq_number)
                            : qdev_get_gpio_in(DEVICE(s->aic), irq_number);
    apple_uart_create(base, 15, 0, serial_hd(0), uart_irq);
}

void iphone_init_devices(IPhoneMachineState* s, MachineState* machine) {
    AppleDTNode* soc;
    AppleDTProp* prop;
    hwaddr       io_base;

    soc = iphone_dt_node(s->tree, "arm-io");
    allocate_ram(get_system_memory(),
                 "t8020.cpu-registers",
                 IPHONE_CPU_REGISTERS_BASE,
                 32 * MiB, 0);
    /*
     * Require both 64-bit ranges cells before taking the parent physical I/O
     * base from byte offset eight.
     */
    prop    = iphone_dt_property(soc, "ranges", 16);
    io_base = ldq_le_p(prop->data + 8);
    iphone_init_interrupts(s, machine, soc, io_base);
    iphone_init_uart(s, soc, io_base);
    iphone_select_devices(s);
}
