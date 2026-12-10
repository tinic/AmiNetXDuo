/*
 * ami_pgo_dump.c -- write the profile of an AMINETXDUO_PGO=GENERATE image.
 *
 * One copy of this file is linked into every image that is profiled:
 * bsdsocket.library, tls.library, the SANA-II devices and httpd (the CMake
 * function aminetxduo_pgo_image() adds it).  In a GENERATE build every object of the
 * image is compiled with -fprofile-arcs -fprofile-info-section=gcov_info: gcc
 * counts each arc in place and puts a pointer to the object's gcov_info into
 * the gcov_info section, and emits no constructor and no exit hook.  None of
 * these images has a C startup or stdio, so libgcov's own dump at exit()
 * cannot run.  ami_pgo_dump() walks the section, which the linker bounds with
 * __start_gcov_info and __stop_gcov_info, and lets __gcov_info_to_gcda() turn
 * each entry into the bytes of a .gcda file.
 *
 * WHEN.  The image calls AMI_PGO_DUMP() at a point where it is idle and the
 * caller is a process, because the file is written through dos.library:
 * bsdsocket.library when the stack has shut down, tls.library and a device
 * when their last opener closes, httpd when it exits.  A caller that is a
 * plain task writes nothing.  Each dump writes the counts since the image was
 * loaded and replaces the file of the dump before it.
 *
 * WHERE.  ONE file per image, AMINETXDUO_PGO_OUT/<image>.pgo, not one file
 * per object: an object's path below the build directory is over 107
 * characters for nx_secure, which no AmigaDOS file name holds, and two images
 * that link the same archive member would write the same name.  The file is a
 * stream of records, every number big-endian:
 *
 *     "ANXPGO1\n"
 *     'NAME' length  the object's .gcda path below the build directory
 *     'DATA' length  bytes of that .gcda file, in as many records as
 *                    libgcov made calls
 *     'END ' number of objects
 *
 * tools/pgo-summary.py turns the streams of one training run into the
 * directory of .gcda files that AMINETXDUO_PGO=USE reads.
 *
 * In a USE build the function is empty.  It exists there so that the call is
 * the same call in both builds: a call that is in one and not in the other
 * gives the calling function two different flow graphs, and gcc then drops
 * that function's profile.  In a build without PGO neither the call nor this
 * file is there (include/aminetxduo/pgo.h).
 *
 * Only arc counters: -fprofile-generate's value profilers call calloc().
 *
 * Self-contained on purpose: no global SysBase or DOSBase, no C library, no
 * logging, so that it links into any of the images the same way.
 *
 * SPDX-License-Identifier: MIT
 */

#include "aminetxduo/pgo.h"

#ifdef AMINETXDUO_PGO_GENERATE

#include <exec/types.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/dos.h>

#ifndef AMINETXDUO_PGO_OUT
#define AMINETXDUO_PGO_OUT "RAM:anxpgo"
#endif
#ifndef AMINETXDUO_PGO_IMAGE
#error "AMINETXDUO_PGO_IMAGE names the image; aminetxduo_pgo_image() sets it"
#endif

/* libgcov is built for the stack calling convention and this tree for
   -mregparm=3, so the call into __gcov_info_to_gcda() and its three calls
   back are all __stkparm__.  The declaration is ours, not <gcov.h>'s, which
   says nothing about the convention.  Without it the arguments arrive in
   registers that libgcov does not read, and the first entry crashes the
   task that asked for the dump. */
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
   _gcov.o out of the image. */
long long __gcov_read_counter(void) PGO_STK;  /* gcov_type */
long long __gcov_read_counter(void)
{
    return 0;
}

/* __gcov_info_to_gcda() calls abort() on a gcov_info it cannot read.  libc's
   abort() ends in exit() and _exit(), which an image without C startup does
   not have; this one stops the calling task. */
void abort(void) __attribute__((noreturn)) PGO_STK;
void abort(void)
{
    struct ExecBase *SysBase = *(struct ExecBase **)4UL;

    for (;;)
        Wait(0);
}

#define PGO_TAG(a, b, c, d) \
    (((ULONG)(a) << 24) | ((ULONG)(b) << 16) | ((ULONG)(c) << 8) | (ULONG)(d))

/* Static: a Close() runs on its caller's stack, 4 KB for a Shell command.
   pgo_busy keeps a second caller out of it. */
typedef struct PgoDump
{
    struct DosLibrary *pd_Dos;
    BPTR               pd_File;
    ULONG              pd_Used;
    ULONG              pd_Objects;
    UBYTE              pd_Buf[4096];
} PgoDump;

static PgoDump pgo_state;
static UBYTE   pgo_busy;

static void pgo_flush(PgoDump *pd)
{
    struct DosLibrary *DOSBase = pd->pd_Dos;

    if (pd->pd_Used != 0)
        (void)Write(pd->pd_File, pd->pd_Buf, (LONG)pd->pd_Used);
    pd->pd_Used = 0;
}

static void pgo_put(PgoDump *pd, const UBYTE *p, ULONG n)
{
    while (n != 0)
    {
        if (pd->pd_Used == sizeof(pd->pd_Buf))
            pgo_flush(pd);
        pd->pd_Buf[pd->pd_Used++] = *p++;
        n--;
    }
}

static void pgo_put32(PgoDump *pd, ULONG v)
{
    UBYTE b[4];

    b[0] = (UBYTE)(v >> 24);
    b[1] = (UBYTE)(v >> 16);
    b[2] = (UBYTE)(v >> 8);
    b[3] = (UBYTE)v;
    pgo_put(pd, b, 4);
}

static void pgo_filename(const char *name, void *arg) PGO_STK;
static void pgo_filename(const char *name, void *arg)
{
    static const char prefix[] = AMINETXDUO_PGO_PREFIX;
    PgoDump    *pd  = (PgoDump *)arg;
    const char *rel = name;
    ULONG       i;

    for (i = 0; prefix[i] != '\0' && name[i] == prefix[i]; i++)
        ;
    if (prefix[i] == '\0')
        rel = name + i;
    while (*rel == '/')
        rel++;
    for (i = 0; rel[i] != '\0'; i++)
        ;

    pgo_put32(pd, PGO_TAG('N', 'A', 'M', 'E'));
    pgo_put32(pd, i);
    pgo_put(pd, (const UBYTE *)rel, i);
    pd->pd_Objects++;
}

static void pgo_write(const void *data, unsigned length, void *arg) PGO_STK;
static void pgo_write(const void *data, unsigned length, void *arg)
{
    PgoDump *pd = (PgoDump *)arg;

    pgo_put32(pd, PGO_TAG('D', 'A', 'T', 'A'));
    pgo_put32(pd, (ULONG)length);
    pgo_put(pd, (const UBYTE *)data, (ULONG)length);
}

/* Used only for value-profile counters, which this build does not have. */
static void *pgo_allocate(unsigned length, void *arg) PGO_STK;
static void *pgo_allocate(unsigned length, void *arg)
{
    struct ExecBase *SysBase = *(struct ExecBase **)4UL;

    (void)arg;
    return AllocVec(length, MEMF_ANY | MEMF_CLEAR);
}

void ami_pgo_dump(void)
{
    static const char dir[]  = AMINETXDUO_PGO_OUT;
    static const char file[] = AMINETXDUO_PGO_OUT "/" AMINETXDUO_PGO_IMAGE ".pgo";
    struct ExecBase   *SysBase = *(struct ExecBase **)4UL;
    struct DosLibrary *DOSBase;
    PgoDump           *pd = &pgo_state;
    const struct gcov_info *const *info;
    BOOL  mine;
    BPTR  lock;

    /* dos.library needs a process. */
    if (FindTask(NULL)->tc_Node.ln_Type != NT_PROCESS)
        return;

    Forbid();
    mine = (BOOL)(pgo_busy == 0);
    if (mine)
        pgo_busy = 1;
    Permit();
    if (!mine)
        return;

    DOSBase = (struct DosLibrary *)OpenLibrary((CONST_STRPTR)"dos.library", 36);
    if (DOSBase != NULL)
    {
        lock = Lock((CONST_STRPTR)dir, ACCESS_READ);
        if (lock == 0)
            lock = CreateDir((CONST_STRPTR)dir);
        if (lock != 0)
            UnLock(lock);

        pd->pd_Dos     = DOSBase;
        pd->pd_Used    = 0;
        pd->pd_Objects = 0;
        pd->pd_File    = Open((CONST_STRPTR)file, MODE_NEWFILE);
        if (pd->pd_File != 0)
        {
            pgo_put(pd, (const UBYTE *)"ANXPGO1\n", 8);
            for (info = __start_gcov_info; info < __stop_gcov_info; info++)
                __gcov_info_to_gcda(*info, pgo_filename, pgo_write,
                                    pgo_allocate, pd);
            pgo_put32(pd, PGO_TAG('E', 'N', 'D', ' '));
            pgo_put32(pd, pd->pd_Objects);
            pgo_flush(pd);
            Close(pd->pd_File);
        }
        CloseLibrary((struct Library *)DOSBase);
    }

    pgo_busy = 0;
}

#else /* a USE build */

void ami_pgo_dump(void)
{
}

#endif
