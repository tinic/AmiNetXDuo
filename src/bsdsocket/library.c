/*
 * bsdsocket.library, library skeleton and per-opener child bases.
 *
 * Link this file first so the "moveq #-1,d0 / rts" below sits at offset 0 of
 * the first code hunk, which makes the library file harmless when it is run.
 *
 * SPDX-License-Identifier: MIT
 */

#include "bsdsocket_vectors.h"
#ifdef AMINETXDUO_TCPDEVICE
#include "tcp_handler.h"
#endif
#include "interfaces.h"
#include "netmonitor.h"

#include "aminetxduo/config.h"
#include "aminetxduo/sana2.h"     /* ami_sana2_set_capacity_hook() */
#include "aminetxduo/exec_port.h"
#include "aminetxduo/version.h"
#include "aminetxduo/events.h"
#include "aminetxduo/health.h"

#include "net68k.h"          /* n68k_cpu_select() */
#include <stddef.h>

#include <dos/dostags.h>
#include <proto/exec.h>
#include <proto/dos.h>

/*
 * A shared library has no startup code, so the SysBase the exec inlines want
 * is ours to define and fill in from the romtag init.
 */
struct ExecBase *SysBase;

/* Running the library file returns a failure code rather than crashing. */
asm("    .text                       \n"
    "    .globl _bsdsocket_entry     \n"
    "_bsdsocket_entry:               \n"
    "    moveq  #-1,%d0              \n"
    "    rts                         \n");

static char bsd_lib_name[]  = BSD_LIB_NAME;
#define BSD_STR2(x)         #x
#define BSD_STR(x)          BSD_STR2(x)
#define BSD_LIB_ABI_TEXT    BSD_STR(BSD_LIB_VERSION) "." BSD_STR(BSD_LIB_REVISION)

static const char bsd_lib_ver[] __attribute__((used)) =
    "$VER: bsdsocket.library " AMINETXDUO_VERSION
    " (" AMINETXDUO_VERSION_DATE ") AmiNetXDuo " AMINETXDUO_VERSION_HASH
    AMINETXDUO_VERSION_CPU;

/* The build and profile are what CreateAmiNetXDuoStatusReport prints as
   stack.build and stack.profile: the library in memory, not the file. */
static char bsd_lib_id[] =
    "bsdsocket.library " AMINETXDUO_VERSION " (AmiNetXDuo, ABI "
    BSD_LIB_ABI_TEXT ", build " AMINETXDUO_VERSION_HASH
    ", profile " AMINETXDUO_VERSION_PROFILE ")\r\n";

/*
 * One job at a time, and bsd_net_boot with it.  Not sb_Lock: a job ends in a
 * SANA-II driver, and OpenDevice(), CloseDevice() or a BeginIO() that blocks
 * has no deadline.  Every OpenLibrary(), CloseLibrary() and NETSTATUS_SYSTEM
 * takes sb_Lock, so a job under it stopped every status tool and NetShutdown
 * for as long as one driver call waited (#383: cnet.device's OpenDevice() in
 * a requester).  An interface job's caller keeps the stack up by its own
 * sb_StackRefs reference; the startup job runs under sb_Lock too, with
 * sb_Lock taken first.  A job never takes sb_Lock.
 */
static struct SignalSemaphore bsd_job_lock;

static struct AmiSocketBase *bsd_lib_init(
    register struct AmiSocketBase *base    __asm("d0"),
    register APTR                  seglist __asm("a0"),
    register struct ExecBase      *sysbase __asm("a6"));

static const APTR bsd_init_table[4] =
{
    (APTR)sizeof(struct AmiSocketBase),
    (APTR)BsdVectorTable,
    (APTR)NULL,                 /* no data table, we initialise by hand */
    (APTR)bsd_lib_init
};

const struct Resident bsd_romtag =
{
    RTC_MATCHWORD,
    (struct Resident *)&bsd_romtag,
    (APTR)(&bsd_romtag + 1),
    RTF_AUTOINIT,
    BSD_LIB_VERSION,
    NT_LIBRARY,
    0,                          /* priority */
    bsd_lib_name,
    bsd_lib_id,
    (APTR)bsd_init_table
};

ULONG bsd_strlen(const char *s)
{
    const char *p = s;

    if (s == NULL)
        return 0;
    while (*p != '\0')
        p++;

    return (ULONG)(p - s);
}

VOID bsd_strncpy(char *dst, const char *src, ULONG size)
{
    ULONG i;

    if (dst == NULL || size == 0)
        return;

    for (i = 0; i + 1 < size && src != NULL && src[i] != '\0'; i++)
        dst[i] = src[i];
    dst[i] = '\0';
}

VOID bsd_bzero(APTR p, ULONG size)
{
    UBYTE *q = (UBYTE *)p;
    ULONG *l;

    /* Up to the first aligned longword by bytes.  A word or longword access to
       an odd address is an address error on a 68000, so this is required, not
       an optimisation. */
    while (size > 0u && (((ULONG)q) & 3u) != 0u)
    {
        *q++ = 0;
        size--;
    }

    l = (ULONG *)((APTR)q);
    while (size >= 16u)
    {
        l[0] = 0UL;
        l[1] = 0UL;
        l[2] = 0UL;
        l[3] = 0UL;
        l    += 4;
        size -= 16u;
    }

    while (size >= 4u)
    {
        *l++  = 0UL;
        size -= 4u;
    }

    q = (UBYTE *)((APTR)l);
    while (size-- > 0u)
        *q++ = 0;
}

/* CONST_APTR, not `const APTR': APTR is `void *', so `const APTR' is a const
   POINTER and says nothing about the bytes.  Every caller that had a genuinely
   const source was casting that away at the call, fourteen places; the promise
   is in the type now and the one cast that breaks it is here.  It is the NDK's:
   <inline/exec.h>'s CopyMem() macro assigns its argument to a plain APTR before
   the jsr, so there is no const-correct way to spell the call.  CopyMem() does
   not write through source. */
VOID bsd_bcopy(CONST_APTR src, APTR dst, ULONG size)
{
    if (size > 0)
        CopyMem((APTR)src, dst, size);
}

static VOID bsd_prof_segtag(struct AmiSocketBase *base, APTR seglist)
{
    struct BsdProfSegTag *t = &base->sb_ProfSegTag;

    t->bst_Magic   = BSD_PROF_SEGTAG_MAGIC;
    t->bst_Size    = sizeof(*t);
    t->bst_LibBase = (ULONG)base;
    t->bst_SegList = (ULONG)seglist;
    t->bst_Sum     = 0UL - (t->bst_Magic + t->bst_Size +
                            t->bst_LibBase + t->bst_SegList);
}

/* Open-coded NewList(). amiga.lib is not available to a shared library. */
static VOID bsd_new_list(struct MinList *list)
{
    list->mlh_Head     = (struct MinNode *)&list->mlh_Tail;
    list->mlh_Tail     = NULL;
    list->mlh_TailPred = (struct MinNode *)&list->mlh_Head;
}

/*
 * SBTC_SIG_ADDRESS_CHANGE_MASK: the openers that asked to hear about an
 * interface address arriving, changing or going away.
 */
static struct AmiSocketBase *bsd_master_base;

static ULONG bsd_dead_task_signals;

/*
 * Signal() a task only if it is still there.
 */
static VOID bsd_signal_if_alive(struct Task *task, ULONG mask)
{
    BOOL alive = (tx_amiga_exec_task_signal(task, mask) != TX_FALSE);

    if (!alive && bsd_dead_task_signals++ == 0UL)
    {
        AMI_WARN("bsdsocket: an address change was not delivered to task %lx: "
                 "it asked for SBTC_SIG_ADDRESS_CHANGE_MASK and then exited "
                 "without closing the library", (unsigned long)task);
    }
}

/*
 * Once a second, forget the tasks that are gone.
 */
static ULONG bsd_latched_tasks;

static VOID bsd_task_sweep(VOID)
{
    struct AmiSocketBase *master = bsd_master_base;
    struct MinNode       *node;

    if (master == NULL)
        return;

    if (!AttemptSemaphore(&master->sb_Lock))
        return;

    for (node = master->sb_Children.mlh_Head;
         node->mln_Succ != NULL;
         node = node->mln_Succ)
    {
        struct AmiSocketBase *child =
            (struct AmiSocketBase *)((UBYTE *)node -
                                     offsetof(struct AmiSocketBase, sb_Node));

        if (child->sb_Task == NULL ||
            tx_amiga_exec_task_alive(child->sb_Task) != TX_FALSE)
            continue;

        bsd_latched_tasks++;
        AMI_WARN("bsdsocket: task %lx exited without closing the library. "
                 "Its base will no longer be signalled (%lu so far)",
                 (unsigned long)child->sb_Task,
                 (unsigned long)bsd_latched_tasks);

        /* Its task is gone, so a log hook it installed lives in freed memory.
           Drop it now, not only on the next syslog() that would call it. */
        bsd_log_hook_drop_owner(child);
        /* The same for its network monitor hooks, without waiting: nothing
           dispatches to them after this (F-050). */
        bsd_netmon_detach_owner(child);

        child->sb_NxNest     = 0;
        child->sb_NxTask     = NULL;
        child->sb_ErrPending = 0;   /* its task is gone: nobody to call */
        ami_netstack_release(&child->sb_NxCaller);

        if (!bsd_nx_orphan(child))
            continue;

        child->sb_Task = NULL;
    }

    ReleaseSemaphore(&master->sb_Lock);
}

/*
 * The ARexx port's KILL, and anything else in the netstack that decides the
 * network is finished with.
 */
static VOID bsd_shutdown_requested(VOID)
{
    struct AmiSocketBase *master = bsd_master_base;
    ULONG                 signalled = 0;

    if (master == NULL)
        return;

    /*
     * Attempt, not Obtain: this runs on the ARexx host, and a last close
     * holds sb_Lock across netstack_shutdown(), which waits for that host to
     * exit.  The stack is unpublished before that wait, so a busy lock and no
     * stack is that close, and the KILL has nothing left to do.
     */
    while (!AttemptSemaphore(&master->sb_Lock))
    {
        if (netstack_get() == NULL)
            return;
        Delay(1UL);
    }

    (VOID)bsd_stack_notify(master, &signalled);
    (VOID)bsd_stack_unhold(master);

    ReleaseSemaphore(&master->sb_Lock);

    if (signalled != 0)
        AMI_INFO("bsdsocket: shutdown, %lu program(s) told to stop",
                 (unsigned long)signalled);
}

static VOID bsd_address_changed(VOID)
{
    struct AmiSocketBase *master = bsd_master_base;
    struct MinNode       *node;

    if (master == NULL)
        return;

    if (!AttemptSemaphore(&master->sb_Lock))
        return;

    for (node = master->sb_Children.mlh_Head;
         node->mln_Succ != NULL;
         node = node->mln_Succ)
    {
        struct AmiSocketBase *child =
            (struct AmiSocketBase *)((UBYTE *)node -
                                     offsetof(struct AmiSocketBase, sb_Node));

        if (child->sb_SigAddressChangeMask != 0UL && child->sb_Task != NULL)
            bsd_signal_if_alive(child->sb_Task, child->sb_SigAddressChangeMask);
    }
    ReleaseSemaphore(&master->sb_Lock);
}

static struct AmiSocketBase *bsd_lib_init(
    register struct AmiSocketBase *base    __asm("d0"),
    register APTR                  seglist __asm("a0"),
    register struct ExecBase      *sysbase __asm("a6"))
{
    SysBase = sysbase;

    n68k_cpu_select((ULONG)sysbase->AttnFlags);

    /* A shared library gets no C startup: dos.library and the random number
       generator are ours to set up (library_runtime.c). */
    if (!bsd_runtime_open())
        return NULL;

    base->sb_SegList = seglist;
    base->sb_SysBase = sysbase;
    base->sb_Master  = NULL;
    bsd_prof_segtag(base, seglist);

    base->sb_Lib.lib_Node.ln_Type = NT_LIBRARY;
    base->sb_Lib.lib_Node.ln_Name = bsd_lib_name;
    base->sb_Lib.lib_Flags        = LIBF_SUMUSED | LIBF_CHANGED;
    base->sb_Lib.lib_Version      = BSD_LIB_VERSION;
    base->sb_Lib.lib_Revision     = BSD_LIB_REVISION;
    base->sb_Lib.lib_IdString     = bsd_lib_id;

    InitSemaphore(&base->sb_Lock);
    InitSemaphore(&bsd_job_lock);
    /* Published so a diagnostic reader can see who owns it: a Task removed
       while owning this wedges the library in a way the baton reclaim neither
       can nor should address, and tests/concurrent has to keep out of that
       case to say anything about the reclaim. */
    ami_netstack_health_set_sblock((APTR)&base->sb_Lock);
    bsd_new_list(&base->sb_Children);
    base->sb_StackRefs          = 0;
    base->sb_TransientStackRefs = 0;
    base->sb_StackClosing       = 0;
    base->sb_StackIp            = NULL;
    base->sb_StackPool          = NULL;
    base->sb_StackHeld          = FALSE;
    bsd_handoff_init(base);
    bsd_log_hook_init();

    bsd_master_base = base;

    ami_event_publish();

    ami_set_address_change_hook(bsd_address_changed);
    ami_set_second_hook(bsd_task_sweep);
    ami_set_shutdown_hook(bsd_shutdown_requested);

    return base;
}

#define BSD_DEAD_RING           8

static APTR         bsd_dead_block[BSD_DEAD_RING];
static ULONG        bsd_dead_bytes[BSD_DEAD_RING];
static struct Task *bsd_dead_owner[BSD_DEAD_RING];
static UINT         bsd_dead_next;

static ULONG bsd_dead_calls;

static LONG bsd_dead_base_call(VOID)
{
    if (bsd_dead_calls == 0UL)
    {
        AMI_WARN("bsdsocket: a call arrived through a base that was already "
                 "closed. It is answered with 0. The caller closed the "
                 "library and kept its pointer.");
    }

    bsd_dead_calls++;
    return 0;
}

/*
 * Overwrite the whole negative half with `JMP bsd_dead_base_call`.  Entry i
 * sits at -(6 * (i + 1)), so the half is exactly lib_NegSize / 6 six-byte
 * slots and filling it covers every vector without knowing how many are real.
 */
static VOID bsd_poison_vectors(UBYTE *block, ULONG neg)
{
    ULONG  target = (ULONG)bsd_dead_base_call;
    ULONG  slots  = neg / 6UL;
    ULONG  i;

    for (i = 0; i < slots; i++)
    {
        UBYTE *v = block + (i * 6UL);

        v[0] = 0x4EU;                    /* JMP xxx.L */
        v[1] = 0xF9U;
        v[2] = (UBYTE)(target >> 24);
        v[3] = (UBYTE)(target >> 16);
        v[4] = (UBYTE)(target >> 8);
        v[5] = (UBYTE)(target);
    }

    CacheClearU();
}

/*
 * Give back the entries whose owner has gone.
 */
static VOID bsd_dead_ring_reap(VOID)
{
    UINT i;

    for (i = 0; i < (UINT)BSD_DEAD_RING; i++)
    {
        if (bsd_dead_block[i] == NULL)
            continue;

        if (tx_amiga_exec_task_alive(bsd_dead_owner[i]) != TX_FALSE)
            continue;

        AMI_CENSUS_DROP(bsd_dead_block[i]);
        FreeMem(bsd_dead_block[i], bsd_dead_bytes[i]);
        bsd_dead_block[i] = NULL;
        bsd_dead_bytes[i] = 0;
        bsd_dead_owner[i] = NULL;
    }
}

/*
 * One retained base per owner, the most recently closed.
 */
static VOID bsd_dead_ring_drop_owner(struct Task *owner)
{
    UINT i;

    if (owner == NULL)
        return;

    for (i = 0; i < (UINT)BSD_DEAD_RING; i++)
    {
        if (bsd_dead_block[i] == NULL || bsd_dead_owner[i] != owner)
            continue;

        AMI_CENSUS_DROP(bsd_dead_block[i]);
        FreeMem(bsd_dead_block[i], bsd_dead_bytes[i]);
        bsd_dead_block[i] = NULL;
        bsd_dead_bytes[i] = 0;
        bsd_dead_owner[i] = NULL;
    }
}

static VOID bsd_retain_dead(UBYTE *block, ULONG neg, ULONG bytes,
                            struct Task *owner)
{
    UINT slot;

    bsd_poison_vectors(block, neg);

    bsd_dead_ring_drop_owner(owner);
    bsd_dead_ring_reap();

    slot = bsd_dead_next;

    {
        UINT i;

        for (i = 0; i < (UINT)BSD_DEAD_RING; i++)
        {
            UINT s = (UINT)((bsd_dead_next + i) % (UINT)BSD_DEAD_RING);

            if (bsd_dead_block[s] == NULL)
            {
                slot = s;
                break;
            }
        }
    }

    if (bsd_dead_block[slot] != NULL)
    {
        AMI_CENSUS_DROP(bsd_dead_block[slot]);
        FreeMem(bsd_dead_block[slot], bsd_dead_bytes[slot]);
    }

    bsd_dead_block[slot] = (APTR)block;
    bsd_dead_bytes[slot] = bytes;
    bsd_dead_owner[slot] = owner;
    bsd_dead_next        = (UINT)((slot + 1U) % (UINT)BSD_DEAD_RING);
}

static VOID bsd_dead_ring_flush(VOID)
{
    UINT i;

    for (i = 0; i < (UINT)BSD_DEAD_RING; i++)
    {
        if (bsd_dead_block[i] != NULL)
        {
            AMI_CENSUS_DROP(bsd_dead_block[i]);
            FreeMem(bsd_dead_block[i], bsd_dead_bytes[i]);
            bsd_dead_block[i] = NULL;
            bsd_dead_bytes[i] = 0;
            bsd_dead_owner[i] = NULL;
        }
    }
}

static struct AmiSocketBase *bsd_child_create(struct AmiSocketBase *master)
{
    struct AmiSocketBase *child;
    ULONG                 neg = master->sb_Lib.lib_NegSize;
    ULONG                 pos = master->sb_Lib.lib_PosSize;
    UBYTE                *mem;
    BYTE                  sig;

    mem = (UBYTE *)AllocMem(neg + pos, MEMF_PUBLIC);
    if (mem == NULL)
        return NULL;

    AMI_CENSUS_ADD(mem, neg + pos);

    CopyMem((UBYTE *)master - neg, mem, neg + pos);

    CacheClearU();

    child = (struct AmiSocketBase *)(mem + neg);

    child->sb_Lib.lib_OpenCnt = 1;
    child->sb_Lib.lib_Flags   = LIBF_CHANGED;
    child->sb_Master          = master;
    child->sb_Task            = FindTask(NULL);
    child->sb_TaskName        = child->sb_Task->tc_Node.ln_Name;

    bsd_prof_segtag(child, master->sb_SegList);

    bsd_bzero(&child->sb_Lock, sizeof(child->sb_Lock));
    bsd_bzero(&child->sb_Children, sizeof(child->sb_Children));
    bsd_bzero(&child->sb_Handoffs, sizeof(child->sb_Handoffs));
    child->sb_StackRefs          = 0;
    child->sb_TransientStackRefs = 0;
    child->sb_StackClosing       = 0;
    child->sb_StackIp            = NULL;
    child->sb_StackPool          = NULL;
    child->sb_StackHeld          = FALSE;
    child->sb_NextHandoffId      = 0;
#ifdef AMINETXDUO_IPV6
    child->sb_Fam23              = 0;
#endif

    bsd_bzero(&child->sb_NxCaller, sizeof(child->sb_NxCaller));
    child->sb_NxNest       = 0;
    child->sb_NxTask       = NULL;
    child->sb_NxBroken     = FALSE;
    child->sb_NxWaitPacket = NX_NULL;

    child->sb_Table     = NULL;
    child->sb_TableSize = 0;

    child->sb_Errno     = 0;
    child->sb_ErrnoPtr  = NULL;
    child->sb_ErrnoSize = 0;
    child->sb_HErrno    = 0;
    child->sb_HErrnoPtr = NULL;

    child->sb_BreakMask    = SIGBREAKF_CTRL_C;
    child->sb_SigIOMask    = 0;
    child->sb_SigUrgMask   = 0;
    child->sb_SigEventMask = 0;

    child->sb_SigAddressChangeMask = 0;   /* "Default for this mask is 0" */
    child->sb_CanShareBases        = FALSE;

    /* The autodoc's defaults: LOG_USER and 0xFF, not zero. LOG_USER is 1<<3,
       the NDK's <sys/syslog.h> ships the priorities and not the facility
       codes, and a mask of 0 would suppress every message rather than pass
       them all. */
    child->sb_LogTag      = NULL;
    child->sb_LogStat     = 0;
    child->sb_LogFacility = BSD_LOG_USER;
    child->sb_LogMask     = 0xFF;
    child->sb_FDCallback  = NULL;
    child->sb_ErrorHook   = NULL;
    child->sb_ErrPending  = 0;
    child->sb_ErrPendingCode  = 0;
    child->sb_HErrPendingCode = 0;

    child->sb_TimerOpen    = FALSE;
    child->sb_TimerSignal  = -1;
    child->sb_TimerSigMask = 0;

    child->sb_ServCursor  = 0;
    child->sb_ProtoCursor = 0;
    child->sb_NetCursor   = 0;

    sig = ami_signal_alloc();
    if (sig < 0)
    {
        AMI_CENSUS_DROP(mem);
        FreeMem(mem, neg + pos);
        return NULL;
    }
    child->sb_EventSignal  = sig;
    child->sb_EventSigMask = 1UL << sig;

    ObtainSemaphore(&master->sb_Lock);
    AddTail((struct List *)&master->sb_Children, (struct Node *)&child->sb_Node);
    ReleaseSemaphore(&master->sb_Lock);

    ami_mem_open_delta(1);

    return child;
}

/*
 * Every closing child passes the drain gate, whatever bsd_close_all() did: a
 * base that never had a table, or found the kernel down, may still be the last
 * opener with other closers' sockets parked.  The gate takes sb_Lock with the
 * bracket NOT held, because sb_Lock holders Wait() for a process that needs the
 * baton (bsd_netstack_run()); the last opener brackets only after it.
 */
static VOID bsd_child_close_gate(struct AmiSocketBase *child)
{
    struct MinList handoffs;
    BOOL           bracketed;

    if (!bsd_stack_close_gate(child, &handoffs))
        return;

    bracketed = (bsd_nx_enter(child) == 0);
    bsd_handoff_flush(child, &handoffs, bracketed);
    if (!bracketed)
    {
        /* A later bracket may drain the recorded release debts.  Otherwise
           the teardown deletes their NX sockets
           with the IP instance, and bsd_orphans_reclaim() then frees or
           forgets them, so no sweep reaches a freed NX_IP (#53, F-059). */
        AMI_WARN("bsdsocket: last close with the kernel down. "
                 "Closing sockets are left to the stack teardown");
        return;
    }
    bsd_defer_sweep(child);
    bsd_closing_drain();
    bsd_nx_leave(child);
}

static VOID bsd_child_destroy(struct AmiSocketBase *child)
{
    struct AmiSocketBase *master = child->sb_Master;
    ULONG                 neg    = child->sb_Lib.lib_NegSize;
    ULONG                 pos    = child->sb_Lib.lib_PosSize;

    /* Nothing calls on this base after its close, and its teardown must not
       be ended by a Ctrl-C the program left set: with the adoption pool full
       a break would end the bracket's wait for a slot (#383), and the
       sockets would be left to the stack's teardown. */
    child->sb_BreakMask = 0;

    bsd_close_all(child);

    bsd_child_close_gate(child);

    bsd_bpf_close_all(child);

    bsd_netmon_drop_owner(child);

    /* A log hook this base installed dies with it. */
    bsd_log_hook_drop_owner(child);

    if (child->sb_TimerOpen)
    {
        bsd_timer_teardown(child);
        CloseDevice((struct IORequest *)&child->sb_TimerReq);
        child->sb_TimerOpen = FALSE;
        ami_signal_free(child->sb_TimerSignal);
        child->sb_TimerSignal  = -1;
        child->sb_TimerSigMask = 0;
    }

    if (child->sb_Table != NULL)
    {
        /* Retired under Forbid() and freed after: the child is still on
           sb_Children, where bsd_owner_elect() reads its table (F-043). */
        AmiSocket **table;

        Forbid();
        table               = child->sb_Table;
        child->sb_Table     = NULL;
        child->sb_TableSize = 0;
        Permit();
        ami_free(table);
    }

    ami_signal_free(child->sb_EventSignal);

    /* Last, because everything above can take the bracket: drop the base's
       cached ThreadX registration. This is the one place that runs on the
       base's own task with every socket already closed (netx_call.c). */
    bsd_nx_release(child);

    ObtainSemaphore(&master->sb_Lock);
    Remove((struct Node *)&child->sb_Node);
    ReleaseSemaphore(&master->sb_Lock);

    ami_mem_open_delta(-1);

    bsd_retain_dead((UBYTE *)child - neg, neg, neg + pos, child->sb_Task);
}

/* NetX Duo initialisation needs more stack than a Shell command promises. */
#define BSD_STARTUP_STACK   (64UL * 1024UL)

typedef struct
{
    struct Task       *nb_Parent;
    ULONG              nb_SigMask;
    LONG               nb_Result;
    UWORD              nb_Job;          /* BSD_JOB_* */
    UWORD              nb_Index;        /* the link jobs' interface */
    BOOL               nb_Force;        /* BSD_JOB_REMOVE[_NAMED] */
    const AmiIfConfig *nb_Cfg;          /* BSD_JOB_ATTACH */
    UWORD             *nb_IndexOut;
    char               nb_Name[BSD_IFNAME_SIZE]; /* BSD_JOB_REMOVE_NAMED */
} BsdNetBoot;

static BsdNetBoot *bsd_net_boot;

static VOID bsd_netstack_boot_main(VOID)
{
    BsdNetBoot *b = bsd_net_boot;

    switch (b->nb_Job)
    {
        case BSD_JOB_ATTACH:
            b->nb_Result = netstack_interface_start(b->nb_Cfg, b->nb_IndexOut);
            break;
        case BSD_JOB_UP:
            b->nb_Result = netstack_interface_up(b->nb_Index);
            break;
        case BSD_JOB_DOWN:
            b->nb_Result = netstack_interface_down(b->nb_Index);
            break;
        case BSD_JOB_STACK_DOWN:
            b->nb_Result = netstack_interface_stack_down(b->nb_Index);
            break;
        case BSD_JOB_REMOVE:
            b->nb_Result = netstack_interface_remove(b->nb_Index, b->nb_Force);
            break;
        case BSD_JOB_REMOVE_NAMED:
            b->nb_Result = netstack_interface_remove_named(b->nb_Name,
                                                            b->nb_Force);
            break;
        default:
            /* A stack that went down some other way leaves nothing for this
               one's sweeps to reach (F-059). */
            bsd_orphans_reclaim();
            /* This is a Process, which a BPF opener may not be (F-219). */
            bsd_bpf_zone_read();
            /* A device whose capacity changes while online re-applies the
               TCP windows on it (socket.c, bsd_tcp_window_recap). */
            ami_sana2_set_capacity_hook(bsd_tcp_window_recap);
            b->nb_Result = netstack_startup_loopback();
            if (b->nb_Result != AMI_NET_OK)
                (VOID)netstack_shutdown();
            break;
    }

    Signal(b->nb_Parent, b->nb_SigMask);
}

/*
 * Run one netstack job on a stack this library owns.
 *
 * A Shell hands a command 4096 bytes and there is no MMU, so a path that wants
 * more does not trap -- it writes over whatever is below and the machine fails
 * somewhere else, later, about half the time.  Two paths want more:
 *
 *   netstack_startup_loopback()   2224 bytes
 *   netstack_interface_start()    3484 bytes   (tools/stack-depth.py)
 *
 * The second is what AddNetInterface enters through NETCTRL_INTERFACE_ADD, and
 * before 0.27 it was never the path that did the work from a Shell: opening
 * the library had already attached the drawer, so the add found the interface
 * up and returned EEXIST from the shallow end.  Now it always does the work,
 * and 3484 of a command's 4096 bytes leaves nothing for the command itself.
 *
 * The link jobs run here too, since 0.27.6.  netstack_interface_up() and
 * _down() are 808 bytes of our own frames to the SANA-II driver's BeginIO()
 * (--edge _nx_ip_driver_interface_direct_command=ami_sana2_driver_entry; the
 * gate has no such edge, so its bsd_NetStackControl row never saw them), and
 * what the driver adds on top is the driver's.  Online is 1228 deep at its
 * call and bsd_NetStackControl 884, and a real A1200 with genet.device took
 * 8000 000B on `Online genet` from a Shell, twice, with nothing else running.
 * netstack_interface_remove() is 940 the same way, through the mDNS rebind.
 */
/* The tags both launchers use.  BSD_STARTUP_STACK is the whole point of
   them: a Shell hands a command 4096 bytes and there is no MMU, so a path
   that wants more writes over whatever is below instead of trapping. */
static struct Process *bsd_netstack_spawn(BsdNetBoot *boot, BYTE sig)
{
    struct TagItem tags[5];

    boot->nb_Parent  = FindTask(NULL);
    boot->nb_SigMask = 1UL << sig;
    boot->nb_Result  = AMI_NET_ERR_KERNEL;
    bsd_net_boot     = boot;

    tags[0].ti_Tag  = NP_Entry;     tags[0].ti_Data = (ULONG)bsd_netstack_boot_main;
    tags[1].ti_Tag  = NP_Name;      tags[1].ti_Data = (ULONG)"AmiNetXDuo stack";
    tags[2].ti_Tag  = NP_StackSize; tags[2].ti_Data = BSD_STARTUP_STACK;
    tags[3].ti_Tag  = NP_Cli;       tags[3].ti_Data = (ULONG)FALSE;
    tags[4].ti_Tag  = TAG_DONE;     tags[4].ti_Data = 0;

    return CreateNewProc(tags);
}

/*
 * Bring the stack up.  NO caller-stack fallback, for the same reason the
 * attach has none: ami_ns_bring_up() alone is 948 bytes and the path through
 * it measured 2876 against a Shell's 4096 with the calling program's frames
 * already in it -- and tools/check-stack-frames.sh notes the static figure
 * runs about 800 light, so the real number has no margin at all.
 *
 * It used to run here when no signal or process could be had, on the argument
 * that refusing the open helps nobody.  Corrupting the caller helps less.
 * AllocSignal() fails only with all 32 signals spoken for and CreateNewProc()
 * only out of memory; an open that says so is a diagnosable machine.
 */
/* Run one job to completion on the launched process.
   The Wait() has no deadline of its own: boot is on this stack and the job
   writes its result there, so it must not return first.  The job is bounded
   instead, by the deadline on every SANA-II command it sends
   (AMI_SANA2_CMD_WAIT_MS, sana2_internal.h); OpenDevice() and a BeginIO()
   that blocks are not. */
static LONG bsd_netstack_run(BsdNetBoot *boot, const char *what)
{
    BYTE sig;

    ObtainSemaphore(&bsd_job_lock);

    /* A private signal, never SIGF_SINGLE: the ThreadX port uses SIGF_SINGLE as
       its thread run-signal, so sharing it wakes this Wait() early. */
    sig = (BYTE)AllocSignal(-1);
    if (sig < 0)
    {
        ReleaseSemaphore(&bsd_job_lock);
        AMI_ERROR("bsdsocket: no signal for the %s task", what);
        return AMI_NET_ERR_KERNEL;
    }

    if (bsd_netstack_spawn(boot, sig) == NULL)
    {
        bsd_net_boot = NULL;
        FreeSignal(sig);
        ReleaseSemaphore(&bsd_job_lock);
        AMI_ERROR("bsdsocket: no task for the %s", what);
        return AMI_NET_ERR_KERNEL;
    }

    Wait(boot->nb_SigMask);
    bsd_net_boot = NULL;
    FreeSignal(sig);
    ReleaseSemaphore(&bsd_job_lock);

    return boot->nb_Result;
}

static LONG bsd_netstack_bringup(VOID)
{
    BsdNetBoot boot = { 0 };

    boot.nb_Job = BSD_JOB_LOOPBACK;

    return bsd_netstack_run(&boot, "startup");
}

/* The master base owns netstack_startup_loopback()'s reference.  Retire the
   raw pointer before giving that reference back so no library call can obtain
   an NX_IP whose storage teardown is about to reclaim.  Caller holds sb_Lock. */
#ifdef AMINETXDUO_TCP_CORK
/*
 * Netstack references kept because the cork's pass was still in flight when
 * the stack was to go (cork.c, bsd_cork_stop()).  A count, not a flag: every
 * shutdown that finds a pass keeps the reference it would have given back,
 * and a reopen in between takes a new one (ami_ns_startup(), netstack.c:1864,
 * adds to the running stack), so two refused shutdowns owe two.
 *
 * INVARIANT: the netstack holds exactly bsd_stack_retained references on our
 * behalf beyond the one the current sb_StackRefs cycle took.  Only the two
 * lines below change it, both under sb_Lock: +1 on a refused shutdown, and
 * back to 0 on the first shutdown that finds no pass, which calls
 * netstack_shutdown() that many times and once more for its own.  Until
 * then the stack stays up and netstack_can_unload() keeps the library
 * resident.  Saturating: a count at its ceiling keeps the one reference
 * without counting it, which leaks it rather than giving back one too many.
 */
static ULONG bsd_stack_retained;
#endif

static LONG bsd_netstack_shutdown_owned(struct AmiSocketBase *master)
{
    LONG status;
#ifdef AMINETXDUO_TCP_CORK
    /* The cork's timer and IP handler go before the IP instance does: a tick
       or a queued event must never reach a deleted timer or a freed NX_IP.
       And a pass still running keeps the IP instance, its pool and the socket
       it is sending on: the teardown is skipped, not raced. */
    BOOL quiet = bsd_cork_stop();
#endif
    master->sb_StackIp   = NULL;
    master->sb_StackPool = NULL;
#ifdef AMINETXDUO_TCP_CORK
    if (!quiet)
    {
        if (bsd_stack_retained != 0xFFFFFFFFUL)
            bsd_stack_retained++;
        AMI_WARN("bsdsocket: the IP thread is still inside a send; the stack "
                 "is kept up rather than freed under it");
        return AMI_NET_OK;
    }
    /* The references earlier stops kept, each given back once. */
    while (bsd_stack_retained != 0)
    {
        bsd_stack_retained--;
        (VOID)netstack_shutdown();
    }
#endif
    /* AMI_NET_ERR_KERNEL: the stack is still up at zero references (E-25),
       so its orphans still belong to a live IP instance and are not touched.
       Nothing is owed here: the reopen's own reference and its close retry. */
    status = netstack_shutdown();
    if (status == AMI_NET_OK)
    {
        bsd_orphans_reclaim();
#ifdef AMINETXDUO_PGO_GENERATE
        bsd_pgo_dump();
#endif
    }
    return status;
}

/*
 * Attach one interface.  3484 bytes, which is what AddNetInterface enters
 * through NETCTRL_INTERFACE_ADD, and it has NO caller-stack fallback on
 * purpose: 3484 of a command's 4096 is the corruption these launchers exist
 * to avoid, and a command that says why it failed beats a machine that
 * misbehaves later.  Before 0.27 this path was never the one that did the
 * work from a Shell -- opening the library had already attached the drawer,
 * so the add found the interface up and returned EEXIST from the shallow end.
 */
static LONG bsd_netstack_attach(const AmiIfConfig *cfg, UWORD *index_out)
{
    BsdNetBoot boot = { 0 };

    boot.nb_Job      = BSD_JOB_ATTACH;
    boot.nb_Cfg      = cfg;
    boot.nb_IndexOut = index_out;

    return bsd_netstack_run(&boot, "interface attach");
}

/* The three interface jobs take no library lock of their own: one at a time
   is bsd_netstack_run()'s, and the stack stays up for the caller's
   reference (bsd_job_lock). */
LONG bsd_stack_interface_start(struct AmiSocketBase *base,
                               const AmiIfConfig *cfg, UWORD *index_out)
{
    if (base == NULL || cfg == NULL)
        return AMI_NET_ERR_CONFIG;

    return bsd_netstack_attach(cfg, index_out);
}

LONG bsd_stack_interface_link(struct AmiSocketBase *base, UWORD job,
                              UWORD index, BOOL force)
{
    BsdNetBoot boot = { 0 };

    if (base == NULL)
        return AMI_NET_ERR_CONFIG;

    boot.nb_Job   = job;
    boot.nb_Index = index;
    boot.nb_Force = force;

    return bsd_netstack_run(&boot, "link change");
}

/* Name lookup and removal are one transaction, under ami_ns_lock in the
   job (netstack_interface_remove_named()): physical slots are reusable. */
LONG bsd_stack_interface_remove_named(struct AmiSocketBase *base,
                                      const char *name, BOOL force)
{
    BsdNetBoot boot = { 0 };

    if (base == NULL || name == NULL ||
        bsd_strlen(name) >= (ULONG)BSD_IFNAME_SIZE)
        return AMI_NET_ERR_CONFIG;

    boot.nb_Job   = BSD_JOB_REMOVE_NAMED;
    boot.nb_Force = force;
    bsd_strncpy(boot.nb_Name, name, (ULONG)sizeof boot.nb_Name);

    return bsd_netstack_run(&boot, "named interface removal");
}

struct AmiSocketBase *bsd_lib_open(
    register ULONG                 version    __asm("d0"),
    register struct AmiSocketBase *SocketBase __asm("a6"))
{
    struct AmiSocketBase *master = SocketBase;
    struct AmiSocketBase *child;

    (VOID)version;

    /*
     * Opening a child base again would hand two tasks the same descriptor
     * table. Redirect to the master so the caller still gets a private base.
     */
    if (master->sb_Master != NULL)
        master = master->sb_Master;

    master->sb_Lib.lib_Flags &= ~LIBF_DELEXP;

    master->sb_Lib.lib_OpenCnt++;

    /*
     * Exec calls a library's Open vector with task switching forbidden while
     * it owns LibList.  Everything below the reference increment can block:
     * the semaphore may be held, netdb loading does DOS I/O, loopback startup
     * launches and waits for a Process, and the optional TCP: handler does the
     * same.  The open count now pins this resident even after LibList is made
     * mutable, so release Exec's outer Forbid for that work and restore it on
     * every return path.  A caller which entered OpenLibrary() under another
     * Forbid remains forbidden, as nesting semantics require; we neither can
     * nor should unwind a critical section owned by the caller.
     */
    Permit();

    ObtainSemaphore(&master->sb_Lock);

    /* Out of memory is the one failure; the tables answer nothing, which a
       lookup cannot tell from a name that is not there (F-095). */
    if (ami_netdb_load() == AMI_CFG_ERR_NOMEM)
        ami_event(NETEVENT_NETDB_NOMEM, NETEVENT_NOINDEX, ami_netdb_unloaded());

    bsd_usergroup_open();

    if (master->sb_StackRefs == 0)
    {
        if (bsd_netstack_bringup() != AMI_NET_OK)
        {
            ReleaseSemaphore(&master->sb_Lock);
            AMI_ERROR("bsdsocket: loopback startup failed");
            Forbid();
            master->sb_Lib.lib_OpenCnt--;
            return NULL;
        }
        master->sb_StackIp = netstack_ip();
        master->sb_StackPool = netstack_pool();
        if (master->sb_StackIp == NULL || master->sb_StackPool == NULL)
        {
            (VOID)bsd_netstack_shutdown_owned(master);
            ReleaseSemaphore(&master->sb_Lock);
            AMI_ERROR("bsdsocket: startup returned incomplete NetX state");
            Forbid();
            master->sb_Lib.lib_OpenCnt--;
            return NULL;
        }
#ifdef AMINETXDUO_TCP_CORK
        /* The stack's first reference: one cork timer for its lifetime,
           deleted by bsd_netstack_shutdown_owned() before the stack goes.  A
           timer that cannot be made leaves TCP_NODELAY=0 answering ENOBUFS. */
        bsd_cork_start(master->sb_StackIp);
#endif
    }

    /*
     * The reference is counted only once the base exists, under the same
     * sb_Lock.  Counted before and given back on a failure, it was up while
     * a closer gated: that closer was not last, did not drain, and its
     * release took the stack down with its parked sockets (#53).
     */
    child = bsd_child_create(master);
    if (child != NULL)
        master->sb_StackRefs++;
    else if (master->sb_StackRefs == 0)
        (VOID)bsd_netstack_shutdown_owned(master);

    ReleaseSemaphore(&master->sb_Lock);

    if (child == NULL)
    {
        Forbid();
        master->sb_Lib.lib_OpenCnt--;
        return NULL;
    }

#ifdef AMINETXDUO_TCPDEVICE
    bsd_tcp_handler_start(master);
#else
    (VOID)master;
#endif

    Forbid();
    return child;
}

APTR bsd_lib_close(register struct AmiSocketBase *SocketBase __asm("a6"))
{
    struct AmiSocketBase *base   = SocketBase;
    struct AmiSocketBase *master = base;
    BOOL                  unload_is_safe = FALSE;

    if (base->sb_Master != NULL)
    {
        master = base->sb_Master;

        bsd_child_destroy(base);

        unload_is_safe = bsd_stack_close_release(master);

        if (unload_is_safe)
            AMI_CENSUS_REPORT("bsd-stack-down");
    }

    if (master->sb_Lib.lib_OpenCnt > 0)
        master->sb_Lib.lib_OpenCnt--;

    if (master->sb_Lib.lib_OpenCnt == 0 &&
        (master->sb_Lib.lib_Flags & LIBF_DELEXP) != 0)
        return bsd_lib_expunge(master);

    return NULL;
}

/*
 * A closing opener's drain gate, from bsd_child_close_gate() once the base's
 * own sockets are parked and its bracket is left.  Deciding and counting itself
 * past the gate are one step under sb_Lock, so of two closers whose close paths
 * interleave -- the bracket and the lock both Wait(), which breaks Exec's
 * Forbid -- exactly the later one sees itself last, and nothing is parked
 * after it: a closer parks before its gate and is counted until its release.
 * The last one takes the handoff registry here and flushes it, and drains,
 * under the bracket after the lock is gone.
 */
BOOL bsd_stack_close_gate(struct AmiSocketBase *base, struct MinList *handoffs)
{
    struct AmiSocketBase *master = base->sb_Master;
    BOOL                  last;

    ObtainSemaphore(&master->sb_Lock);
    last = bsd_stack_last_opener(master);
    if (last)
        bsd_handoff_take(master, handoffs);
    master->sb_StackClosing++;
    ReleaseSemaphore(&master->sb_Lock);

    return last;
}

/*
 * The teardown runs with the lock held, and has to: the decrement that reaches
 * zero and the shutdown it triggers are one step.  TRUE when the segment may
 * now unload.
 */
BOOL bsd_stack_close_release(struct AmiSocketBase *master)
{
    BOOL unload_is_safe = FALSE;

    ObtainSemaphore(&master->sb_Lock);
    if (master->sb_StackClosing > 0)
        master->sb_StackClosing--;
    if (master->sb_StackRefs > 0 && --master->sb_StackRefs == 0)
    {
        if (bsd_netstack_shutdown_owned(master) == AMI_NET_OK)
            unload_is_safe = netstack_can_unload();
    }
    ReleaseSemaphore(&master->sb_Lock);

    return unload_is_safe;
}

/*
 * Keep the netstack alive for an asynchronous worker after the opener that
 * launched it is allowed to close. The worker count, not lib_OpenCnt, keeps
 * this segment loaded; this reference is only about the netstack lifetime.
 */
LONG bsd_stack_transient_hold(struct AmiSocketBase *base)
{
    struct AmiSocketBase *master = base;
    LONG                  rc = -1;

    if (master == NULL)
        return -1;

    if (master->sb_Master != NULL)
        master = master->sb_Master;

    ObtainSemaphore(&master->sb_Lock);

    if (netstack_get() != NULL &&
        master->sb_StackRefs != 0 &&
        master->sb_StackRefs != (ULONG)-1 &&
        master->sb_TransientStackRefs != (ULONG)-1)
    {
        master->sb_StackRefs++;
        master->sb_TransientStackRefs++;
        rc = 0;
    }

    ReleaseSemaphore(&master->sb_Lock);
    return rc;
}

VOID bsd_stack_transient_release(struct AmiSocketBase *base)
{
    struct AmiSocketBase *master = base;
    BOOL                  unload_is_safe = FALSE;

    if (master == NULL)
        return;

    if (master->sb_Master != NULL)
        master = master->sb_Master;

    ObtainSemaphore(&master->sb_Lock);

    if (master->sb_TransientStackRefs != 0 && master->sb_StackRefs != 0)
    {
        master->sb_TransientStackRefs--;
        if (--master->sb_StackRefs == 0)
        {
            if (bsd_netstack_shutdown_owned(master) == AMI_NET_OK)
                unload_is_safe = netstack_can_unload();
        }
    }

    ReleaseSemaphore(&master->sb_Lock);

    if (unload_is_safe)
        AMI_CENSUS_REPORT("bsd-stack-down");
}

/*
 * NETCTRL_STACK_HOLD: the library takes its own reference to the stack it is
 * running, so the command that started the network can close its base like any
 * other opener and the network still stands afterwards.
 */
LONG bsd_stack_hold(struct AmiSocketBase *base)
{
    struct AmiSocketBase *master = base;
    LONG                  rc     = 0;

    if (master == NULL)
        return -1;

    if (master->sb_Master != NULL)
        master = master->sb_Master;

    ObtainSemaphore(&master->sb_Lock);

    if (!master->sb_StackHeld)
    {
        if (master->sb_StackRefs == 0 || netstack_get() == NULL)
        {
            rc = -1;
        }
        else
        {
            /* Forbid() as well as the semaphore: every other lib_OpenCnt
               update happens inside bsd_lib_open()/bsd_lib_close(), which Exec
               calls with the task switcher off, and those take no semaphore.
               This is the one that arrives through a vector. */
            Forbid();
            master->sb_StackRefs++;
            master->sb_Lib.lib_OpenCnt++;
            master->sb_StackHeld = TRUE;
            Permit();
        }
    }

    ReleaseSemaphore(&master->sb_Lock);

    return rc;
}

/*
 * NETCTRL_STACK_RELEASE: give the hold back.
 */
LONG bsd_stack_unhold(struct AmiSocketBase *base)
{
    struct AmiSocketBase *master = base;
    LONG                  rc     = 0;

    if (master == NULL)
        return -1;

    if (master->sb_Master != NULL)
        master = master->sb_Master;

    ObtainSemaphore(&master->sb_Lock);

    if (master->sb_StackHeld)
    {
        if (master->sb_StackRefs < 2)
        {
            rc = -1;
        }
        else
        {
            Forbid();                      /* bsd_stack_hold()'s reason */
            master->sb_StackRefs--;
            if (master->sb_Lib.lib_OpenCnt > 0)
                master->sb_Lib.lib_OpenCnt--;
            master->sb_StackHeld = FALSE;
            Permit();

            ami_event(NETEVENT_RELEASE, NETEVENT_NOINDEX,
                      (ULONG)master->sb_Lib.lib_OpenCnt);
        }
    }

    ReleaseSemaphore(&master->sb_Lock);

    return rc;
}

/*
 * NETCTRL_STACK_NOTIFY: sends SIGBREAKF_CTRL_C always, for AmiTCP/AmiTCP_NG
 * compatibility, plus the base's own sb_BreakMask when it is something else.
 * Skips the caller, and a base whose task has exited.
 */
LONG bsd_stack_notify(struct AmiSocketBase *base, ULONG *signalled)
{
    struct AmiSocketBase *master = base;
    struct MinNode       *node;
    ULONG                 n = 0;

    if (master == NULL)
        return -1;

    if (master->sb_Master != NULL)
        master = master->sb_Master;

    ObtainSemaphore(&master->sb_Lock);

    for (node = master->sb_Children.mlh_Head;
         node->mln_Succ != NULL;
         node = node->mln_Succ)
    {
        struct AmiSocketBase *child =
            (struct AmiSocketBase *)((UBYTE *)node -
                                     offsetof(struct AmiSocketBase, sb_Node));

        if (child == base || child->sb_Task == NULL)
            continue;

        bsd_signal_if_alive(child->sb_Task,
                            SIGBREAKF_CTRL_C | child->sb_BreakMask);
        n++;
    }

    ReleaseSemaphore(&master->sb_Lock);

    ami_event(NETEVENT_NOTIFY, NETEVENT_NOINDEX, n);

    if (signalled != NULL)
        *signalled = n;

    return 0;
}

/* Another opener's table, so under Forbid() and not just sb_Lock: its
   resize (socket.c) and its close (bsd_child_close()) swap or retire the
   table under Forbid() alone and free the old one after Permit(), while the
   child is still on sb_Children.  The whole count, not a snapshot of the
   pointer: the free follows the Permit().  At most BSD_MAX_DTABLESIZE reads,
   no Wait().  BSD_FD_BUSY counts, as a socket mid-allocation or mid-close. */
static UWORD bsd_base_sockets(const struct AmiSocketBase *child)
{
    ULONG i;
    UWORD n = 0;

    Forbid();
    if (child->sb_Table != NULL)
    {
        for (i = 0; i < (ULONG)child->sb_TableSize; i++)
        {
            if (child->sb_Table[i] != NULL &&
                child->sb_Table[i] != BSD_FD_RESERVED)
                n++;
        }
    }
    Permit();

    return n;
}

/*
 * What to call an opener in a report.
 */
static VOID bsd_opener_name(const struct Task *task, char *out, LONG size)
{
    const char *name = task->tc_Node.ln_Name;
    LONG        i;

    if (task->tc_Node.ln_Type == NT_PROCESS)
    {
        const struct Process *pr = (const struct Process *)task;

        if (pr->pr_CLI != 0)
        {
            const struct CommandLineInterface *cli = BADDR(pr->pr_CLI);

            if (cli != NULL && cli->cli_CommandName != 0)
            {
                const UBYTE *bstr = BADDR(cli->cli_CommandName);

                /* A BSTR: length byte, then the characters. Empty means the
                   Shell has no command, so the task name is used. */
                if (bstr != NULL && bstr[0] != 0)
                {
                    LONG len   = (LONG)bstr[0];
                    LONG start = 0;
                    LONG j;

                    for (j = 0; j < len; j++)
                    {
                        if (bstr[j + 1] == '/' || bstr[j + 1] == ':')
                            start = j + 1;
                    }

                    len -= start;
                    if (len > size - 1)
                        len = size - 1;

                    for (i = 0; i < len; i++)
                        out[i] = (char)bstr[start + i + 1];
                    out[len] = '\0';
                    return;
                }
            }
        }
    }

    for (i = 0; name != NULL && name[i] != '\0' && i < size - 1; i++)
        out[i] = name[i];
    out[i] = '\0';
}

/*
 * NETSTATUS_OPENERS: the same list, as a table a command can print.
 */
LONG bsd_openers_list(struct AmiSocketBase *base, NetStatusOpener *out,
                      LONG max, LONG *available)
{
    struct AmiSocketBase *master = base;
    struct MinNode       *node;
    LONG                  n     = 0;
    LONG                  total = 0;

    if (master == NULL)
        return -1;

    if (master->sb_Master != NULL)
        master = master->sb_Master;

    ObtainSemaphore(&master->sb_Lock);

    for (node = master->sb_Children.mlh_Head;
         node->mln_Succ != NULL;
         node = node->mln_Succ)
    {
        struct AmiSocketBase *child =
            (struct AmiSocketBase *)((UBYTE *)node -
                                     offsetof(struct AmiSocketBase, sb_Node));

        total++;

        if (n < max)
        {
            NetStatusOpener *o = &out[n++];

            bsd_bzero(o, sizeof(*o));

            o->nso_Task      = (ULONG)child->sb_Task;
            o->nso_BreakMask = child->sb_BreakMask;
            o->nso_Sockets   = bsd_base_sockets(child);

            if (child == base)
                o->nso_Flags |= NETSTATUS_OPENER_SELF;

            if (child->sb_Task == NULL ||
                tx_amiga_exec_task_alive(child->sb_Task) == TX_FALSE)
                o->nso_Flags |= NETSTATUS_OPENER_GONE;
            else
                bsd_opener_name(child->sb_Task, o->nso_Name,
                                (LONG)sizeof(o->nso_Name));
        }
    }

    ReleaseSemaphore(&master->sb_Lock);

    if (available != NULL)
        *available = total;

    return n;
}

ULONG bsd_open_count(struct AmiSocketBase *base)
{
    struct AmiSocketBase *master = base;

    if (master == NULL)
        return 0;

    if (master->sb_Master != NULL)
        master = master->sb_Master;

    return (ULONG)master->sb_Lib.lib_OpenCnt;
}

APTR bsd_lib_expunge(register struct AmiSocketBase *SocketBase __asm("a6"))
{
    struct AmiSocketBase *base = SocketBase;
    APTR                  seglist;
    ULONG                 neg, pos;

    if (base->sb_Master != NULL)
        base = base->sb_Master;

    if (base->sb_Lib.lib_OpenCnt > 0)
    {
        ami_event(NETEVENT_EXPUNGE_DECLINED, NETEVENT_NOINDEX,
                  NETEVENT_EXP_OPEN);
        base->sb_Lib.lib_Flags |= LIBF_DELEXP;
        return NULL;
    }

    if (!netstack_can_unload())
    {
        ami_event(NETEVENT_EXPUNGE_DECLINED, NETEVENT_NOINDEX,
                  (netstack_retained_count() != 0) ? NETEVENT_EXP_RETAINED
                                                   : NETEVENT_EXP_KERNEL);
        base->sb_Lib.lib_Flags |= LIBF_DELEXP;
        return NULL;
    }

    /* A stack that went down after the last close kept its leftovers
       (F-059): gone and quiet now, so they go before the library does. */
    bsd_orphans_reclaim();

#ifdef AMINETXDUO_TCPDEVICE
    if (bsd_tcp_handler_alive())
    {
        ami_event(NETEVENT_EXPUNGE_DECLINED, NETEVENT_NOINDEX,
                  NETEVENT_EXP_TCP);
        base->sb_Lib.lib_Flags |= LIBF_DELEXP;
        return NULL;
    }
#endif

    if (bsd_aam_busy())
    {
        ami_event(NETEVENT_EXPUNGE_DECLINED, NETEVENT_NOINDEX,
                  NETEVENT_EXP_ADDRALLOC);
        base->sb_Lib.lib_Flags |= LIBF_DELEXP;
        return NULL;
    }

    if (bsd_netmon_busy())
    {
        ami_event(NETEVENT_EXPUNGE_DECLINED, NETEVENT_NOINDEX,
                  NETEVENT_EXP_NETMON);
        base->sb_Lib.lib_Flags |= LIBF_DELEXP;
        return NULL;
    }

    /* OpenLibrary enters our Open vector with task switching forbidden, but
       the gates above can wait and temporarily break that exclusion.  An
       opener could have arrived since the first count check.  Make the last
       check and removal from Exec's LibList one indivisible step, before any
       teardown below can wait.  A later OpenLibrary must load a fresh base,
       never one being dismantled. */
    Forbid();
    if (base->sb_Lib.lib_OpenCnt != 0)
    {
        base->sb_Lib.lib_Flags |= LIBF_DELEXP;
        Permit();
        ami_event(NETEVENT_EXPUNGE_DECLINED, NETEVENT_NOINDEX,
                  NETEVENT_EXP_OPEN);
        return NULL;
    }
    Remove((struct Node *)base);
    Permit();

    /*
     * Deregister before anything is freed.  bsd_address_changed() lives in the
     */
    ami_set_address_change_hook(NULL);
    ami_set_second_hook(NULL);
    ami_set_shutdown_hook(NULL);
    bsd_log_hook_exit();
    bsd_master_base = NULL;

    ami_event_unpublish();

    /* Committed: the mark must stop pointing into a base that is about to be
       freed. */
    ami_netstack_health_set_sblock(NULL);

    seglist = base->sb_SegList;
    neg     = base->sb_Lib.lib_NegSize;
    pos     = base->sb_Lib.lib_PosSize;

    ami_netdb_free();

    bsd_runtime_close();

    /* Every retained child points into the segment about to unload. */
    bsd_dead_ring_flush();

    AMI_CENSUS_REPORT("bsd-expunge");

    FreeMem((UBYTE *)base - neg, neg + pos);

    return seglist;
}

APTR bsd_lib_reserved(VOID)
{
    return NULL;
}
