/*
 * ami_millis(), the E-Clock millisecond clock in compat.c.
 *
 * ReadEClock() is a reading the test sets, so a sequence of readings is fed
 * in exactly and the milliseconds that come out are checked against the time
 * that passed.  The rate is NTSC's 715,909 Hz, the rate the A3000 reports.
 *
 * The step back: on an A3000 at 100 MHz ReadEClock() answered one reading
 * BEHIND the one before it, by an amount nobody measured; the test uses one
 * CIA timer period.  The unsigned difference made that a whole 32-bit wrap, and iperf printed 6,007,403 ms for an 8-second transfer
 * (5,999,320 ms of wrap plus 8,083 ms).  The clock must stay monotonic and
 * count only the forward time.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Not <stdlib.h>: on glibc it brings the POSIX struct timeval, and the shim's
   <devices/timer.h> defines the Amiga one under the same tag. */
void *calloc(size_t n, size_t size);
void  free(void *p);

#include <exec/types.h>
#include <exec/execbase.h>
#include <devices/timer.h>
#include <proto/exec.h>
#include <proto/timer.h>

#include "compat.c"

#define HZ          715909UL        /* NTSC E-Clock, as on the A3000 */
#define CIA_PERIOD  65536UL         /* one full CIA timer count      */

static int failures;
static int checks;

static void expect(int ok, const char *what)
{
    checks++;
    if (ok)
        return;
    printf("FAIL %s\n", what);
    failures++;
}

/* ---------------------------------------------------------------- world -- */

struct ExecBase *SysBase;

static struct Device    h_timer;
static struct EClockVal h_clock;
static int              h_forbid;

ULONG ReadEClock(struct EClockVal *dest)
{
    *dest = h_clock;
    return HZ;
}

VOID GetSysTime(struct timeval *dest) { memset(dest, 0, sizeof(*dest)); }

void Forbid(void) { h_forbid++; }
void Permit(void) { h_forbid--; }
void Disable(void) { }
void Enable(void)  { }

void InitSemaphore(struct SignalSemaphore *sem) { memset(sem, 0, sizeof(*sem)); }
void ObtainSemaphore(struct SignalSemaphore *sem)  { sem->ss_NestCount++; }
void ReleaseSemaphore(struct SignalSemaphore *sem) { sem->ss_NestCount--; }

APTR AllocVec(ULONG size, ULONG requirements)
{
    (void)requirements;
    return calloc(1, size);
}

void FreeVec(APTR memory) { free(memory); }

BYTE AllocSignal(LONG signalNum) { (void)signalNum; return 16; }
void FreeSignal(LONG signalNum)  { (void)signalNum; }

BYTE OpenDevice(CONST_STRPTR devName, ULONG unit, struct IORequest *io,
                ULONG flags)
{
    (void)devName;
    (void)unit;
    (void)flags;
    io->io_Device = &h_timer;
    return 0;
}

void CloseDevice(struct IORequest *io) { io->io_Device = NULL; }

/* ------------------------------------------------------------- helpers -- */

/* A clock opened at `lo`: the first ami_millis() reads the base and 0. */
static void clock_start(ULONG lo)
{
    ami_timer_close();
    h_clock.ev_hi = 0UL;
    h_clock.ev_lo = lo;
    expect(ami_millis() == 0UL, "a fresh clock reads 0");
}

/* The milliseconds `ticks` of E-Clock are, truncated, as the counter must
   count them. */
static ULONG ticks_ms(unsigned long long ticks)
{
    return (ULONG)((ticks * 1000ULL) / HZ);
}

/* ---------------------------------------------------------------- tests -- */

/*
 * Forward in 10 ms steps for 8 seconds, with one reading a CIA period behind
 * the one before it a third of the way in.  Every reading must be at least
 * the last one, and the total must be the 8 seconds, not 8 seconds plus a
 * wrap.
 */
static void test_step_back(ULONG start)
{
    const ULONG step  = HZ / 100UL;
    ULONG       prev  = 0UL;
    ULONG       ms    = 0UL;
    ULONG       i;
    int         mono  = 1;
    char        what[96];

    clock_start(start);

    for (i = 1; i <= 800UL; i++)
    {
        h_clock.ev_lo = start + i * step;
        if (i == 270UL)
            h_clock.ev_lo -= CIA_PERIOD + step;     /* behind the last one */
        ms = ami_millis();
        if (ms < prev || ms - prev > 20UL)
            mono = 0;
        prev = ms;
    }

    snprintf(what, sizeof(what),
             "step back from 0x%08lx: every reading moves 0..20 ms",
             (unsigned long)start);
    expect(mono, what);
    snprintf(what, sizeof(what),
             "step back from 0x%08lx: total %lu ms is the 8 s forward",
             (unsigned long)start, (unsigned long)ms);
    expect(ms == ticks_ms(800ULL * step), what);
}

/* The reading stays behind for several calls, as it does until the rollover
   is counted, then catches up: no time from the lagging reads, none lost. */
static void test_step_back_held(VOID)
{
    ULONG ms;
    ULONG prev;
    ULONG k;
    int   mono = 1;

    clock_start(0x40000000UL);

    h_clock.ev_lo = 0x40000000UL + HZ;              /* 1 s */
    prev = ami_millis();
    expect(prev == 1000UL, "1 s forward is 1000 ms");

    for (k = 1; k <= 5UL; k++)
    {
        h_clock.ev_lo = 0x40000000UL + HZ - CIA_PERIOD + k * 100UL;
        ms = ami_millis();
        if (ms != prev)
            mono = 0;
    }
    expect(mono, "readings behind the last one add no time");

    h_clock.ev_lo = 0x40000000UL + 2UL * HZ;        /* 2 s */
    expect(ami_millis() == 2000UL, "after the lag the clock reads 2000 ms");
}

/* A real wrap: ev_lo passes 0xFFFFFFFF going forward and is still counted. */
static void test_wrap(VOID)
{
    const ULONG step  = HZ / 50UL;                  /* 20 ms */
    const ULONG start = 0xFFFFFFFFUL - 50UL * step; /* 1 s before the wrap */
    ULONG       ms    = 0UL;
    ULONG       prev  = 0UL;
    ULONG       i;
    int         mono  = 1;

    clock_start(start);

    for (i = 1; i <= 150UL; i++)                    /* 3 s, across the wrap */
    {
        h_clock.ev_lo = start + i * step;
        ms = ami_millis();
        if (ms < prev || ms - prev > 21UL)
            mono = 0;
        prev = ms;
    }

    expect(h_clock.ev_lo < start, "the reading wrapped");
    expect(mono, "across the wrap every reading moves 0..21 ms");
    expect(ms == ticks_ms(150ULL * step), "across the wrap the total is 3 s");
}

/* Calls an hour apart are forward time, though the difference is past the
   signed half of 32 bits (~50 minutes at 715,909 Hz). */
static void test_hour_gap(VOID)
{
    const unsigned long long hour = 3600ULL * HZ;

    clock_start(0x10000000UL);

    h_clock.ev_lo = (ULONG)(0x10000000ULL + hour);
    expect(ami_millis() == 3600000UL, "a call an hour later reads 3,600,000 ms");
}

/* The predicate the tick service, tls.library and ami_millis() share. */
static void test_behind(VOID)
{
    expect(!ami_eclock_behind(1000UL, 1000UL, HZ), "the same reading is not behind");
    expect(ami_eclock_behind(1000UL, 999UL, HZ), "one tick back is behind");
    expect(ami_eclock_behind(0x80000000UL, 0x80000000UL - CIA_PERIOD, HZ),
           "a CIA period back is behind");
    expect(ami_eclock_behind(0x80000000UL, 0x80000000UL - (HZ - 1UL), HZ),
           "just under one second back is behind");
    expect(!ami_eclock_behind(0x80000000UL, 0x80000000UL - HZ, HZ),
           "one second back is forward time across a wrap");
    expect(ami_eclock_behind(0x00000010UL, 0xFFFFFFF0UL, HZ),
           "a step back across 0 is behind");
    expect(!ami_eclock_behind(0xFFFFFFF0UL, 0x00000010UL, HZ),
           "forward across 0 is not behind");
    expect(!ami_eclock_behind(0x10000000UL, 0x10000000UL + 0x90000000UL, HZ),
           "past the signed half forward is not behind");
}

int main(void)
{
    test_behind();
    test_step_back(0x00001000UL);
    test_step_back(0x7FFF0000UL);
    test_step_back(0xFFFF8000UL);       /* the wrap inside the run */
    test_step_back_held();
    test_wrap();
    test_hour_gap();

    expect(h_forbid == 0, "every Forbid() has its Permit()");

    printf("compat_clock checks=%d failures=%d\n", checks, failures);

    return failures == 0 ? 0 : 1;
}
