/*
 * Implements CPU and hardware initialization for SPTM enabled Macs, including
 * Apple specific CPU registers, memory tagging storage, page state tables and
 * the memory regions required during monitor initialization.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* CPU setup and device mappings for Macs that boot via SPTM. */

#include "qemu/osdep.h"
#include "hw/arm/apple-silicon/mem.h"
#include "hw/core/or-irq.h"
#include "hw/core/sysbus.h"
#include "qapi/error.h"
#include "qemu/bswap.h"
#include "system/address-spaces.h"
#include "target/arm/cpu-features.h"
#include "target/arm/cpregs.h"
#include "target/arm/internals.h"
#include "../sptm.h"
#include "../sptm-cpu.h"
#include "mac-machine.h"
#include "mac-sptm.h"

#define SPTM_SAPT_BASE 0x231000000ULL
#define SPTM_GPU_BASE  0x230000000ULL

void mac_sptm_prepare_devices(MachineState* machine, AppleDTNode* tree) {
    static const char* const gpu_ranges[] = {
        "gfx-shared-region",
        "gpu-region",
        "gfx-handoff",
        "gfx-shared-l2-region",
    };
    static const char* const sart_ranges[] = {
        "mac.sart-ans.regs",
        "mac.sart-ans.power",
        "mac.sart-ans.ans",
    };

    uint64_t     entries  = machine->ram_size / SPTM_PAGE_SIZE;
    AppleDTNode* io       = mac_dt_node(tree,     "arm-io");
    AppleDTNode* sapt     = mac_dt_node(io,       "sapt");
    AppleDTNode* sgx      = mac_dt_node(io,       "sgx");
    AppleDTNode* sart     = mac_dt_node(io,       "sart-ans");
    AppleDTProp* sart_reg = mac_dt_property(sart, "reg", 48);
    hwaddr       io_base  =
        ldq_le_p(mac_dt_property(io, "ranges", 16)->data + 8);

    /* SPTM initializes the storage SART even for a RAM disk boot. */
    for (unsigned i = 0; i < ARRAY_SIZE(sart_ranges); i++) {
        hwaddr addr = ldq_le_p(sart_reg->data + 16 * i);
        hwaddr size = ldq_le_p(sart_reg->data + 16 * i + 8);

        mac_sptm_require(size == (i ? 0x4000 : 0xc000),
                         "invalid ANS SART register size");

        addr = mac_mmio_address(sart_ranges[i], io_base, addr, size);
        allocate_ram(get_system_memory(), sart_ranges[i], addr, size, 0);
    }

    apple_dt_set_prop_str(mac_dt_node(io, "ans"),
                          "compatible",
                          "qemu,unimplemented-ans");

    /* The monitor uses two page state bits per 16 KiB guest RAM page. */
    allocate_ram(get_system_memory(),
                 "mac.sapt",
                 SPTM_SAPT_BASE,
                 ROUND_UP_16K(DIV_ROUND_UP(entries, 4)),
                 0);
    apple_dt_set_prop_u64(sapt, "n-entries", entries);
    apple_dt_set_prop_u64(sapt, "table-address", SPTM_SAPT_BASE);

    /* Reserve the monitor's boot metadata windows for the absent GPU. */
    allocate_ram(get_system_memory(),
                 "mac.sptm-gpu-boot",
                 SPTM_GPU_BASE,
                 ARRAY_SIZE(gpu_ranges) * SPTM_PAGE_SIZE,
                 0);

    for (unsigned i = 0; i < ARRAY_SIZE(gpu_ranges); i++) {
        g_autofree char* base = g_strdup_printf("%s-base", gpu_ranges[i]);
        g_autofree char* size = g_strdup_printf("%s-size", gpu_ranges[i]);

        apple_dt_set_prop_u64(sgx, base, SPTM_GPU_BASE + i * SPTM_PAGE_SIZE);
        apple_dt_set_prop_u64(sgx, size, SPTM_PAGE_SIZE);
    }

    apple_dt_set_prop_u64(sgx, "gfx-data-base", 0);
    apple_dt_set_prop_u64(sgx, "gfx-data-size", 0);
    apple_dt_set_prop_u64(sgx, "rtkit-private-vm-region-base", 1ULL << 36);
    apple_dt_set_prop_u64(sgx, "rtkit-private-vm-region-size", 1ULL << 36);
    apple_dt_set_prop_str(sgx, "compatible", "qemu,unimplemented-gpu");
}

static uint64_t mac_agtcnthctl_read(CPUARMState* env, const ARMCPRegInfo* ri) {
    return *(uint64_t*)ri->opaque;
}

static void mac_agtcnthctl_write(CPUARMState*        env,
                                 const ARMCPRegInfo* ri,
                                 uint64_t            value) {
    *(uint64_t*)ri->opaque = value;
}

static void mac_agtcnthctl_reset(CPUARMState* env, const ARMCPRegInfo* ri) {
    mac_agtcnthctl_write(env, ri, 0);
}

/*
 * TCG accesses plain exception and thread fields directly. Keep raw
 * access for the debugger and reset checks. Reset has its own callback.
 * EL1 views redirect to EL2 when running at EL2 with HCR.E2H set.
 * Stack pointers, timers and permission registers keep their callbacks.
 */
static void mac_sptm_direct_reg(ARMCPU*   cpu,
                                uint32_t  key,
                                ptrdiff_t offset,
                                uint32_t  host_key) {
    ARMCPRegInfo* reg = g_hash_table_lookup(cpu->cp_regs,
                                            GUINT_TO_POINTER(key));

    g_assert(reg && reg->raw_readfn && reg->raw_writefn);

    reg->fieldoffset      = offset;
    reg->vhe_redir_to_el2 = host_key;
    reg->readfn           = NULL;
    reg->writefn          = NULL;
    reg->type            |= ARM_CP_SUPPRESS_TB_END;
}

static void mac_sptm_direct_regs(ARMCPU* cpu) {
    /*
     * The normal banks use Op1=0/4. The guarded views use CRm=10/11.
     * TPIDR_EL2 has a distinct Op2. Keep the two keys explicit so this
     * difference is visible alongside the corresponding CPU fields.
     */
#define MAC_NORMAL(crn, crm, lowop, highop, field, lo, hi) \
    { ENCODE_AA64_CP_REG(3, 0, crn, crm, lowop),           \
      ENCODE_AA64_CP_REG(3, 4, crn, crm, highop),          \
      offsetof(CPUARMState, field[lo]), offsetof(CPUARMState, field[hi]) }

#define MAC_GUARDED(op, field)              \
    { ENCODE_AA64_CP_REG(3, 6, 15, 10, op), \
      ENCODE_AA64_CP_REG(3, 6, 15, 11, op), \
      offsetof(CPUARMState, gxf.field[1]), offsetof(CPUARMState, gxf.field[2]) }

    static const struct {
        uint32_t  guest, host;
        ptrdiff_t el1, el2;
    }
    regs[] = {
        MAC_NORMAL(13, 0, 4, 2, cp15.tpidr_el, 1,        2),
        MAC_NORMAL(12, 0, 0, 0, cp15.vbar_el,  1,        2),
        MAC_NORMAL( 4, 0, 0, 0, banked_spsr,   BANK_SVC, BANK_HYP),
        MAC_NORMAL( 4, 0, 1, 1, elr_el,        1,        2),
        MAC_NORMAL( 5, 2, 0, 0, cp15.esr_el,   1,        2),
        MAC_NORMAL( 6, 0, 0, 0, cp15.far_el,   1,        2),
        /* Op2=0 is the live stack pointer and must keep its callbacks. */
        MAC_GUARDED(1, tpidr_gl),
        MAC_GUARDED(2, vbar_gl),
        MAC_GUARDED(3, spsr_gl),
        MAC_GUARDED(4, aspsr_gl),
        MAC_GUARDED(5, esr_gl),
        MAC_GUARDED(6, elr_gl),
        MAC_GUARDED(7, far_gl),
    };
#undef MAC_NORMAL
#undef MAC_GUARDED

    for (unsigned i = 0; i < ARRAY_SIZE(regs); i++) {
        mac_sptm_direct_reg(cpu, regs[i].host,  regs[i].el2, 0);
        mac_sptm_direct_reg(cpu, regs[i].guest, regs[i].el1, regs[i].host);
    }
}

static void mac_sptm_register_cpu(ARMCPU* cpu, void* opaque) {
    static const ARMCPRegInfo vtr = {
        .name   = "ICH_VTR_EL2",
        .state  = ARM_CP_STATE_AA64,
        .opc0   = 3,
        .opc1   = 4,
        .crn    = 12,
        .crm    = 11,
        .opc2   = 1,
        .type   = ARM_CP_CONST,
        .access = PL2_R,
    };
    /* Preserve the EL2 Apple timer control value for guest readback. */
    static const ARMCPRegInfo timer_control = {
        .name          = "AGTCNTHCTL_EL2",
        .state         = ARM_CP_STATE_AA64,
        .opc0          = 3,
        .opc1          = 4,
        .crn           = 15,
        .crm           = 12,
        .opc2          = 6,
        .apple_impldef = true,
        .access        = PL2_RW,
        .readfn        = mac_agtcnthctl_read,
        .raw_readfn    = mac_agtcnthctl_read,
        .writefn       = mac_agtcnthctl_write,
        .raw_writefn   = mac_agtcnthctl_write,
        .resetfn       = mac_agtcnthctl_reset,
    };

    MacSPTM* sptm = opaque;

    sptm->registers = sptm_cpu_init(cpu, sptm->version);
    mac_sptm_direct_regs(cpu);
    /* XNU reads the virtual GIC type at EL2 during startup. */
    define_one_arm_cp_reg(cpu, &vtr);
    define_one_arm_cp_reg_with_opaque(cpu, &timer_control, &sptm->agtcnthctl);
}

ARMCPU* mac_sptm_create_cpu(MachineState* machine,
                            MacSPTM*      sptm,
                            AppleDTNode*  cpu_node,
                            unsigned      part,
                            hwaddr        dram) {
    static const unsigned timer_outputs[] = {
        GTIMER_PHYS,
        GTIMER_VIRT,
        GTIMER_HYP,
        GTIMER_HYPVIRT,
    };
    static const char* const frequencies[] = {
        "timebase-frequency",
        "fixed-frequency",
        "peripheral-frequency",
        "memory-frequency",
        "bus-frequency",
        "clock-frequency",
    };

    ARMCPU*      cpu    = ARM_CPU(object_new(ARM_CPU_TYPE_NAME("apple-gxf")));
    DeviceState* timers = qdev_new(TYPE_OR_IRQ);

    cpu->midr = FIELD_DP64(0,         MIDR_EL1, IMPLEMENTER,  0x61);
    cpu->midr = FIELD_DP64(cpu->midr, MIDR_EL1, ARCHITECTURE, 0xf);
    cpu->midr = FIELD_DP64(cpu->midr, MIDR_EL1, PARTNUM,      part);

    /* The version 26 handoff uses these instruction features and MTE tags. */
    if (sptm->version >= 26) {
        FIELD_DP64_IDREG(&cpu->isar, ID_AA64ISAR2, CSSC, 1);
        FIELD_DP64_IDREG(&cpu->isar, ID_AA64PFR1,  MTEX, 1);
        object_property_set_uint(OBJECT(cpu), "sve-max-vq", 4,     &error_fatal);
        object_property_set_bool(OBJECT(cpu), "sme512",     true,  &error_fatal);

        /* One byte holds two allocation tags for two 16-byte granules. */
        memory_region_init(&sptm->tag_memory,
                           OBJECT(machine),
                           "mac.tag-memory",
                           UINT64_MAX / 32);
        memory_region_init_ram(&sptm->tag_ram,
                               NULL,
                               "mac.dram-tags",
                               machine->ram_size / 32,
                               &error_fatal);
        memory_region_add_subregion(&sptm->tag_memory,
                                    dram / 32,
                                    &sptm->tag_ram);
        object_property_set_link(OBJECT(cpu),
                                 "tag-memory",
                                 OBJECT(&sptm->tag_memory),
                                 &error_fatal);
        /*
         * The single DRAM bank is fixed for the machine lifetime. Give the
         * CPU the same tag bytes as the mapped region, never a second copy.
         */
        cpu->fixed_tag_ram.base = dram / 32;
        cpu->fixed_tag_ram.size = memory_region_size(&sptm->tag_ram);
        cpu->fixed_tag_ram.host = memory_region_get_ram_ptr(&sptm->tag_ram);
    }

    unset_feature(&cpu->env, ARM_FEATURE_CBAR);
    unset_feature(&cpu->env, ARM_FEATURE_CBAR_RO);
    set_feature(&cpu->env,   ARM_FEATURE_APPLE_SPTM);
    set_feature(&cpu->env,   ARM_FEATURE_APPLE_T8140);
    object_property_set_bool(OBJECT(cpu), "has_el3", false, &error_fatal);
    object_property_set_uint(OBJECT(cpu), "cntfrq", 24000000, &error_fatal);
    object_property_set_link(OBJECT(cpu), "memory",
                             OBJECT(get_system_memory()),
                             &error_fatal);
    object_property_add_child(OBJECT(machine), "cpu", OBJECT(cpu));
    cpu->register_board_regs = mac_sptm_register_cpu;
    cpu->board_regs_opaque   = sptm;
    qdev_realize_and_unref(DEVICE(cpu), NULL, &error_fatal);

    /* The Apple timer interrupt path combines the timers on the CPU's FIQ. */
    object_property_add_child(OBJECT(machine), "timer-irq", OBJECT(timers));
    object_property_set_int(OBJECT(timers),    "num-lines",
                            ARRAY_SIZE(timer_outputs),
                            &error_fatal);
    qdev_realize_and_unref(timers, NULL, &error_fatal);

    for (unsigned i = 0; i < ARRAY_SIZE(timer_outputs); i++)
        qdev_connect_gpio_out(DEVICE(cpu),
                              timer_outputs[i],
                              qdev_get_gpio_in(timers, i));

    qdev_connect_gpio_out(timers,
                          0,
                          qdev_get_gpio_in(DEVICE(cpu),
                          ARM_CPU_FIQ));
    /* Limit the ADT to the CPU interfaces provided by this machine. */
    apple_dt_del_prop_named(cpu_node, "reg-private");
    apple_dt_del_prop_named(cpu_node, "cpu-uttdbg-reg");
    apple_dt_del_prop_named(cpu_node, "coresight-reg");
    apple_dt_set_prop_str(cpu_node,   "state", "running");

    for (unsigned i = 0; i < ARRAY_SIZE(frequencies); i++)
        apple_dt_set_prop_u64(cpu_node, frequencies[i], 24000000);

    return cpu;
}
