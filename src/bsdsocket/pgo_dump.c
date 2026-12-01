/*
 * pgo_dump.c -- write the profile of an AMINETXDUO_PGO=GENERATE build.
 *
 * Compiled only into a GENERATE build.  Every object of the library is built
 * with -fprofile-arcs -fprofile-info-section=gcov_info: gcc counts each arc
 * in place and puts a pointer to the object's gcov_info into the gcov_info
 * section, and emits no constructor and no exit hook.  The library has no C
 * startup and no stdio, so libgcov's own dump at exit() cannot run.  This
 * file walks the section, which the linker bounds with __start_gcov_info and
 * __stop_gcov_info, and lets __gcov_info_to_gcda() turn each entry into the
 * bytes of a .gcda file, written here through dos.library.
 *
 * bsd_pgo_dump() runs when the stack shuts down (library.c), so a training
 * run is: start the stack, run the workload, NetShutdown.  The files go to
 * AMINETXDUO_PGO_OUT (RAM:anxpgo by default; RAM: keeps long names, FFS
 * without long names keeps 30 characters and they would collide).
 *
 * The name of each file is the one -fprofile-use=<dir>
 * -fprofile-prefix-path=<build dir> looks for: the object's path below the
 * build directory with every '/' made '#'.
 *
 * Only arc counters: -fprofile-generate's value profilers call calloc(), and
 * the library has no C runtime and is entered from any task.
 */

/* First: it orders the ThreadX and Exec headers, which both define VOID. */
#include "bsdsocket_internal.h"

#include <exec/memory.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <string.h>

#ifndef AMINETXDUO_PGO_OUT
#define AMINETXDUO_PGO_OUT "RAM:anxpgo"
#endif

/* libgcov is built for the stack calling convention and this tree for
   -mregparm=3, so the call into __gcov_info_to_gcda() and its three calls
   back are all __stkparm__.  The declaration is ours, not <gcov.h>'s, which
   says nothing about the convention.  Without it the arguments arrive in
   registers that libgcov does not read, and the first entry crashes the
   task that shuts the stack down. */
#define PGO_STK __attribute__((__stkparm__))

struct gcov_info;
typedef void  (*PgoFilenameFn)(const char *name, void *arg) PGO_STK;
typedef void  (*PgoDumpFn)(const void *data, unsigned length, void *arg) PGO_STK;
typedef void *(*PgoAllocateFn)(unsigned length, void *arg) PGO_STK;
void __gcov_info_to_gcda(const struct gcov_info *info, PgoFilenameFn filename,
                         PgoDumpFn dump, PgoAllocateFn allocate,
                         void *arg) PGO_STK;

extern const struct gcov_info *const __start_gcov_info[];
extern const struct gcov_info *const __stop_gcov_info[];

/* Each gcov_info names libgcov's __gcov_merge_add() as the merge function of
   its arc counters, which adds a run's counts to an existing file's.  That
   needs __gcov_read_counter(), and libgcov keeps it in _gcov.o with the
   whole file driver: stdio, atexit() and exit().  This dump writes each file
   anew and never merges, so it is never called; this definition keeps
   _gcov.o out of the library. */
long long __gcov_read_counter(void) PGO_STK;  /* gcov_type */
long long __gcov_read_counter(void)
{
    return 0;
}

/* __gcov_info_to_gcda() calls abort() on a gcov_info it cannot read.  libc's
   abort() ends in exit() and _exit(), which a library without C startup does
   not have; this one stops the calling task. */
void abort(void) __attribute__((noreturn)) PGO_STK;
void abort(void)
{
    AMI_WARN("bsdsocket: PGO dump aborted");
    for (;;)
        Wait(0);
}

typedef struct PgoDump
{
    BPTR  pd_File;
    ULONG pd_Files;
    ULONG pd_Bytes;
    ULONG pd_Failed;
} PgoDump;

static void pgo_filename(const char *name, void *arg) PGO_STK;
static void pgo_filename(const char *name, void *arg)
{
    static const char prefix[] = AMINETXDUO_PGO_PREFIX;
    static const char outdir[] = AMINETXDUO_PGO_OUT;
    PgoDump *pd = (PgoDump *)arg;
    char path[256];
    size_t len = sizeof(outdir) - 1;
    const char *rel = name;
    size_t i;

    if (strncmp(name, prefix, sizeof(prefix) - 1) == 0)
        rel = name + sizeof(prefix) - 1;
    while (*rel == '/')
        rel++;

    memcpy(path, outdir, len);
    if (len > 0 && path[len - 1] != ':')
        path[len++] = '/';
    for (i = 0; rel[i] != '\0' && len < sizeof(path) - 1; i++)
        path[len++] = (rel[i] == '/') ? '#' : rel[i];
    path[len] = '\0';

    pd->pd_File = Open((CONST_STRPTR)path, MODE_NEWFILE);
    if (pd->pd_File == 0)
        pd->pd_Failed++;
}

static void pgo_write(const void *data, unsigned length, void *arg) PGO_STK;
static void pgo_write(const void *data, unsigned length, void *arg)
{
    PgoDump *pd = (PgoDump *)arg;

    if (pd->pd_File != 0 && Write(pd->pd_File, (APTR)data, (LONG)length) == (LONG)length)
        pd->pd_Bytes += length;
}

/* Used only for value-profile counters, which this build does not have. */
static void *pgo_allocate(unsigned length, void *arg) PGO_STK;
static void *pgo_allocate(unsigned length, void *arg)
{
    (void)arg;
    return AllocVec(length, MEMF_ANY | MEMF_CLEAR);
}

VOID bsd_pgo_dump(VOID)
{
    PgoDump pd = { 0 };
    const struct gcov_info *const *info;
    BPTR lock;

    /* dos.library needs a process, as in loghook.c. */
    if (DOSBase == NULL || FindTask(NULL)->tc_Node.ln_Type != NT_PROCESS)
    {
        AMI_WARN("bsdsocket: PGO profile not written: not called from a process");
        return;
    }

    lock = Lock((CONST_STRPTR)AMINETXDUO_PGO_OUT, ACCESS_READ);
    if (lock == 0)
        lock = CreateDir((CONST_STRPTR)AMINETXDUO_PGO_OUT);
    if (lock != 0)
        UnLock(lock);

    for (info = __start_gcov_info; info < __stop_gcov_info; info++)
    {
        pd.pd_File = 0;
        __gcov_info_to_gcda(*info, pgo_filename, pgo_write, pgo_allocate, &pd);
        if (pd.pd_File != 0)
        {
            Close(pd.pd_File);
            pd.pd_Files++;
        }
    }

    AMI_WARN("bsdsocket: PGO profile: %lu files, %lu bytes, %lu failed, in "
             AMINETXDUO_PGO_OUT, pd.pd_Files, pd.pd_Bytes, pd.pd_Failed);
}
