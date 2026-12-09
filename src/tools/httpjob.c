/*
 * /run and /jobs.  See httpjob.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "httpjob.h"

#include <dos/dosextens.h>
#include <dos/dostags.h>
#include <exec/execbase.h>

#include <string.h>

#define HTTP_JOB_SLOTS      (HTTP_JOB_LIVE_MAX + HTTP_JOB_KEEP)
#define HTTP_JOB_RUNNER_STACK   16384UL
/* What a command gets: the Shell default is 4 KB, and this is what /shell
   gives its commands too. */
#define HTTP_JOB_CMD_STACK      16384UL
/* When shutdown says it is still waiting, in fiftieths. */
#define HTTP_JOB_WARN_TICKS     500L

extern struct ExecBase *SysBase;

static HttpJob *job_slot[HTTP_JOB_SLOTS];
static ULONG    job_serial;

static VOID job_hex(char *o, ULONG v)
{
    static const char hex[] = "0123456789abcdef";
    UWORD i;

    for (i = 0; i < 8; i++)
        o[i] = hex[(v >> (28U - i * 4U)) & 15U];
    o[8] = '\0';
}

static VOID job_name(char *dst, ULONG cap, const char *a, ULONG id)
{
    char  num[12];
    char *p = &num[sizeof(num) - 1];
    ULONG used = 0;

    *p = '\0';
    do
    {
        *--p = (char)('0' + (int)(id % 10UL));
        id /= 10UL;
    } while (id != 0UL);

    while (*a != '\0' && used + 1UL < cap)
        dst[used++] = *a++;
    while (*p != '\0' && used + 1UL < cap)
        dst[used++] = *p++;
    dst[used] = '\0';
}

/* ---------------------------------------------------------------- runner -- */

static VOID job_runner(VOID)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    struct CommandLineInterface *cli;
    struct TagItem  tags[4];
    struct Task    *parent;
    HttpJob        *j;
    LONG            rc;

    /* The parent fills tc_UserData and then signals. */
    (VOID)Wait(SIGF_SINGLE);

    j = (HttpJob *)me->pr_Task.tc_UserData;
    if (j == NULL)
        return;

    cli = Cli();
    if (cli != NULL)
        cli->cli_DefaultStack = HTTP_JOB_CMD_STACK / 4UL;

    /* No DOS requesters: nobody at the far end of the network can answer
       "Please insert volume" on this screen.  /shell does the same. */
    me->pr_WindowPtr = (APTR)-1;

    tags[0].ti_Tag = SYS_Input;     tags[0].ti_Data = (ULONG)j->in;
    tags[1].ti_Tag = SYS_Output;    tags[1].ti_Data = (ULONG)j->out;
    tags[2].ti_Tag = SYS_UserShell; tags[2].ti_Data = TRUE;
    tags[3].ti_Tag = TAG_END;       tags[3].ti_Data = 0;

    rc = SystemTagList((CONST_STRPTR)j->cmd, tags);
    j->err = (rc == -1L) ? IoErr() : 0L;
    j->rc  = rc;

    Close(j->in);
    Close(j->out);

    /* fin is published last and nothing in the record is read after it. */
    parent = j->parent;
    j->fin = 1;
    Signal(parent, SIGBREAKF_CTRL_E);
}

static BOOL job_runner_alive(const HttpJob *j)
{
    return (BOOL)(j->task != NULL &&
                  FindTask((CONST_STRPTR)j->name) == j->task);
}

/* ---------------------------------------------------------------- the API -- */

static ULONG job_live(VOID)
{
    ULONG n = 0;
    ULONG i;

    for (i = 0; i < HTTP_JOB_SLOTS; i++)
        if (job_slot[i] != NULL && !job_slot[i]->fin)
            n++;

    return n;
}

static VOID job_free(ULONG i)
{
    HttpJob *j = job_slot[i];

    (VOID)DeleteFile((CONST_STRPTR)j->file);
    if (j->infile[0] != '\0')
        (VOID)DeleteFile((CONST_STRPTR)j->infile);
    ami_free(j);
    job_slot[i] = NULL;
}

static BOOL job_can_free(const HttpJob *j)
{
    return (BOOL)(j->fin && j->clock.state != HTTP_JOB_RUNNING &&
                  j->readers == 0 && !job_runner_alive(j));
}

HttpJob *http_job_start(const char *cmd, const char *infile, BPTR dir,
                        ULONG timeout_ms, const char **why, ULONG *status)
{
    struct TagItem  tags[6];
    struct Process *proc;
    HttpJob        *j;
    ULONG           slot;
    ULONG           len = 0;
    char            hex[9];

    *status = 503;

    if (job_live() >= (ULONG)HTTP_JOB_LIVE_MAX)
    {
        *why = "4 commands are running already";
        goto refuse;
    }

    while (cmd[len] != '\0')
        len++;
    if (len == 0UL || len >= (ULONG)HTTP_JOB_CMD_MAX)
    {
        *why = (len == 0UL) ? "no command line" : "the command line is too long";
        *status = (len == 0UL) ? 400 : 413;
        goto refuse;
    }

    http_job_poll();
    for (slot = 0; slot < HTTP_JOB_SLOTS; slot++)
        if (job_slot[slot] == NULL)
            break;
    if (slot == HTTP_JOB_SLOTS)
    {
        *why = "every job slot is in use";
        goto refuse;
    }

    j = (HttpJob *)ami_alloc(sizeof(*j));
    if (j == NULL)
    {
        *why = "no memory for a job";
        goto refuse;
    }

    j->id = ++job_serial;
    memcpy(j->cmd, cmd, (size_t)len + 1U);

    /* Two httpd can run at once (the installed one and a test one), so the
       file name carries this process as well as the job. */
    job_hex(hex, (ULONG)FindTask(NULL));
    job_name(j->name, sizeof(j->name), "httpd job ", j->id);
    tool_copy_string(j->file, sizeof(j->file), "T:httpd-");
    {
        ULONG n = 0;

        while (j->file[n] != '\0')
            n++;
        tool_copy_string(&j->file[n], sizeof(j->file) - n, hex);
        n += 8;
        job_name(&j->file[n], sizeof(j->file) - n, "-", j->id);
    }

    /* Made empty and closed, then opened shared: a NEWFILE handle locks
       other openers out, and GET /jobs/<id> reads while the job writes. */
    j->out = Open((CONST_STRPTR)j->file, MODE_NEWFILE);
    if (j->out != (BPTR)0)
    {
        Close(j->out);
        j->out = Open((CONST_STRPTR)j->file, MODE_READWRITE);
    }
    /* NIL: unless the request sent input: a command that reads its input
       then sees end of file and never waits for a keyboard. */
    j->in = Open((CONST_STRPTR)((infile != NULL) ? infile : "NIL:"),
                 MODE_OLDFILE);

    if (j->out == (BPTR)0 || j->in == (BPTR)0)
    {
        if (j->out != (BPTR)0)
            Close(j->out);
        if (j->in != (BPTR)0)
            Close(j->in);
        (VOID)DeleteFile((CONST_STRPTR)j->file);
        ami_free(j);
        *why = "cannot open the job's files in T:";
        goto refuse;
    }

    j->parent = FindTask(NULL);
    j->clock.start   = ami_millis();
    j->clock.timeout = timeout_ms;

    tags[0].ti_Tag = NP_Entry;     tags[0].ti_Data = (ULONG)job_runner;
    tags[1].ti_Tag = NP_Name;      tags[1].ti_Data = (ULONG)j->name;
    tags[2].ti_Tag = NP_StackSize; tags[2].ti_Data = HTTP_JOB_RUNNER_STACK;
    tags[3].ti_Tag = NP_Cli;       tags[3].ti_Data = TRUE;
    tags[4].ti_Tag = (dir != (BPTR)0) ? NP_CurrentDir : TAG_IGNORE;
    tags[4].ti_Data = (ULONG)dir;
    tags[5].ti_Tag = TAG_END;      tags[5].ti_Data = 0;

    proc = CreateNewProc(tags);
    if (proc == NULL)
    {
        Close(j->out);
        Close(j->in);
        (VOID)DeleteFile((CONST_STRPTR)j->file);
        ami_free(j);
        *why = "cannot start a process";
        goto refuse;
    }

    j->task = (struct Task *)proc;
    job_slot[slot] = j;
    if (infile != NULL)
        tool_copy_string(j->infile, sizeof(j->infile), infile);

    proc->pr_Task.tc_UserData = (APTR)j;
    Signal((struct Task *)proc, SIGF_SINGLE);
    return j;

refuse:
    if (dir != (BPTR)0)
        UnLock(dir);
    return NULL;
}

ULONG http_job_break(HttpJob *j)
{
    struct Node *n;
    ULONG        hit = 0;
    UWORD        list;

    if (j->fin)
        return 0;

    /* The System() Shell and the command in it write to the job's output,
       and nothing else does: that, not a name, is what finds them. */
    Forbid();
    for (list = 0; list < 2; list++)
    {
        struct List *l = (list == 0) ? &SysBase->TaskReady
                                     : &SysBase->TaskWait;

        for (n = l->lh_Head; n->ln_Succ != NULL; n = n->ln_Succ)
        {
            if (n->ln_Type == NT_PROCESS &&
                ((struct Process *)n)->pr_COS == j->out)
            {
                Signal((struct Task *)n, SIGBREAKF_CTRL_C);
                hit++;
            }
        }
    }
    Permit();

    return hit;
}

VOID http_job_poll(VOID)
{
    ULONG now = ami_millis();
    ULONG settled = 0;
    ULONG i;

    for (i = 0; i < HTTP_JOB_SLOTS; i++)
    {
        HttpJob *j = job_slot[i];

        if (j == NULL)
            continue;

        switch (http_job_step(&j->clock, now, (int)j->fin, j->rc))
        {
            case HTTP_JOB_STEP_BREAK:
                (VOID)http_job_break(j);
                break;
            case HTTP_JOB_STEP_SETTLED:
                j->end_ms = now;
                break;
            default:
                break;
        }

        if (j->clock.state != HTTP_JOB_RUNNING)
            settled++;
    }

    /* Oldest first, which is slot order only by accident, so by id. */
    for (;;)
    {
        ULONG oldest = HTTP_JOB_SLOTS;

        for (i = 0; i < HTTP_JOB_SLOTS; i++)
        {
            HttpJob *j = job_slot[i];

            if (j == NULL || !job_can_free(j))
                continue;

            if (j->forget || ((now - j->end_ms) & 0xffffffffUL) >= HTTP_JOB_KEEP_MS)
            {
                job_free(i);
                settled--;
                continue;
            }

            if (oldest == HTTP_JOB_SLOTS || j->id < job_slot[oldest]->id)
                oldest = i;
        }

        if (settled <= (ULONG)HTTP_JOB_KEEP || oldest == HTTP_JOB_SLOTS)
            break;
        job_free(oldest);
        settled--;
    }
}

HttpJob *http_job_find(ULONG id)
{
    ULONG i;

    for (i = 0; i < HTTP_JOB_SLOTS; i++)
        if (job_slot[i] != NULL && job_slot[i]->id == id)
            return job_slot[i];

    return NULL;
}

HttpJob *http_job_at(ULONG at)
{
    HttpJob *best = NULL;
    ULONG    floor = 0;
    ULONG    k;
    ULONG    i;

    /* The at-th smallest id: twelve slots, so a selection is cheap. */
    for (k = 0; k <= at; k++)
    {
        best = NULL;
        for (i = 0; i < HTTP_JOB_SLOTS; i++)
        {
            HttpJob *j = job_slot[i];

            if (j != NULL && j->id > floor && (best == NULL || j->id < best->id))
                best = j;
        }
        if (best == NULL)
            return NULL;
        floor = best->id;
    }

    return best;
}

VOID http_job_hold(HttpJob *j)
{
    j->readers++;
}

VOID http_job_release(ULONG id)
{
    HttpJob *j = http_job_find(id);

    if (j != NULL && j->readers > 0)
        j->readers--;
}

VOID http_job_forget(HttpJob *j)
{
    j->forget = 1;
}

ULONG http_job_seconds(const HttpJob *j)
{
    ULONG end = (j->clock.state == HTTP_JOB_RUNNING) ? ami_millis() : j->end_ms;

    return ((end - j->clock.start) & 0xffffffffUL) / 1000UL;
}

VOID http_job_shutdown(VOID)
{
    LONG  waited = 0;
    BOOL  warned = FALSE;
    ULONG i;

    for (i = 0; i < HTTP_JOB_SLOTS; i++)
        if (job_slot[i] != NULL)
            (VOID)http_job_break(job_slot[i]);

    for (;;)
    {
        BOOL pending = FALSE;

        for (i = 0; i < HTTP_JOB_SLOTS; i++)
        {
            HttpJob *j = job_slot[i];

            if (j == NULL)
                continue;
            if (j->fin && !job_runner_alive(j))
                job_free(i);
            else
                pending = TRUE;
        }

        if (!pending)
            break;

        Delay(5);
        waited += 5;

        /* Again now and then: a Shell between two commands of a script
           takes the next one and needs its own Ctrl-C. */
        if ((waited % 50L) == 0L)
            for (i = 0; i < HTTP_JOB_SLOTS; i++)
                if (job_slot[i] != NULL)
                    (VOID)http_job_break(job_slot[i]);

        if (!warned && waited >= HTTP_JOB_WARN_TICKS)
        {
            warned = TRUE;
            tool_error("waiting for /run commands to end");
        }
    }
}
