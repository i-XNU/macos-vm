/*
 * Implements CPU initialization for direct boot Macs, including Apple specific
 * system registers, CPU identification, timer registers, memory access
 * permissions and hardware configuration registers required by XNU.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Direct boot CPU registers and the EL0 permission walk used since T6021. */

#include "qemu/osdep.h"
#include "accel/tcg/cpu-ops.h"
#include "exec/cputlb.h"
#include "qapi/error.h"
#include "qemu/module.h"
#include "system/address-spaces.h"
#include "target/arm/cpu-features.h"
#include "target/arm/cpregs.h"
#include "target/arm/internals.h"
#include "target/arm/syndrome.h"
#include "mac-cpu.h"

#define TYPE_MAC_T6021_CPU "apple-mac-t6021-cpu"

/* Share the encoding fields common to the Apple implementation registers. */
#define MAC_IMPL_REG(label, op1, cm, op2) \
    .name          = label,               \
    .state         = ARM_CP_STATE_AA64,   \
    .apple_impldef = true,                \
    .opc0          = 3,                   \
    .opc1          = op1,                 \
    .crn           = 15,                  \
    .crm           = cm,                  \
    .opc2          = op2

static uint64_t mac_physical_counter_read(CPUARMState*        env,
                                          const ARMCPRegInfo* ri) {
    return gt_get_countervalue(env);
}

static uint64_t mac_virtual_counter_read(CPUARMState*        env,
                                         const ARMCPRegInfo* ri) {
    /* The virtual alias uses the same offset as the architectural counter. */
    return gt_get_countervalue(env) - env->cp15.cntvoff_el2;
}

static void mac_permission_write(CPUARMState*        env,
                                 const ARMCPRegInfo* ri,
                                 uint64_t            value) {
    if (raw_read(env, ri) == value)
        return;

    raw_write(env, ri, value);
    /* Cached translations may still carry permissions from the old value. */
    tlb_flush(env_cpu(env));
}

static CPAccessResult mac_guarded_access(CPUARMState*        env,
                                         const ARMCPRegInfo* ri,
                                         bool                read) {
    return arm_is_guarded(env) ? CP_ACCESS_OK : CP_ACCESS_TRAP_EL1;
}

/* Counter aliases sample elapsed guest time at the point of each read. */
#define MAC_COUNTER_REG(label, cm, op2, read) { \
    MAC_IMPL_REG(label, 4, cm, op2),            \
    .access = PL0_R,                            \
    .type   = ARM_CP_NO_RAW | ARM_CP_IO,        \
    .readfn = read                              \
}

#define MAC_PERMISSION_REG(label, cm, op2, member) { \
    MAC_IMPL_REG(label, 6, cm, op2),                 \
    .access      = PL1_RW,                           \
    .type        = ARM_CP_OVERRIDE,                  \
    .fieldoffset = offsetof(CPUARMState, member),    \
    .readfn      = raw_read,                         \
    .writefn     = mac_permission_write,             \
    .raw_readfn  = raw_read,                         \
    .raw_writefn = raw_write                         \
}

/*
 * These two groups are plain 64-bit fields, independent of the current
 * translation flags. Use native TCG field loads and stores. The GL1
 * access check still runs before touching the guarded bank.
 */
#define MAC_GL1_REG(label, op2, member) {               \
    MAC_IMPL_REG(label, 6, 10, op2),                    \
    .access      = PL1_RW,                              \
    .accessfn    = mac_guarded_access,                  \
    .type        = ARM_CP_SUPPRESS_TB_END,              \
    .fieldoffset = offsetof(CPUARMState, gxf.member[1]) \
}

/* The EL1 aliases share the architectural exception and thread state. */
#define MAC_EL1_REG(label, cn, cm, op2, member) {                             \
    .name          = label,                                                   \
    .state         = ARM_CP_STATE_AA64,                                       \
    .apple_impldef = true,                                                    \
    .opc0          = 3,                                                       \
    .opc1          = 0,                                                       \
    .crn           = cn,                                                      \
    .crm           = cm,                                                      \
    .opc2          = op2,                                                     \
    .access        = PL1_RW,                                                  \
    .type          = ARM_CP_OVERRIDE | ARM_CP_ALIAS | ARM_CP_SUPPRESS_TB_END, \
    .fieldoffset   = offsetof(CPUARMState, member)                            \
}

static const ARMCPRegInfo mac_cpu_regs[] = {
    {
        MAC_IMPL_REG("APSTS_EL1", 6, 12, 4),
        .access     = PL1_R,
        .type       = ARM_CP_CONST,
        .resetvalue = 1
    },
    MAC_COUNTER_REG("CNTPCT_ALIAS", 10, 5, mac_physical_counter_read),
    MAC_COUNTER_REG("CNTVCT_ALIAS", 10, 6, mac_virtual_counter_read),
    MAC_PERMISSION_REG("SPRR_PERM_EL1",   1, 6, sprr.sprr_el_br_el1[1][1]),
    MAC_PERMISSION_REG("SPRR_UMASK0_EL1", 3, 0, sprr.mprr_el_br_el1[0][0]),
    MAC_GL1_REG("SP_GL1",    0, sp_gl),
    MAC_GL1_REG("TPIDR_GL1", 1, tpidr_gl),
    MAC_GL1_REG("VBAR_GL1",  2, vbar_gl),
    MAC_GL1_REG("SPSR_GL1",  3, spsr_gl),
    MAC_GL1_REG("ASPSR_GL1", 4, aspsr_gl),
    MAC_GL1_REG("ESR_GL1",   5, esr_gl),
    MAC_GL1_REG("ELR_GL1",   6, elr_gl),
    MAC_GL1_REG("FAR_GL1",   7, far_gl),
    MAC_EL1_REG("MAC_TPIDR_EL1", 13, 0, 4, cp15.tpidr_el[1]),
    MAC_EL1_REG("MAC_VBAR_EL1",  12, 0, 0, cp15.vbar_el[1]),
    MAC_EL1_REG("MAC_SPSR_EL1",   4, 0, 0, banked_spsr[BANK_SVC]),
    MAC_EL1_REG("MAC_ELR_EL1",    4, 0, 1, elr_el[1]),
    MAC_EL1_REG("MAC_ESR_EL1",    5, 2, 0, cp15.esr_el[1]),
    MAC_EL1_REG("MAC_FAR_EL1",    6, 0, 0, cp15.far_el[1]),
};

static uint64_t mac_latch_read(CPUARMState* env, const ARMCPRegInfo* ri) {
    return *(uint64_t*)ri->opaque;
}

static void mac_latch_write(CPUARMState*        env,
                            const ARMCPRegInfo* ri,
                            uint64_t            value) {
    *(uint64_t*)ri->opaque = value;
}

static void mac_latch_reset(CPUARMState* env, const ARMCPRegInfo* ri) {
    mac_latch_write(env, ri, 0);
}

/* Passive readback writes leave the current translation flags intact. */
#define MAC_LATCH(label, op1, cm, op2) {   \
    MAC_IMPL_REG(label, op1, cm, op2),     \
    .access      = PL1_RW,                 \
    .type        = ARM_CP_SUPPRESS_TB_END, \
    .readfn      = mac_latch_read,         \
    .writefn     = mac_latch_write,        \
    .raw_readfn  = mac_latch_read,         \
    .raw_writefn = mac_latch_write,        \
    .resetfn     = mac_latch_reset         \
}

/* Preserve tuning writes for readback during the boot CPU's lifetime. */
static const ARMCPRegInfo mac_tuning_regs[] = {
    MAC_LATCH("S3_0_C15_C1_2",   0,  1, 2),
    MAC_LATCH("S3_0_C15_C9_1",   0,  9, 1),
    MAC_LATCH("S3_0_C15_C2_1",   0,  2, 1),
    MAC_LATCH("S3_0_C15_C2_0",   0,  2, 0),
    MAC_LATCH("AMX_CONTEXT_EL1", 4,  5, 0),
    MAC_LATCH("S3_4_C15_C12_5",  4, 12, 5),
};

/* Retain predictor configuration values written by later boot kernels. */
static const ARMCPRegInfo mac_predictor_regs[] = {
    MAC_LATCH("PREDAKEY_LO_EL1", 4, 10, 0),
    MAC_LATCH("PREDAKEY_HI_EL1", 4, 10, 1),
    MAC_LATCH("PREDBKEY_LO_EL1", 4, 10, 2),
    MAC_LATCH("PREDBKEY_HI_EL1", 4, 10, 3),
    MAC_LATCH("SIQ_CFG_EL1",     4, 10, 4),
};

/* Additional readback registers encountered by M2 and later kernels. */
static const ARMCPRegInfo mac_m2_regs[] = {
    MAC_LATCH("JRANGE_EL21",    4, 15, 1),
    MAC_LATCH("JCTL_EL21",      4, 15, 4),
    MAC_LATCH("JCTL_EL0",       4, 15, 6),
    MAC_LATCH("EHID0",          0,  0, 1),
    MAC_LATCH("S3_0_C15_C11_3", 0, 11, 3),
    MAC_LATCH("S3_4_C15_C12_0", 4, 12, 0),
    MAC_LATCH("S3_4_C15_C13_6", 4, 13, 6),
    MAC_LATCH("S3_4_C15_C13_7", 4, 13, 7),
    MAC_LATCH("S3_5_C15_C1_4",  5,  1, 4),
    MAC_LATCH("S3_6_C15_C0_4",  6,  0, 4),
    MAC_LATCH("S3_6_C15_C0_5",  6,  0, 5),
};

static const ARMCPRegInfo mac_m3_regs[] = {
    MAC_LATCH("S3_0_C15_C12_0", 0, 12, 0),
    MAC_LATCH("S3_0_C15_C7_1",  0,  7, 1),
    MAC_LATCH("S3_1_C15_C1_5",  1,  1, 5),
    MAC_LATCH("S3_4_C15_C12_1", 4, 12, 1),
    MAC_LATCH("S3_4_C15_C14_6", 4, 14, 6),
};

/* Each direct boot M3 CPU reports the same AMX generation. */
static const ARMCPRegInfo mac_m3_amx_id[] = {
    {
        MAC_IMPL_REG("AMXIDR_EL1", 6, 2, 7),
        .access     = PL1_R,
        .type       = ARM_CP_CONST,
        .resetvalue = BIT(2)
    },
};

/* Sequoia initializes the Apple generic timer control during startup. */
static const ARMCPRegInfo mac_t6032_agtcnthctl =
    MAC_LATCH("AGTCNTHCTL_EL21", 4, 9, 6);

static const ARMCPRegInfo mac_t6032_agtcntvct =
    MAC_COUNTER_REG("AGTCNTVCT_EL0", 11, 7, mac_virtual_counter_read);

static void mac_t6032_timer_alias(ARMCPU*     cpu,
                                  const char* name,
                                  unsigned    crm,
                                  unsigned    opc2,
                                  unsigned    arm_crm,
                                  unsigned    arm_opc2) {
    ARMCPRegInfo        alias;

    uint32_t            key   = ENCODE_AA64_CP_REG(3, 3, 14, arm_crm, arm_opc2);
    const ARMCPRegInfo* timer = get_arm_cp_reginfo(cpu->cp_regs, key);

    if (!timer)
        error_setg(&error_fatal, "Missing ARM timer register for %s", name);

    /* Share the timer's deadlines, interrupt and access callbacks. */
    alias                     = *timer;
    alias.name                = name;
    alias.apple_impldef       = true;
    alias.opc1                = 1;
    alias.crn                 = 15;
    alias.crm                 = crm;
    alias.opc2                = opc2;
    alias.access             &= PL1_RW;
    alias.type               |= ARM_CP_ALIAS;
    alias.nv2_redirect_offset = 0;
    /* The architectural register handles reset for the shared timer. */
    alias.resetfn = arm_cp_reset_ignore;
    define_one_arm_cp_reg(cpu, &alias);
}

static void mac_latches_init(ARMCPU*             cpu,
                             const ARMCPRegInfo* regs,
                             uint64_t*           state,
                             size_t              count) {
    /* Bind each register description to a distinct machine owned value. */
    for (size_t i = 0; i < count; i++)
        define_one_arm_cp_reg_with_opaque(cpu, &regs[i], &state[i]);
}

void mac_cpu_registers_init(ARMCPU*          cpu,
                            MacCPURegisters* state,
                            MacCPUProfile    profile) {
    /* Keep the register descriptions and backing arrays in lockstep. */
    QEMU_BUILD_BUG_ON(G_N_ELEMENTS(state->tuning) !=
                      G_N_ELEMENTS(mac_tuning_regs));
    QEMU_BUILD_BUG_ON(G_N_ELEMENTS(state->predictor) !=
                      G_N_ELEMENTS(mac_predictor_regs));
    QEMU_BUILD_BUG_ON(G_N_ELEMENTS(state->m2) != G_N_ELEMENTS(mac_m2_regs));
    QEMU_BUILD_BUG_ON(G_N_ELEMENTS(state->m3) != G_N_ELEMENTS(mac_m3_regs));

    /* Install the common interface, then the registers each profile needs. */
    define_arm_cp_regs(cpu, mac_cpu_regs);
    mac_latches_init(cpu, mac_tuning_regs, state->tuning,
                     G_N_ELEMENTS(mac_tuning_regs));
    if (profile != MAC_CPU_M1)
        mac_latches_init(cpu, mac_predictor_regs, state->predictor,
                         G_N_ELEMENTS(mac_predictor_regs));
    if (profile >= MAC_CPU_M2)
        mac_latches_init(cpu, mac_m2_regs, state->m2,
                         G_N_ELEMENTS(mac_m2_regs));
    if (profile >= MAC_CPU_M3) {
        define_arm_cp_regs(cpu, mac_m3_amx_id);
        mac_latches_init(cpu, mac_m3_regs, state->m3,
                         G_N_ELEMENTS(mac_m3_regs));
    }
    if (profile == MAC_CPU_T6032) {
        define_one_arm_cp_reg_with_opaque(cpu, &mac_t6032_agtcnthctl,
                                          &state->agtcnthctl);
        define_one_arm_cp_reg(cpu, &mac_t6032_agtcntvct);
        mac_t6032_timer_alias(cpu, "AGTCNTHV_TVAL_EL21", 15, 4, 3, 0);
        mac_t6032_timer_alias(cpu, "AGTCNTHV_CTL_EL21", 0, 5, 3, 1);
        mac_t6032_timer_alias(cpu, "AGTCNTHP_CTL_EL21", 13, 4, 2, 1);
    }
}

static bool mac_t6021_tlb_fill(CPUState*        cs,
                               CPUTLBEntryFull* out,
                               vaddr            addr,
                               MMUAccessType    access,
                               int              mmu_idx,
                               MemOp            memop,
                               int              size,
                               bool             probe,
                               uintptr_t        ra) {
    ARMMMUFaultInfo* fault;
    ARMMMUFaultInfo  local_fault = { 0 };
    CPUARMState*     env         = &ARM_CPU(cs)->env;

    uint64_t features, syndrome;
    uint32_t fsc, exception;
    bool     filled;
    bool     write = access == MMU_DATA_STORE;

    if (arm_current_el(env) != 0           ||
        !(env->sprr.sprr_config_el[1] & 1) ||
        core_to_arm_mmu_idx(env, mmu_idx) != ARMMMUIdx_E10_0) {
        return arm_cpu_tlb_fill_align(cs, out, addr, access, mmu_idx, memop,
                                      size, probe, ra);
    }

    /*
     * The shared walker selects its full SPRR permissions with the SPTM
     * feature bit. Scope that selection to the EL0 stage1 walk so the
     * Mac CPU keeps its own exception and system register behavior.
     */
    features    = env->features;
    fault       = env->tlb_fi ? env->tlb_fi : &local_fault;
    env->tlb_fi = fault;
    set_feature(env, ARM_FEATURE_APPLE_SPTM);
    /* Probe first so this CPU can raise the appropriate abort from the fault. */
    filled        = arm_cpu_tlb_fill_align(cs, out, addr, access, mmu_idx, memop,
                                           size, true, ra);
    env->features = features;
    if (filled || probe)
        return filled;

    /* This CPU uses AArch64 EL1 without a second translation stage. */
    fsc                     = arm_fi_to_lfsc(fault);
    env->exception.vaddress = addr;
    env->exception.fsr      = fsc | (write ? BIT(11) : 0);

    if (access == MMU_INST_FETCH) {
        exception = fault->type == ARMFault_GXF_Abort ? EXCP_GXF_ABORT
                                                      : EXCP_PREFETCH_ABORT;
        syndrome  = fault->type == ARMFault_Alignment ? syn_pcalignment() :
                    syn_insn_abort(false, fault->ea, fault->s1ptw, fsc & 0x3f);
    }
    else {
        exception = EXCP_DATA_ABORT;
        syndrome  = syn_data_abort_no_iss(false, 0, fault->ea, 0, fault->s1ptw,
                                          write, fsc & 0x3f);
        syndrome |= (uint64_t)fault->dirtybit << 37;
    }

    raise_exception_ra(env, exception, syndrome, 1, ra);
}

static void mac_t6021_cpu_class_init(ObjectClass* oc, const void* data) {
    static TCGCPUOps ops;
    CPUClass*        cc = CPU_CLASS(oc);

    /* Override the walker on this subclass while
     * retaining the other TCG hooks.
     */
    if (cc->tcg_ops) {
        ops                = *cc->tcg_ops;
        ops.tlb_fill_align = mac_t6021_tlb_fill;
        cc->tcg_ops        = &ops;
    }
}

AppleA13State* mac_cpu_from_node(AppleDTNode* node, MacCPUProfile profile) {
    static const char* const frequencies[] = {
        "timebase-frequency",
        "fixed-frequency",
        "peripheral-frequency",
        "memory-frequency",
        "bus-frequency",
        "clock-frequency",
    };

    Object*        obj;
    AppleA13State* acpu;
    ARMCPU*        cpu;
    uint64_t       mpidr;

    const char* name    = apple_dt_get_prop_str(node, "name",         &error_fatal);
    uint32_t    id      = apple_dt_get_prop_u32(node, "cpu-id",       &error_fatal);
    uint32_t    reg     = apple_dt_get_prop_u32(node, "reg",          &error_fatal);
    uint32_t    cluster = apple_dt_get_prop_u32(node, "cluster-id",   &error_fatal);
    uint16_t    type    = apple_dt_get_prop_u16(node, "cluster-type", &error_fatal);

    g_autofree char* expected = g_strdup_printf("cpu%u", id);

    /* The A13 cluster indexes its CPU and IPI arrays by the firmware ID. */
    if (id >= ARRAY_SIZE(((AppleA13Cluster*)NULL)->cpus) ||
        !g_str_equal(name, expected)                     ||
        (id == 0 && reg != 0)                            ||
        cluster  > UINT8_MAX                             ||
        (reg >> ARM_AFF1_SHIFT) != cluster               ||
        (type != 'E' && type != 'P'))
        error_setg(&error_fatal, "Invalid Mac CPU topology for %s", name);

    if (profile < MAC_CPU_T6021)
        return apple_a13_from_node(node);

    obj              = object_new(TYPE_MAC_T6021_CPU);
    acpu             = APPLE_A13(obj);
    cpu              = &acpu->parent_obj;
    DEVICE(obj)->id  = g_strdup(name);
    acpu->cpu_id     = id;
    acpu->phys_id    = reg;
    acpu->cluster_id = cluster;

    /* Encode the ADT's physical core and cluster type in MPIDR affinity. */
    mpidr = acpu->phys_id | BIT_ULL(31);
    if (type == 'P')
        mpidr |= BIT_ULL(ARM_AFF2_SHIFT);

    cpu->midr = FIELD_DP64(0,         MIDR_EL1, IMPLEMENTER,  0x61);
    cpu->midr = FIELD_DP64(cpu->midr, MIDR_EL1, ARCHITECTURE, 0x0f);
    cpu->midr = FIELD_DP64(cpu->midr, MIDR_EL1, VARIANT,      1);
    cpu->midr = FIELD_DP64(cpu->midr, MIDR_EL1, REVISION,     1);

    object_property_set_uint(obj, "mp-affinity",       mpidr, &error_fatal);
    object_property_set_bool(obj, "start-powered-off", true,  &error_fatal);
    object_property_set_bool(obj, "has_el3",           false, &error_fatal);
    object_property_set_bool(obj, "has_el2",           false, &error_fatal);
    object_property_set_bool(obj, "pmu",               false, &error_fatal);

    /* Shared physical memory sits below any CPU-local register overlays. */
    memory_region_init(&acpu->memory, obj, "cpu-memory", UINT64_MAX);
    memory_region_init_alias(&acpu->sysmem,
                             obj,
                             "sysmem",
                             get_system_memory(),
                             0,
                             UINT64_MAX);
    memory_region_add_subregion_overlap(&acpu->memory, 0, &acpu->sysmem, -2);

    /* Publish the boot CPU and its virtual timer frequency in the ADT. */
    apple_dt_del_prop_named(node, "reg-private");
    apple_dt_del_prop_named(node, "cpu-uttdbg-reg");
    apple_dt_del_prop_named(node, "coresight-reg");
    apple_dt_set_prop_str(node, "state", "running");

    for (size_t i = 0; i < G_N_ELEMENTS(frequencies); i++)
        apple_dt_set_prop_u64(node, frequencies[i], 24000000);

    return acpu;
}

static const TypeInfo mac_cpu_types[] = {
    {
        .name       = TYPE_MAC_T6021_CPU,
        .parent     = TYPE_APPLE_A13,
        .class_init = mac_t6021_cpu_class_init,
    },
};

DEFINE_TYPES(mac_cpu_types)
