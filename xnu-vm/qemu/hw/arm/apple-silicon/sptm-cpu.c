/* Apple monitor registers for Inferno's GXF CPU.
 *
 * Implements Apple specific CPU registers accessed by SPTM, including guarded
 * execution, permission controls, timers, DRAM metadata and protected memory
 * ranges. Handles register reads, writes and resets.
 *
 * Encodings: Published Apple register descriptions and observations on
 * iOS 17/18 firmware.
 *
 * This model supplies state, not hardware attestation or physical lockdown.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

 /*
 * QEMU configuration, platform and standard library declarations.
 */
#include "qemu/osdep.h"
/* Explicit TLB invalidation after permission register changes.      */
#include "exec/cputlb.h"
/* ARM boot/timer interfaces and timer output numbers.               */
#include "hw/arm/boot.h"
/* ARM register descriptors, instruction encodings and access masks. */
#include "target/arm/cpregs.h"
/* Canonical CPU timer, guarded state and execution flag helpers.    */
#include "target/arm/internals.h"
/* SPTM register view initialization and boot bound setters.         */
#include "sptm-cpu.h"

/*
 * Each encoding selects a register view. Most CRn=15 encodings default to
 * passive latches. Named views can instead use CPU state or compute a value on
 * demand.
 */
typedef enum RegisterKind {
    /* Retain an opaque control value without causing hardware side effects. */
    LATCH,
    /* Latch whose guest writes clear the low 12 address bits.              */
    CTXR_UPPER_BOUND,
    /* Derived architectural virtual time. It is not stored state.          */
    LOCAL_VIRTUAL_COUNTER,
    /* SP_EL0 view, including the guarded SP0 bank when selected.           */
    NORMAL_SP0,
    /* Normal thread/context pointer bank for the resolved EL.              */
    NORMAL_TPIDR,
    /* Normal exception vector base for the resolved EL.                    */
    NORMAL_VBAR,
    NORMAL_SPSR,           /* Normal saved program status bank.             */
    NORMAL_ESR,            /* Normal exception syndrome.                    */
    NORMAL_ELR,            /* Normal exception return address.              */
    NORMAL_FAR,            /* Normal fault address.                         */
    /* Guarded stack pointer bank, with active SP synchronization below.    */
    GUARDED_SP,
    GUARDED_TPIDR,         /* Guarded thread/context pointer bank.          */
    GUARDED_VBAR,          /* Guarded exception vector base.                */
    GUARDED_SPSR,          /* Guarded saved program status.                 */
    GUARDED_ESR,           /* Guarded exception syndrome.                   */
    GUARDED_ELR,           /* Guarded exception return address.             */
    GUARDED_FAR,           /* Guarded fault address.                        */
    /* Additional saved guarded state value held by the GXF backend.        */
    AUXILIARY_STATE,
    /* Configuration consumed by guarded execution handling.                */
    GXF_CONFIG,
    GXF_ENTRY,             /* Guarded entry target used by the CPU backend. */
    GXF_ABORT,             /* Guarded abort entry target.                   */
    /* Derived guarded mode indicator. Writes have no effect.               */
    CURRENT_G,
    /* Permission override control with translation cache side effects.     */
    SPRR_CONFIG,
    /* Permission table value with translation cache side effects.          */
    SPRR_PERMISSION,
} RegisterKind;

typedef struct RegisterSlot {
    RegisterKind kind;      /* Selects storage and any access side effects. */
    unsigned     el;        /* Default normal EL or guarded bank number.    */
    /* Redirect to EL2 only at EL2 with effective HCR.E2H set.              */
    bool         vhe_alias;
    /* Stable backing address for opaque/bounds views.                      */
    uint64_t*    latch;
} RegisterSlot;

struct SptmCpu {
    /* Op1[2:0], CRm[3:0], Op2[2:0] for the CRn=15 space.                   */
    uint64_t     private[8][16][8];
    /* Separate CRn=11 controls indexed by CRm and Op2.                     */
    uint64_t     ctxr[16][8];
    /*
     * Fixed pool that keeps callback opaque pointers stable across later
     * installs.
     */
    RegisterSlot slots[1200];
    /* Next free descriptor, checked before every installation.             */
    unsigned     count;
};

/*
 * Resolve VHE aliases at access time, because HCR.E2H can change after
 * registration. Explicit EL12 views keep alias=false so they continue to
 * address the guest EL1 bank.
 */
static unsigned slot_el(CPUARMState* env, RegisterSlot* slot) {
    /*
     * The alias applies only while executing at EL2 as a VHE host.
     * Other accesses retain the descriptor's declared bank.
     */
    if (slot->vhe_alias          &&
        arm_current_el(env) == 2 &&
        (arm_hcr_el2_eff(env) & HCR_E2H))
            return 2;

    return slot->el;
}

/*
 * Return the canonical CPU field for a stored view. Shared storage ensures an
 * exception, an architectural MRS/MSR and an Apple alias that all observe the
 * same register value.
 */
static uint64_t* slot_storage(CPUARMState* env, RegisterSlot* slot) {
    unsigned el = slot_el(env, slot);
    /*
     * SP_EL0 is special: it follows guarded SP0 selection, whereas the
     * ordinary ELx exception state names below retain the normal bank.
     */
    bool guarded = arm_is_guarded(env);

    /* Except for SP_EL0, normal exception registers use the normal bank.
     * The explicit GLx encodings select guarded registers. */
    switch (slot->kind) {
    case LATCH:
    case CTXR_UPPER_BOUND:
        return slot->latch;
    /*
     * Reads of the active SP0 use xregs[31]. Writes update to this saved
     * bank as well as xregs[31] when SP0 is active.
     */
    case NORMAL_SP0:
        return guarded ? &env->gxf.sp0_guarded : &env->sp_el[0];
    case NORMAL_TPIDR:
        return &env->cp15.tpidr_el[el];
    case NORMAL_VBAR:
        return &env->cp15.vbar_el[el];
    /*
     * The CPU uses its established bank index helper rather than indexing
     * saved PSTATE directly by EL.
     */
    case NORMAL_SPSR:
        return &env->banked_spsr[aarch64_banked_spsr_index(el)];
    case NORMAL_ESR:
        return &env->cp15.esr_el[el];
    case NORMAL_ELR:
        return &env->elr_el[el];
    case NORMAL_FAR:
        return &env->cp15.far_el[el];
    /*
     * Explicit GL encodings address the existing guarded banks even when a
     * normal bank name is referred elsewhere.
     */
    case GUARDED_SP:
        return &env->gxf.sp_gl[el];
    case GUARDED_TPIDR:
        return &env->gxf.tpidr_gl[el];
    case GUARDED_VBAR:
        return &env->gxf.vbar_gl[el];
    case GUARDED_SPSR:
        return &env->gxf.spsr_gl[el];
    case GUARDED_ESR:
        return &env->gxf.esr_gl[el];
    case GUARDED_ELR:
        return &env->gxf.elr_gl[el];
    case GUARDED_FAR:
        return &env->gxf.far_gl[el];
    case AUXILIARY_STATE:
        return &env->gxf.aspsr_gl[el];
    /*
     * These values feed the existing GXF entry/abort machinery, so independent
     * latches would diverge from actual exception handling.
     */
    case GXF_CONFIG:
        return &env->gxf.gxf_config_el[el];
    case GXF_ENTRY:
        return &env->gxf.gxf_enter_el[el];
    case GXF_ABORT:
        return &env->gxf.gxf_abort_el[el];
    /*
     * Reuse the permission fields consulted by the MMU. Write side
     * invalidation is performed by register_write().
     */
    case SPRR_CONFIG:
        return &env->sprr.sprr_config_el[el];
    case SPRR_PERMISSION:
        return &env->sprr.sprr_el_br_el1[el][el ? 1 : 0];
    /*
     * CURRENT_G and the virtual counter have no storage address and are
     * handled before reaching this switch. Any other missing kind is an
     * internal registration error.
     */
    default:
        g_assert_not_reached();
    }
}

/*
 * QEMU executes with the currently selected stack in xregs[31]. Reading only
 * a saved bank would miss ordinary SP arithmetic. Writing only the bank would
 * leave execution using a stale stack.
 */
static bool slot_is_active_sp(CPUARMState* env, RegisterSlot* slot) {
    /*
     * PSTATE.SP=0 selects SP0.
     * A guarded SPx is active only for guarded execution at that same
     * resolved EL with PSTATE.SP=1.
     */
    return (slot->kind == NORMAL_SP0 &&
            !(env->pstate & PSTATE_SP)) ||
           (slot->kind == GUARDED_SP                  &&
            arm_is_guarded(env)                       &&
            arm_current_el(env) == slot_el(env, slot) &&
            (env->pstate & PSTATE_SP));
}

/*
 * One callback dispatches named register semantics.
 * ri->opaque points into the persistent slot pool, so no
 * register name parsing or temporary allocation is needed on an MRS.
 */
static uint64_t register_read(CPUARMState* env, const ARMCPRegInfo* ri) {
    RegisterSlot* slot = ri->opaque;

    /* Report the CPU's current guarded mode instead of a writable cached
     * approximation.
     */
    if (slot->kind == CURRENT_G)
        return arm_is_guarded(env);
    /*
     * Use the architectural counter minus its effective virtual timer offset,
     * including the backend's VHE handling.
     */
    if (slot->kind == LOCAL_VIRTUAL_COUNTER)
        return gt_get_countervalue(env) -
               gt_direct_access_timer_offset(env, GTIMER_VIRT);
    /* The live stack register is authoritative while this view is selected. */
    if (slot_is_active_sp(env, slot))
        return env->xregs[31];

    return *slot_storage(env, slot);
}

/*
 * Keep storage updates and architectural side effects together.
 * Most opaque  controls are readback latches.
 * Stack and permission views must also update live CPU execution state.
 */
static void register_write(CPUARMState*        env,
                           const ARMCPRegInfo* ri,
                           uint64_t            value) {
    RegisterSlot* slot = ri->opaque;

    /* The guarded mode indicator cannot switch privilege state through
     * an MSR.
     */
    if (slot->kind == CURRENT_G)
        return;
    if (slot->kind == CTXR_UPPER_BOUND)
        /* The register exposes the base of the last 4 KiB block. */
        value &= ~0xfffULL;
    /* Store through the resolved view so alternate encodings immediately see
     * the same value.
     */
    *slot_storage(env, slot) = value;
    /* Synchronize the running stack as well as its saved bank. */
    if (slot_is_active_sp(env, slot))
        env->xregs[31] = value;
    /*
     * A permission change invalidates cached translations and derived
     * translation flags. Otherwise an old TLB entry could keep enforcing the
     * previous permissions.
     */
    if (slot->kind == SPRR_CONFIG || slot->kind == SPRR_PERMISSION) {
        tlb_flush(env_cpu(env));
        arm_rebuild_hflags(env);
    }
}

/*
 * Reset only module owned latches. The normal and guarded CPU banks have
 * their own reset implementation. Resetting every alias would duplicate or
 * conflict with that work.
 */
static void register_reset(CPUARMState* env, const ARMCPRegInfo* ri) {
    RegisterSlot* slot = ri->opaque;
    if (slot->kind == LATCH || slot->kind == CTXR_UPPER_BOUND)
        *slot->latch = ri->resetvalue;
}

/*
 * Create an AArch64 system register descriptor for one encoding.
 * The CPU copies the descriptor/name, while its opaque pointer deliberately
 * refers to a stable module owned slot.
 */
static RegisterSlot* install(SptmCpu*     s,
                             ARMCPU*      cpu,
                             const char*  name,
                             unsigned     op1,
                             unsigned     crn,
                             unsigned     crm,
                             unsigned     op2,
                             RegisterKind kind,
                             unsigned     el,
                             bool         alias,
                             uint64_t     initial) {
    RegisterSlot* slot;
    ARMCPRegInfo  reg = {
        /* Diagnostic/GDB label copied during registration.                  */
        .name          = name,
        .state         = ARM_CP_STATE_AA64,
        /* Use the declared access mask for Apple Op1 encodings.             */
        .apple_impldef = true,
        .opc0          = 3,    /* All views here use Op0=3.                  */
        /* Three-bit Op1 part of the instruction encoding.                   */
        .opc1          = op1,
        /* Four-bit CRn selects the architectural/private register class.    */
        .crn           = crn,
        .crm           = crm,  /* Four-bit CRm part of the encoding.         */
        /* Three-bit Op2 selects the final register within that class.       */
        .opc2          = op2,
        /* Only the named userspace permission view is writable from EL0.    */
        .access        = kind == SPRR_PERMISSION && el == 0 ? PL0_RW : PL1_RW,
        /* Later precise views deliberately replace earlier generic latches. */
        .type          = ARM_CP_OVERRIDE,
        /* Guest MRS access uses the same view logic as raw reads.           */
        .readfn        = register_read,
        /* Guest MSR access performs stack/permission side effects.          */
        .writefn       = register_write,
        /* Debugger/migration raw access shares the backing state.           */
        .raw_readfn    = register_read,
        /* Raw writes must preserve the same side effect invariants.         */
        .raw_writefn   = register_write,
        /* Owned latches reset here. Canonical CPU banks reset elsewhere.    */
        .resetfn       = register_reset,
        /* Initial readback value for module owned latches.                  */
        .resetvalue    = initial,
    };

    /*
     * Fail before exhausting the descriptor pool as reallocating it would
     * invalidate every previously registered opaque pointer.
     */
    g_assert(s->count < ARRAY_SIZE(s->slots));
    /* Reserve a distinct descriptor even when a precise view replaces a
     * previous encoding. */
    slot  = &s->slots[s->count++];
    *slot = (RegisterSlot) {
        .kind      = kind,
        .el        = el,
        .vhe_alias = alias
    };
    /*
     * Counter reads are time dependent I/O operations and cannot be
     * serialized as a raw register snapshot. Marking them NO_RAW excludes
     * them from ordinary migration register lists.
     */
    if (kind == LOCAL_VIRTUAL_COUNTER) {
        reg.access = PL0_R;
        reg.type  |= ARM_CP_IO | ARM_CP_NO_RAW;
    }
    if (kind == LATCH || kind == CTXR_UPPER_BOUND) {
        /* CRn=11 bounds/control space is independent of the broad
         * CRn=15 passive register array. */
        slot->latch  = crn == 11 ? &s->ctxr[crm][op2]
                                 : &s->private[op1][crm][op2];
        *slot->latch = initial;
    }
    /*
     * Register only after the persistent slot is fully initialized as callback
     * accesses can then safely follow ri->opaque.
     */
    define_one_arm_cp_reg_with_opaque(cpu, &reg, slot);
    return slot;
}

/*
 * The common Apple shorthand fixes Op0=3 and CRn=15.
 * Arguments supply Op1, CRm and Op2 plus the storage/EL interpretation as
 * ordinary architecture encodings are installed explicitly.
 */
#define APPLE(name, op1, crm, op2, kind, el, alias) \
    install(s, cpu, name, op1, 15, crm, op2, kind, el, alias, 0)

/* Apple timer encodings address the existing ARM timer state. This keeps
 * their IRQ, compare and expiry calculations on the same clock as CNTVCT. */
static void install_timer_alias(ARMCPU*     cpu,
                                const char* name,
                                unsigned    op1,
                                unsigned    crm,
                                unsigned    op2,
                                unsigned    arm_op1,
                                unsigned    arm_crm,
                                unsigned    arm_op2) {
    /*
     * Find the existing architectural timer descriptor using its full encoded
     * key, rather than manufacturing new compare/control state.
     */
    uint32_t key = ENCODE_AA64_CP_REG(3, arm_op1, 14, arm_crm, arm_op2);
    const ARMCPRegInfo* target = g_hash_table_lookup(cpu->cp_regs,
                                                     GUINT_TO_POINTER(key));

    /*
     * An alias is only valid when the CPU model already implements the
     * architectural timer it redirects to.
     */
    g_assert(target);
    /*
     * Reuse the timer callbacks and storage. Give the alias its own name,
     * encoding and access mask, and leave reset and migration to the original
     * descriptor.
     */
    ARMCPRegInfo alias  = *target;
    alias.apple_impldef = true;
    alias.name          = name;
    alias.opc1          = op1;
    alias.crn           = 15;
    alias.crm           = crm;
    alias.opc2          = op2;
    /*
     * Restrict the copied permissions for the redirect view and never grant an
     * access that the underlying timer descriptor forbids.
     */
    alias.access &= op1 == 1 ? PL1_RW : PL0_RW;
    /*
     * Mark it as a second name for the existing state so migration does not
     * serialize the timer twice.
     */
    alias.type |= ARM_CP_OVERRIDE | ARM_CP_ALIAS;
    /*
     * The underlying architectural descriptor already resets this timer.
     * The alias must not reset it again.
     */
    alias.resetfn = arm_cp_reset_ignore;
    define_one_arm_cp_reg(cpu, &alias);
}

/*
 * The observed A18 and later CPU timer names map to existing physical/virtual
 * timer control, value and compare registers.
 * Tuples are Apple (Op1,CRm,Op2) followed by the architectural (Op1,CRm,Op2).
 * CRn is 15 for Apple and 14 for ARM.
 */
static void install_a18_timers(SptmCpu* s, ARMCPU* cpu) {
    static const struct {
        const char* name;
        unsigned    op1, crm, op2;
        unsigned    arm_op1, arm_crm, arm_op2;
    } timers[] = {
        { "REDIR_ACNTV_CTL_EL0",  1,  0, 5, 3, 3, 1 },
        { "REDIR_ACNTP_CTL_EL0",  1, 13, 4, 3, 2, 1 },
        { "REDIR_ACNTV_TVAL_EL0", 1, 15, 4, 3, 3, 0 },
        { "ACNTV_CTL_EL02",       4,  2, 7, 5, 3, 1 },
        { "ACNTV_CVAL_EL02",      4,  4, 4, 5, 3, 2 },
        { "ACNTP_CTL_EL02",       4,  4, 3, 5, 2, 1 },
        { "ACNTP_CVAL_EL02",      4,  4, 1, 5, 2, 2 },
    };

    /*
     * The two local counter spellings are derived reads and the remaining
     * names reuse complete architectural timer descriptors.
     */
    APPLE("REDIR_LCL_ACNTVCTSS_EL0", 4, 10, 6, LOCAL_VIRTUAL_COUNTER, 0, false);
    APPLE("REDIR_LCL_ACNTVCT_EL0",   4, 11, 7, LOCAL_VIRTUAL_COUNTER, 0, false);
    for (unsigned i = 0; i < ARRAY_SIZE(timers); ++i)
        install_timer_alias(cpu,
                            timers[i].name,
                            timers[i].op1,
                            timers[i].crm,
                            timers[i].op2,
                            timers[i].arm_op1,
                            timers[i].arm_crm,
                            timers[i].arm_op2);
}

/*
 * Name and install a register in the separate S3_0_C11 control space.
 * The generated label is temporary and the register installation copies it.
 */
static RegisterSlot* install_ctxr(SptmCpu*     s,
                                  ARMCPU*      cpu,
                                  unsigned     crm,
                                  unsigned     op2,
                                  RegisterKind kind,
                                  uint64_t     initial) {
    g_autofree char* name = g_strdup_printf("A18_C11_C%u_%u", crm, op2);

    return install(s, cpu, name, 0, 11, crm, op2, kind, 0, false, initial);
}

/*
 * Install the monitor's paired range views and boot attribute readbacks.
 * Both names of a range must reference the same latch so maintaining
 * independent copies would make monitor writes disagree with kernel reads.
 */
static void install_a18_ctxr(SptmCpu* s, ARMCPU* cpu) {
    static const struct {
        unsigned crm, op2;
        unsigned alias_crm, alias_op2;
        /*
         * Each row identifies one (CRm,Op2) lower/upper pair and the second
         * encoding that views that same pair.
         */
    } bounds[] = {
        { 0, 0, 6, 6 },
        { 0, 2, 7, 0 },
        { 2, 2, 7, 2 },
        { 2, 4, 7, 4 },
        { 2, 6, 7, 6 },
        { 3, 0, 8, 0 },
    };
    /*
     * These are the observed boot-time attribute words for the pinned monitors.
     * Their opaque bit patterns are retained as read/write state. This model
     * does not claim undocumented per-bit hardware semantics.
     */
    static const uint64_t attributes[] = {
        0x8000000000000001ULL,
        0x8000000000000001ULL,
        0xc000000000aa019aULL,
        0xc0000000009a02aaULL,
        0xc000000000aa026aULL,
        0xc000000000aa02a9ULL,
    };

    /* XNU reads the CPU local const range separately from monitor bounds. */
    install_ctxr(s, cpu, 1, 2, LATCH, 0);
    install_ctxr(s, cpu, 1, 3, LATCH, 0);
    for (unsigned i = 0; i < ARRAY_SIZE(bounds); ++i) {
        /* Part zero is the lower bound and part one is the upper bound with
         * 4 KiB write alignment.
         */
        for (unsigned part = 0; part < 2; ++part) {
            RegisterKind  kind  = part ? CTXR_UPPER_BOUND : LATCH;
            RegisterSlot* bound =
                install_ctxr(s,
                             cpu,
                             bounds[i].crm,
                             bounds[i].op2 + part,
                             kind,
                             0);
            RegisterSlot* view  =
                install_ctxr(s,
                             cpu,
                             bounds[i].alias_crm,
                             bounds[i].alias_op2 + part,
                             kind,
                             0);
            /*
             * Share the backing word itself, not just its initial value, so
             * future writes through either name remain coherent.
             */
            view->latch = bound->latch;
        }
    }
    for (unsigned i = 0; i < ARRAY_SIZE(attributes); ++i)
        install_ctxr(s, cpu, 8, i + 2, LATCH, attributes[i]);
    /* Local controls start unlocked and are independent of the attributes. */
    for (unsigned op2 = 4; op2 <= 5; ++op2)
        install_ctxr(s, cpu, 1, op2, LATCH, 0);
    for (unsigned op2 = 2; op2 <= 5; ++op2)
        install_ctxr(s, cpu, 5, op2, LATCH, 0);
}

/*
 * Build the complete register surface for one monitor CPU. Install broad
 * passive CRn=15 coverage first, then replace known encodings with real
 * CPU backed behavior. The returned allocation remains alive while any
 * registered callback can execute.
 */
SptmCpu* sptm_cpu_init(ARMCPU* cpu, unsigned sptm_version) {
    SptmCpu* s = g_new0(SptmCpu, 1);
    /*
     * Firmware generation selects register interfaces and it does not change
     * the layout of an existing slot after registration.
     */
    bool a18 = sptm_version >= 18;

    /*
     * Default unknown CRn=15 encodings to passive latches. Later registrations
     * supply the named views, including overrides for selected architectural
     * registers.
     */
    for (unsigned op1 = 0; op1 < 8; ++op1) {
        for (unsigned crm = 0; crm < 16; ++crm) {
            for (unsigned op2 = 0; op2 < 8; ++op2) {
                /*
                 * Enumerate the bounded Op1/CRm/Op2 space.
                 * The diagnostic name preserves the complete encoding so an
                 * unknown latch can be traced without guessing its
                 * hardware purpose.
                 */
                g_autofree char* name    =
                    g_strdup_printf("SPTM_S3_%u_C15_C%u_%u", op1, crm, op2);
                uint64_t         initial = 0;
                /* Preserve the CPU model's register handlers for version 27
                 * onward.
                 */

                /*
                 * Skip the four encodings used by the CPU model for pointer
                 * authentication. Registering them again here would give
                 * them the same passive storage as the rest of the table.
                 */
                if (sptm_version >= 27 && op1 == 4 &&
                    ((crm  == 1 && op2  < 2) ||
                     (crm  == 0 && (op2 == 4 || op2 == 6))))
                    continue;
                /*
                 * Seed only the observed readiness controls. These constants
                 * report the modeled boot state. They are not pointer
                 * authentication key material.
                 */
                if (op1    == 6                              &&
                    ((crm  == 12 && (op2 == 3 || op2  == 4)) ||
                     (crm  == 14 && op2  == 7)))
                    initial = 0xff; /* Pointer authentication key readiness. */
                /*
                 * The pinned XNU AMX initialization queries a minimum layout
                 * identifier. This latch supplies its expected value without
                 * simulating AMX data operations.
                 */
                if (op1 == 6 && crm == 2 && op2 == 7)
                    initial = 1; /* Minimum AMX context layout used by XNU. */
                /*
                 * Known monitor range attribute controls need their boot
                 * values before any guest writes them.
                 */
                if (a18          &&  op1 == 4                 &&
                    ((crm  == 2  && (op2 == 2 || op2 == 5))   ||
                     (crm  == 11 && (op2 == 4 || op2 == 5))))
                    /* Monitor boot range attributes. */
                    initial = 0x8000000000000001ULL;
                install(s, cpu, name, op1, 15, crm, op2,
                        LATCH, 0, false, initial);
            }
        }
    }
    /*
     * For version 18 and later, add timer aliases in CRn=15 and install
     * the separate CRn=11 range and control registers.
     */
    if (a18) {
        install_a18_timers(s, cpu);
        install_a18_ctxr(s,   cpu);
    }
    /*
     * Later monitors obtain their DRAM metadata base from this CRn=11 latch,
     * populated by the board after CPU reset.
     */
    if (sptm_version >= 26)
        install_ctxr(s, cpu, 9, 0, LATCH, 0);
    /* The iOS 27 dispatcher introduces five additional CPU local readback
     * controls in CRm=13. */
    if (sptm_version >= 27) {
        /* Opaque CPU local controls used by the iOS 27 dispatcher. */
        for (unsigned op2 = 0; op2 < 5; ++op2)
            install_ctxr(s, cpu, 13, op2, LATCH, 0);
    }
    /*
     * Create normal exception state views at both EL1 and EL2. Op1=0/4 selects
     * those architectural banks. EL1 views are eligible for VHE redirection.
     */
    for (unsigned el = 1; el <= 2; ++el) {
        unsigned op1 = el == 1 ? 0 : 4;
        static const struct {
            const char*  name;
            unsigned     crn, crm, op2;
            RegisterKind kind;
        } standard[] = {
            { "TPIDR", 13, 0, 4, NORMAL_TPIDR },
            { "VBAR",  12, 0, 0, NORMAL_VBAR  },
            { "SPSR",   4, 0, 0, NORMAL_SPSR  },
            { "ELR",    4, 0, 1, NORMAL_ELR   },
            { "ESR",    5, 2, 0, NORMAL_ESR   },
            { "FAR",    6, 0, 0, NORMAL_FAR   },
        };
        for (unsigned i = 0; i < ARRAY_SIZE(standard); ++i) {
            g_autofree char* name =
                g_strdup_printf("%s_EL%u", standard[i].name, el);
            /* TPIDR_EL2 uses Op2=2, unlike TPIDR_EL1's Op2=4, other rows keep
             * the table's Op2.
             */
            unsigned option =
                standard[i].kind == NORMAL_TPIDR && el == 2 ? 2
                                                            : standard[i].op2;
            install(s,
                    cpu,
                    name,
                    op1,
                    standard[i].crn,
                    standard[i].crm,
                    option,
                    standard[i].kind,
                    el,
                    el == 1,
                    0);
        }
    }
    /*
     * EL12 names always address normal EL1 state, even while the host
     * executes at EL2 with E2H set. Pass alias=false to prevent dynamic
     * host bank redirection.
     */
    static const struct {
        const char*  name;
        unsigned     crn, crm, op2;
        RegisterKind kind;
    } el12[] = {
        { "SPSR_EL12",  4, 0, 0, NORMAL_SPSR },
        { "ELR_EL12",   4, 0, 1, NORMAL_ELR },
        { "ESR_EL12",   5, 2, 0, NORMAL_ESR },
        { "FAR_EL12",   6, 0, 0, NORMAL_FAR },
        { "VBAR_EL12", 12, 0, 0, NORMAL_VBAR },
    };

    for (unsigned i = 0; i < ARRAY_SIZE(el12); ++i)
        install(s,
                cpu,
                el12[i].name,
                5,
                el12[i].crn,
                el12[i].crm,
                el12[i].op2,
                el12[i].kind,
                1,
                false,
                0);
    /*
     * SP_EL0 needs the special live stack synchronization above rather than a
     * blind field offset alias.
     */
    install(s, cpu, "SP_EL0", 0, 4, 1, 0, NORMAL_SP0, 0, false, 0);
    /* Op2 selects the same register in each guarded exception bank. */
    static const struct {
        const char*  name;
        RegisterKind kind;
    } guarded[] = {
        [0] = { "SP",    GUARDED_SP      },
        [1] = { "TPIDR", GUARDED_TPIDR   },
        [2] = { "VBAR",  GUARDED_VBAR    },
        [3] = { "SPSR",  GUARDED_SPSR    },
        [4] = { "ASPSR", AUXILIARY_STATE },
        [5] = { "ESR",   GUARDED_ESR     },
        [6] = { "ELR",   GUARDED_ELR     },
        [7] = { "FAR",   GUARDED_FAR     },
    };

    /* CRm 9 selects GL1, 10 its VHE sensitive view, and 11 GL2. */
    for (unsigned crm = 9; crm <= 11; ++crm) {
        unsigned el = crm == 11 ? 2 : 1;

        for (unsigned op2 = 0; op2 < ARRAY_SIZE(guarded); ++op2) {
            g_autofree char* name =
                g_strdup_printf("%s_GL%u_%u", guarded[op2].name, el, crm);
            APPLE(name, 6, crm, op2, guarded[op2].kind, el, crm == 10);
        }
    }
    /*
     * Install the remaining named GXF/SPRR interfaces after passive coverage
     * so their callbacks reach actual guarded entry and MMU state.
     */
    APPLE("CURRENTG",         6,  8, 0, CURRENT_G,       0, false);
    APPLE("GXF_CONFIG_EL1",   6,  1, 2, GXF_CONFIG,      1, true);
    APPLE("GXF_CONFIG_EL2",   6,  1, 4, GXF_CONFIG,      2, false);
    APPLE("GXF_ENTRY_EL1",    6,  8, 1, GXF_ENTRY,       1, true);
    APPLE("GXF_PABENTRY_EL1", 6,  8, 2, GXF_ABORT,       1, true);
    APPLE("GXF_ENTRY_EL2",    6, 12, 0, GXF_ENTRY,       2, false);
    APPLE("GXF_PABENTRY_EL2", 6, 12, 1, GXF_ABORT,       2, false);
    APPLE("ASPSR_EL1",        6,  8, 3, AUXILIARY_STATE, 1, true);
    APPLE("ASPSR_EL2",        6,  8, 6, AUXILIARY_STATE, 2, false);
    APPLE("SPRR_CONFIG_EL1",  6,  1, 0, SPRR_CONFIG,     1, true);
    APPLE("SPRR_CONFIG_EL2",  6, 14, 2, SPRR_CONFIG,     2, false);
    APPLE("SPRR_UPERM_EL0",   6,  1, 5, SPRR_PERMISSION, 0, false);
    APPLE("SPRR_PPERM_EL1",   6,  1, 6, SPRR_PERMISSION, 1, true);
    APPLE("SPRR_PPERM_EL2",   6,  1, 7, SPRR_PERMISSION, 2, false);
    /*
     * These explicit EL12 names preserve the guest EL1 view rather than
     * following the host VHE aliases.
     */
    APPLE("GXF_CONFIG_EL12",   6, 15, 1, GXF_CONFIG,      1, false);
    APPLE("GXF_ENTRY_EL12",    6, 15, 2, GXF_ENTRY,       1, false);
    APPLE("GXF_PABENTRY_EL12", 6, 15, 3, GXF_ABORT,       1, false);
    APPLE("SPRR_CONFIG_EL12",  6, 15, 4, SPRR_CONFIG,     1, false);
    APPLE("SPRR_PPERM_EL12",   6, 15, 7, SPRR_PERMISSION, 1, false);
    return s;
}

/*
 * Report the base of the monitor metadata area near the end of guest DRAM.
 * The board allocates MTE tag memory separately.
 */
void sptm_cpu_dram(SptmCpu* s, uint64_t base, uint64_t size) {
    /* iOS 26 and later use this layout. The board calls this helper
     * after a CPU reset to seed the metadata register on each core. */
    /*
     * Divide DRAM bytes by 512 KiB, then multiply by one 16 KiB metadata page.
     * Integer arithmetic expresses the monitor's reservation granularity.
     */
    uint64_t metadata_size = (size >> 19) << 14;
    /*
     * Round the reported base down to a 1 MiB boundary and set bit 63.
     * The register models the boot value only.
     */
    s->ctxr[9][0] = (1ULL << 63)
                  | ((base + size - metadata_size) & ~0xfffffULL);
}

/*
 * Publish the same protected range values through the private ACC view and,
 * for bank A, the kernel's additional const range views. These are boot
 * readbacks, not a physical memory controller security boundary.
 */
void sptm_cpu_bounds(SptmCpu* s,
                     unsigned bank,
                     uint64_t lower,
                     uint64_t upper) {
    g_assert(bank < 4);
    /* Only bank A is also mirrored through these generic/CPU local
     * constant range encodings. */
    if (bank == 0) {
        s->private[4][6][4] = lower;
        s->private[4][6][5] = upper;
        s->ctxr[1][2]       = lower;
        s->ctxr[1][3]       = upper;
    }
    /* Each ACC CTRR bank has a pair of bounds registers. */
    /* Two lower/upper pairs fit in each CRm: A/B use CRm 11, while
    *  C/D use CRm 12. */
    unsigned crm = bank < 2 ? 11 : 12;
    /*
     * Even Op2 addresses are lower bounds and the immediately following odd
     * Op2 is the matching upper bound.
     */
    unsigned base = (bank % 2) * 2;

    s->private[4][crm][base]     = lower;
    s->private[4][crm][base + 1] = upper;
}
