/*
 * CpuFree -- how much of the CPU a transfer leaves over.
 *
 *   CpuFree [SECS/N/K] [PRI/N/K]
 *
 * Runs at priority -127 (or PRI, for checking the method against a second
 * copy at a higher one) for SECS seconds (10) and counts how many fixed
 * blocks of work it gets through.  Nothing else on the machine runs below
 * that priority, so it gets exactly the time nobody else wanted.  Run it once
 * on an idle machine and once beside the transfer, for the same SECS:
 *
 *     free = blocks(loaded) / blocks(idle)
 *     CPU ms per MB = (1 - free) * 1000 / (MB per second moved)
 *
 * The idle run IS the calibration, so no number here depends on how fast one
 * block is.  Two idle runs must agree before a loaded one means anything.
 *
 * While it runs the machine never idles.  Under Emu68 that keeps the ARM
 * core out of its wait-for-interrupt, which is the same for every arm of a
 * comparison but is not the machine an idle user has.
 *
 * Output is one key=value line.
 *
 * SPDX-License-Identifier: MIT
 */

#include <exec/types.h>
#include <exec/tasks.h>
#include <dos/dos.h>
#include <dos/rdargs.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/timer.h>

#include "aminetxduo/compat.h"

/* Printf() wants CONST_STRPTR, an unsigned char pointer. */
#define P(fmt, ...) Printf((CONST_STRPTR)(fmt), ##__VA_ARGS__)

extern struct Device *TimerBase;        /* src/common/compat.c owns it */

static const char version_tag[] __attribute__((used)) =
    "$VER: CpuFree 1.0 (8.12.2026)";

/* One block.  volatile, so the loop is the loop that was written. */
#define CPUFREE_BLOCK 20000UL

static ULONG cpufree_block(void)
{
    volatile ULONG x = 0;
    ULONG          i;

    for (i = 0; i < CPUFREE_BLOCK; i++)
        x += i;
    return x;
}

int main(void)
{
    struct RDArgs     *rda;
    LONG               args[2] = { 0, 0 };
    LONG               pri = -127;
    ULONG              start, ms;
    ULONG              secs = 10;
    ULONG              blocks = 0;
    BYTE               old;

    rda = ReadArgs((CONST_STRPTR)"SECS/N/K,PRI/N/K", args, NULL);
    if (rda == NULL)
    {
        PrintFault(IoErr(), (CONST_STRPTR)"CpuFree");
        return RETURN_ERROR;
    }
    if (args[0] != 0 && *(LONG *)args[0] > 0)
        secs = (ULONG)*(LONG *)args[0];
    if (args[1] != 0)
        pri = *(LONG *)args[1];
    if (pri < -127) pri = -127;
    if (pri > 5)    pri = 5;
    FreeArgs(rda);

    start = ami_millis();               /* opens timer.device, sets TimerBase */
    if (TimerBase == NULL)
    {
        P("cpufree_error=timer\n");
        return RETURN_FAIL;
    }

    /* The clock starts BEFORE the priority drops.  SetTaskPri() does not
       return while anything above the new priority wants the CPU, so a start
       taken after it begins when the load has ended, and the run then counts
       an idle machine: a copy at -127 beside a copy at 0 read 100 % free.
       The time is also read before each block, not after, so that a run
       which got nothing counts nothing. */
    start = ami_millis();
    old = SetTaskPri(FindTask(NULL), pri);
    for (;;)
    {
        ms = ami_millis() - start;
        if (ms >= secs * 1000UL)
            break;
        (void)cpufree_block();
        blocks++;
    }
    SetTaskPri(FindTask(NULL), old);

    P("cpufree_blocks=%lu cpufree_ms=%lu cpufree_pri=%ld\n", blocks, ms, pri);
    return RETURN_OK;
}
