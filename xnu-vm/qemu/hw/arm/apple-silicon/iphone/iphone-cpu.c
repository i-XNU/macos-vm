/*
 *
 * Creates CPU clusters and cores. Configures Apple specific registers,
 * processor identification, CPU features, memory permissions and timer
 * connections for each chip generation.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

/* Direct boot iPhone CPU clusters and Apple system registers. */

#include "qemu/osdep.h"
#include "exec/cputlb.h"
#include "exec/tb-flush.h"
#include "hw/arm/boot.h"
#include "hw/core/qdev-properties.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "system/tcg.h"
#include "target/arm/cpregs.h"
#include "target/arm/internals.h"
#include "iphone-machine.h"

/*
 * The tuple (opc0, opc1, crn, crm, opc2) identifies the AArch64 system
 * register. The access field selects the guest privilege levels allowed to
 * use it.
 * `fieldoffset` refers to CPU storage.
 * `opaque` refers to a per-CPU latch.
 * Guest instructions use `readfn` and `writefn`.
 * Raw callbacks handle reads and writes for state transfer.
 * `CONST` returns `resetvalue`.
 * `OVERRIDE` allows replacement.
 * `ALIAS denotes a second name for shared state.
 * The live counters use `IO` for I/O handling and `NO_RAW` to exclude them
 * from raw state transfers.
 */

/*
 * APRR words participate in permission lookup. A guest update must discard
 * translations carrying permissions computed from the old words.
 */
static void aprr_write(CPUARMState*        env,
                       const ARMCPRegInfo* ri,
                       uint64_t            value) {
    raw_write(env, ri, value);
    tlb_flush(env_cpu(env));
}

/*
 * Build an AArch64 Op0=3/Op1=4/CRn=15/CRm=2 descriptor. `n` selects persistent
 * CPU aprr[] storage, while `op` selects the instruction encoding.
 * The guest writes flush translations. Raw snapshot accesses use the CPU
 * field directly.
 */
#define APRR_REG(n, op, access_bits, initial) {       \
    .name          = "APRR" #op,                      \
    .state         = ARM_CP_STATE_AA64,               \
    .apple_impldef = true,                            \
    .opc0          = 3,                               \
    .opc1          = 4,                               \
    .crn           = 15,                              \
    .crm           = 2,                               \
    .opc2          = op,                              \
    .access        = access_bits,                     \
    .fieldoffset   = offsetof(CPUARMState, aprr[n]),  \
    .readfn        = raw_read,                        \
    .writefn       = aprr_write,                      \
    .raw_readfn    = raw_read,                        \
    .raw_writefn   = raw_write,                       \
    .resetvalue    = initial                          \
}

/*
 * Each four-bit slot in the first two tables hold three permission bits.
 * The PTE selects a slot in the EL0 or EL1 table. The other two words
 * select which slots to restrict and which permission bits to clear.
 */
static const ARMCPRegInfo iphone_aprr_regs[] = {
    /* EL0 permission entries indexed by the PTE AP/PXN/XN combination. */
    APRR_REG(0, 0, PL1_RW, 0x4545010065670001ULL),
    /* EL1 permission entries use the same index but a separate policy word. */
    APRR_REG(1, 1, PL1_RW, 0x4455445464666477ULL),
    /* Reset with no extra per-index suppression enabled. */
    APRR_REG(2, 6, PL1_RW, 0),
    /*
     * The suppression value table is also accessible through the specified
     * userspace encoding.
     */
    APRR_REG(3, 7, PL0_RW, 0x3232767712107776ULL),
};

/*
 * These Apple counter names must stay on the same timebase as CPU timers. The
 * virtual alias subtracts CNTVOFF_EL2. The physical alias uses the unadjusted
 * architectural count.
 */
static uint64_t t8101_counter_read(CPUARMState* env, const ARMCPRegInfo* ri) {
    uint64_t offset = ri->opc2 == 6 ? env->cp15.cntvoff_el2 : 0;
    return gt_get_countervalue(env) - offset;
}

/*
 * Install only the status/timer views needed by this boot path. APSTS is a
 * constant readiness response. Counter views are live I/O and excluded from
 * raw migration snapshots.
 */
static const ARMCPRegInfo t8101_status_regs[] = {
    /* Firmware normally marks the pointer authentication keys ready. */
    {.name          = "T8101_APSTS_EL1",
     .state         = ARM_CP_STATE_AA64,
     .apple_impldef = true,
     .opc0          = 3,
     .opc1          = 6,
     .crn           = 15,
     .crm           = 12,
     .opc2          = 4,
     .access        = PL1_R,
     .type          = ARM_CP_CONST,
     .resetvalue    = 1},
    /* Counter aliases used by T8101. This machine runs without EL2. */
    {.name          = "T8101_CNTPCT_ALIAS",
     .state         = ARM_CP_STATE_AA64,
     .apple_impldef = true,
     .opc0          = 3,
     .opc1          = 4,
     .crn           = 15,
     .crm           = 10,
     .opc2          = 5,
     .access        = PL0_R,
     .type          = ARM_CP_NO_RAW | ARM_CP_IO,
     .readfn        = t8101_counter_read},
    {.name          = "T8101_CNTVCT_ALIAS",
     .state         = ARM_CP_STATE_AA64,
     .apple_impldef = true,
     .opc0          = 3,
     .opc1          = 4,
     .crn           = 15,
     .crm           = 10,
     .opc2          = 6,
     .access        = PL0_R,
     .type          = ARM_CP_NO_RAW | ARM_CP_IO,
     .readfn        = t8101_counter_read},
};

/*
 * Changing an SPRR permission word invalidates cached page permissions. Reuse
 * canonical CPU fields instead of maintaining an independent policy copy.
 */
static void t8101_permission_write(CPUARMState*        env,
                                   const ARMCPRegInfo* ri,
                                   uint64_t            value) {
    raw_write(env, ri, value);
    tlb_flush(env_cpu(env));
}

/*
 * Override the inherited encoding's storage/access behavior for the normal
 * EL1 permission word and the selected userspace mask bank. Guest MSRs add a
 * TLB flush; raw restore accesses write the same underlying fields.
 */
static const ARMCPRegInfo t8101_permission_regs[] = {
    {.name          = "T8101_SPRR_PERM_EL1",
     .state         = ARM_CP_STATE_AA64,
     .apple_impldef = true,
     .opc0          = 3,
     .opc1          = 6,
     .crn           = 15,
     .crm           = 1,
     .opc2          = 6,
     .access        = PL1_RW,
     .type          = ARM_CP_OVERRIDE,
     .fieldoffset   = offsetof(CPUARMState, sprr.sprr_el_br_el1[1][1]),
     .readfn        = raw_read,
     .writefn       = t8101_permission_write,
     .raw_readfn    = raw_read,
     .raw_writefn   = raw_write},
    {.name          = "T8101_SPRR_UMASK0_EL1",
     .state         = ARM_CP_STATE_AA64,
     .apple_impldef = true,
     .opc0          = 3,
     .opc1          = 6,
     .crn           = 15,
     .crm           = 3,
     .opc2          = 0,
     .access        = PL1_RW,
     .type          = ARM_CP_OVERRIDE,
     .fieldoffset   = offsetof(CPUARMState, sprr.mprr_el_br_el1[0][0]),
     .readfn        = raw_read,
     .writefn       = t8101_permission_write,
     .raw_readfn    = raw_read,
     .raw_writefn   = raw_write},
};

/*
 * Guarded bank encodings are valid only while the CPU is in its guarded
 * context. A normal context access follows the existing CPU's EL1 trap path
 * instead of exposing the hidden bank.
 */
static CPAccessResult t8101_guarded_access(CPUARMState*        env,
                                           const ARMCPRegInfo* ri,
                                           bool                read) {
    return arm_is_guarded(env) ? CP_ACCESS_OK : CP_ACCESS_TRAP_EL1;
}

/*
 * Map the eight Op2 values of CRm=10 onto the existing guarded GL1 fields.
 * The access callback enforces guarded context visibility. Field offsets keep
 * exception delivery and MRS/MSR readbacks coherent.
 */
#define T8101_GXF_REG(label, op, member) {                 \
    .name          = label,                                \
    .state         = ARM_CP_STATE_AA64,                    \
    .apple_impldef = true,                                 \
    .opc0          = 3,                                    \
    .opc1          = 6,                                    \
    .crn           = 15,                                   \
    .crm           = 10,                                   \
    .opc2          = op,                                   \
    .access        = PL1_RW,                               \
    .accessfn      = t8101_guarded_access,                 \
    .fieldoffset   = offsetof(CPUARMState, gxf.member[1]), \
    .readfn        = raw_read,                             \
    .writefn       = raw_write                             \
}

/*
 * Rows follow Op2=0..7:
 * 0: Stack.
 * 1: Thread pointer.
 * 2: Vector base.
 * 3: Saved status.
 * 4: Auxiliary saved status.
 * 5: Syndrome.
 * 6: Exception return.
 * 7: Fault address.
 * Each name is a view of the corresponding existing GXF bank.
 */
static const ARMCPRegInfo t8101_guarded_regs[] = {
    /* A14 places the GL1 exception state bank at CRm 10. */
    T8101_GXF_REG("T8101_SP_GL1",    0, sp_gl),
    T8101_GXF_REG("T8101_TPIDR_GL1", 1, tpidr_gl),
    T8101_GXF_REG("T8101_VBAR_GL1",  2, vbar_gl),
    T8101_GXF_REG("T8101_SPSR_GL1",  3, spsr_gl),
    T8101_GXF_REG("T8101_ASPSR_GL1", 4, aspsr_gl),
    T8101_GXF_REG("T8101_ESR_GL1",   5, esr_gl),
    T8101_GXF_REG("T8101_ELR_GL1",   6, elr_gl),
    T8101_GXF_REG("T8101_FAR_GL1",   7, far_gl),
};

/*
 * Define the normal EL1 spelling of an exception state register with Op1=0.
 * `OVERRIDE` corrects the inherited view and `ALIAS` prevents duplicate raw
 * serialization of shared state.
 */
#define T8101_NORMAL_REG(label, cn, cm, op, member) { \
    .name          = label,                           \
    .state         = ARM_CP_STATE_AA64,               \
    .apple_impldef = true,                            \
    .opc0          = 3,                               \
    .opc1          = 0,                               \
    .crn           = cn,                              \
    .crm           = cm,                              \
    .opc2          = op,                              \
    .access        = PL1_RW,                          \
    .type          = ARM_CP_OVERRIDE | ARM_CP_ALIAS,  \
    .fieldoffset   = offsetof(CPUARMState, member),   \
    .readfn        = raw_read,                        \
    .writefn       = raw_write                        \
}

/*
 * A14 ordinary EL1 names keep addressing the normal bank while guarded
 * execution uses the explicit GL1 names above. Keeping both views separate is
 * essential to saving/returning exception state.
 */
static const ARMCPRegInfo t8101_normal_regs[] = {
    /*
     * Unlike A13, ordinary EL1 names keep referring to the normal bank in
     * GL1.
     */
    /* Normal EL1 thread/context pointer. */
    T8101_NORMAL_REG("T8101_TPIDR_EL1", 13, 0, 4, cp15.tpidr_el[1]),
    /* Normal EL1 exception vector base. */
    T8101_NORMAL_REG("T8101_VBAR_EL1",  12, 0, 0, cp15.vbar_el[1]),
    /* The established CPU bank index backing SPSR_EL1. */
    T8101_NORMAL_REG("T8101_SPSR_EL1",  4, 0, 0,  banked_spsr[BANK_SVC]),
    /* Normal EL1 exception return PC. */
    T8101_NORMAL_REG("T8101_ELR_EL1",   4, 0, 1,  elr_el[1]),
    /* Normal EL1 exception syndrome. */
    T8101_NORMAL_REG("T8101_ESR_EL1",   5, 2, 0,  cp15.esr_el[1]),
    /* Normal EL1 fault address. */
    T8101_NORMAL_REG("T8101_FAR_EL1",   6, 0, 0,  cp15.far_el[1]),
};

/*
 * The descriptor's opaque pointer selects one machine owned per-CPU word.
 * This is in readback state only. We prevent inferring from undocumented names.
 */
static uint64_t t8101_tuning_read(CPUARMState*        env,
                                  const ARMCPRegInfo* ri) {
    return *(uint64_t*)ri->opaque;
}

/*
 * Retain a firmware tuning write so later reads observe it, without
 * implementing undocumented hardware effects.
 */
static void t8101_tuning_write(CPUARMState*        env,
                               const ARMCPRegInfo* ri,
                               uint64_t            value) {
    *(uint64_t*)ri->opaque = value;
}

/*
 * The board binds each passive register to its own per-CPU word.
 * Clear that word whenever the CPU resets.
 */
static void t8101_tuning_reset(CPUARMState* env, const ARMCPRegInfo* ri) {
    t8101_tuning_write(env, ri, 0);
}

/*
 * Construct a named Op0=3/CRn=15 passive register. The board later clones
 * this immutable template and binds `opaque` to the selected CPU's backing
 * word.
 */
#define T8101_TUNING_REG(label, op1, cm, op) { \
    .name          = label,                    \
    .state         = ARM_CP_STATE_AA64,        \
    .apple_impldef = true,                     \
    .opc0          = 3,                        \
    .opc1          = op1,                      \
    .crn           = 15,                       \
    .crm           = cm,                       \
    .opc2          = op,                       \
    .access        = PL1_RW,                   \
    .readfn        = t8101_tuning_read,        \
    .writefn       = t8101_tuning_write,       \
    .raw_readfn    = t8101_tuning_read,        \
    .raw_writefn   = t8101_tuning_write,       \
    .resetfn       = t8101_tuning_reset        \
}

/*
 * The tuple suffixes preserve each observed (Op1,CRm,Op2) encoding so it can
 * be matched to an MSR/MRS trace. AMX context/tuning labels here describe
 * queried controls and not emulated AMX computation.
 */
static const ARMCPRegInfo t8101_tuning_regs[T8101_TUNING_COUNT] = {
    /* Passive latches for hardware tuning. Cache timing is not simulated. */
    T8101_TUNING_REG("T8101_S3_0_C15_C1_2",   0, 1, 2),
    T8101_TUNING_REG("T8101_S3_0_C15_C9_1",   0, 9, 1),
    T8101_TUNING_REG("T8101_S3_0_C15_C2_1",   0, 2, 1),
    T8101_TUNING_REG("T8101_S3_0_C15_C2_0",   0, 2, 0),
    T8101_TUNING_REG("T8101_AMX_CONTEXT_EL1", 4, 5, 0),
    T8101_TUNING_REG("T8101_S3_4_C15_C12_5",  4, 12, 5),
};

/*
 * Retain A11 startup writes to the EHID and ACC controls and to both
 * UPMECM event masks. Each register has independent per-CPU storage.
 * These latches provide readback only. They do not model cache timing,
 * drain behavior or performance event counting.
 */
static const ARMCPRegInfo t8015_tuning_regs[T8015_TUNING_COUNT] = {
    T8101_TUNING_REG("T8015_EHID11",        0, 11, 1),
    T8101_TUNING_REG("T8015_EHID5",         0, 5, 1),
    T8101_TUNING_REG("T8015_EHID0",         0, 0, 1),
    T8101_TUNING_REG("T8015_ACC_EBLK_OVRD", 5, 6, 1),
    T8101_TUNING_REG("T8015_UPMECM0_EL1",   7, 3, 4),
    T8101_TUNING_REG("T8015_UPMECM1_EL1",   7, 4, 4),
};

/*
 * A15 adds these queried control words on top of the A14 table. All entries,
 * including key labeled names, use the same explicit passive-latch callbacks.
 */
static const ARMCPRegInfo t8110_tuning_regs[T8110_TUNING_COUNT] = {
    T8101_TUNING_REG("T8110_S3_4_C15_C15_4", 4, 15, 4),
    T8101_TUNING_REG("T8110_PREDAKEY_LO",    4, 10, 0),
    T8101_TUNING_REG("T8110_PREDAKEY_HI",    4, 10, 1),
    T8101_TUNING_REG("T8110_PREDBKEY_LO",    4, 10, 2),
    T8101_TUNING_REG("T8110_PREDBKEY_HI",    4, 10, 3),
    T8101_TUNING_REG("T8110_EHID0",          0, 0, 1),
    T8101_TUNING_REG("T8110_S3_4_C15_C12_0", 4, 12, 0),
    T8101_TUNING_REG("T8110_SIQ_CFG_EL1",    4, 10, 4),
    T8101_TUNING_REG("T8110_S3_5_C15_C1_4",  5, 1, 4),
    T8101_TUNING_REG("T8110_S3_4_C15_C15_1", 4, 15, 1),
    T8101_TUNING_REG("T8110_S3_4_C15_C13_6", 4, 13, 6),
    T8101_TUNING_REG("T8110_S3_4_C15_C13_7", 4, 13, 7),
    T8101_TUNING_REG("T8110_S3_6_C15_C0_4",  6, 0, 4),
    T8101_TUNING_REG("T8110_S3_6_C15_C0_5",  6, 0, 5),
    /*
     * JCTL differs from the common template by permitting EL0 reads/writes;
     * it still uses its own passive per-CPU backing word.
     */
    {.name          = "T8110_JCTL_EL0",
     .state         = ARM_CP_STATE_AA64,
     .apple_impldef = true,
     .opc0          = 3,
     .opc1          = 4,
     .crn           = 15,
     .crm           = 15,
     .opc2          = 6,
     .access        = PL0_RW,
     .readfn        = t8101_tuning_read,
     .writefn       = t8101_tuning_write,
     .raw_readfn    = t8101_tuning_read,
     .raw_writefn   = t8101_tuning_write,
     .resetfn       = t8101_tuning_reset},
};

/*
 * 4 additional A16 encodings which are the only extra passive words
 * selected by the A16 profile.
 */
static const ARMCPRegInfo t8120_tuning_regs[T8120_TUNING_COUNT] = {
    T8101_TUNING_REG("T8120_S3_0_C15_C12_0", 0, 12, 0),
    T8101_TUNING_REG("T8120_S3_4_C15_C12_1", 4, 12, 1),
    T8101_TUNING_REG("T8120_S3_1_C15_C1_5",  1, 1, 5),
    T8101_TUNING_REG("T8120_S3_4_C15_C14_6", 4, 14, 6),
};

/*
 * Install generation specific CPU registers after the reusable CPU exists.
 * Clone each passive template before setting opaque so storage is per CPU.
 */
static void iphone_register_cpu_state(IPhoneMachineState* s,
                                      ARMCPU*             arm,
                                      unsigned            index) {
    /*
     * These latches belong to A11 only. Later profiles keep their existing
     * register definitions.
     */
    if (s->soc->generation == IPHONE_A11) {
        for (int r = 0; r < T8015_TUNING_COUNT; ++r) {
            ARMCPRegInfo regs[] = {t8015_tuning_regs[r]};
            regs[0].opaque      = &s->a11_tuning[index][r];
            define_arm_cp_regs(arm, regs);
        }
    }
    /*
     * A11 and XS use APRR instead of exposing later generation guarded bank
     * encodings.
     */
    if (s->soc->generation <= IPHONE_A12)
        define_arm_cp_regs(arm, iphone_aprr_regs);
    if (s->soc->generation >= IPHONE_A14) {
        define_arm_cp_regs(arm, t8101_status_regs);
        define_arm_cp_regs(arm, t8101_permission_regs);
        define_arm_cp_regs(arm, t8101_guarded_regs);
        define_arm_cp_regs(arm, t8101_normal_regs);
        for (int r = 0; r < T8101_TUNING_COUNT; ++r) {
            ARMCPRegInfo regs[] = {t8101_tuning_regs[r]};
            regs[0].opaque      = &s->a14_tuning[index][r];
            define_arm_cp_regs(arm, regs);
        }
    }
    if (s->soc->generation >= IPHONE_A15) {
        for (int r = 0; r < T8110_TUNING_COUNT; ++r) {
            ARMCPRegInfo regs[] = {t8110_tuning_regs[r]};
            regs[0].opaque      = &s->a15_tuning[index][r];
            define_arm_cp_regs(arm, regs);
        }
    }
    if (s->soc->generation >= IPHONE_A16) {
        for (int r = 0; r < T8120_TUNING_COUNT; ++r) {
            ARMCPRegInfo regs[] = {t8120_tuning_regs[r]};
            regs[0].opaque      = &s->a16_tuning[index][r];
            define_arm_cp_regs(arm, regs);
        }
    }
}

/*
 * Build CPUs/clusters from the matched firmware tree and remove nodes above
 * the requested CPU count. Preserve the backend's established
 * cluster/interrupt setup while only applying this profile's identity and
 * register differences.
 */
void iphone_init_cpus(IPhoneMachineState* s, MachineState* machine) {
    AppleDTNode* cpus;
    AppleDTNode* node;
    GList*       iter;
    GList*       next;

    unsigned index = 0;

    cpus = iphone_dt_node(s->tree, "cpus");
    /* Create named QOM cluster children before attaching their CPU objects. */
    for (int i = 0; i < A13_MAX_CLUSTER; ++i) {
        g_autofree char* name = g_strdup_printf("cluster%d", i);
        object_initialize_child(OBJECT(s),
                                name,
                                &s->clusters[i],
                                TYPE_APPLE_A13_CLUSTER);
        qdev_prop_set_uint32(DEVICE(&s->clusters[i]), "cluster-id", i);
    }
    /*
     * The child order supplies our stable per-CPU storage index. Save next
     * before pruning a node so iteration never follows a freed list link.
     */
    for (iter = cpus->children; iter; iter = next, ++index) {
        next = iter->next;
        node = iter->data;
        /*
         * The guest tree must describe only the CPUs actually instantiated by
         * -smp.
         */
        if (index >= machine->smp.cpus) {
            apple_dt_del_node(cpus, node);
            continue;
        }
        /*
         * Reuse the existing DT driven CPU constructor, which supplies the
         * firmware's cluster/core identity.
         */
        AppleA13State* cpu = apple_a13_from_node(node);
        ARMCPU*        arm = &cpu->parent_obj;
        /*
         * A13 keeps its backend provided MIDR while other profiles override
         * the part.
         */
        if (s->soc->generation != IPHONE_A13) {
            /*
             * Replace only MIDR.PartNum bits 15:4; retain implementation,
             * architecture and revision from the reused backend.
             */
            uint32_t part =
                cpu->cluster_id == 0 ? s->soc->efficiency_part
                                     : s->soc->performance_part;
            /*
             * The explicit P/E marker supplies the A11 identity which keeps
             * MIDR selection tied to the supplied CPU node rather than
             * assuming a meaning for cluster numbering.
             */
            if (s->soc->generation == IPHONE_A11) {
                part = apple_dt_get_prop_u16(node, "cluster-type",
                                             &error_fatal) == 'P'
                           ? s->soc->performance_part
                           : s->soc->efficiency_part;
            }
            arm->midr = (arm->midr & ~0xfff0) | (part << 4);
        }
        /*
         * Select the earlier APRR permission model and remove the inherited
         * GXF feature for the A11 and XS boot paths.
         */
        if (s->soc->generation <= IPHONE_A12) {
            set_feature(&arm->env,   ARM_FEATURE_APRR);
            unset_feature(&arm->env, ARM_FEATURE_GXF);
        }
        /*
         * Attach each CPU to its cluster before realization, matching the
         * backend's device ownership/topology model.
         */
        object_property_add_child(OBJECT(&s->clusters[cpu->cluster_id]),
                                  DEVICE(cpu)->id, OBJECT(cpu));
        qdev_realize(DEVICE(cpu), NULL, &error_fatal);
        /* Enable private TB lookup hints before the sole TCG vCPU starts. */
        if (machine->smp.cpus == 1 && tcg_enabled())
            tcg_enable_phys_tb_cache(CPU(cpu));
        /*
         * Reuse the CPU's existing FIQ combiner and add its physical timer
         * output there, rather than routing the scheduler's timer through the
         * normal AIC IRQ path.
         */
        DeviceState* fiq = DEVICE(object_resolve_path_component(OBJECT(cpu),
                                                                "fiq-or"));
        qdev_connect_gpio_out(DEVICE(cpu),
                              GTIMER_PHYS,
                              qdev_get_gpio_in(fiq, 2));
        iphone_register_cpu_state(s, arm, index);
        s->cpus[index] = cpu;
    }
    /* Realize clusters after their selected CPU children have been attached. */
    for (int i = 0; i < A13_MAX_CLUSTER; ++i)
        qdev_realize(DEVICE(&s->clusters[i]), NULL, &error_fatal);
}
