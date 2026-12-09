/*
 * /run and /jobs: AmigaOS command lines run as processes of their own, so
 * httpd's one loop never waits for one.
 *
 * Each job is a small runner process that calls System() with NIL: for input
 * and a file in T: for output, and tells the loop when System() returns.  The
 * deciding half -- state, timeout and grace -- is httpagent.c's
 * http_job_step(), which the host test runs.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AMINETXDUO_HTTPJOB_H
#define AMINETXDUO_HTTPJOB_H

#include "tools.h"
#include "httpagent.h"

#define HTTP_JOB_LIVE_MAX   4       /* commands running at once           */
#define HTTP_JOB_KEEP       8       /* finished jobs remembered            */
#define HTTP_JOB_KEEP_MS    600000UL /* ... for at most ten minutes       */
#define HTTP_JOB_CMD_MAX    512     /* one command line, local codeset     */

typedef struct HttpJob
{
    ULONG         id;
    HttpJobClock  clock;
    ULONG         end_ms;           /* when it settled                     */
    struct Task  *task;             /* the runner, until Exec removes it   */
    struct Task  *parent;
    BPTR          in;
    BPTR          out;
    LONG          rc;
    LONG          err;              /* IoErr() when System() returned -1   */
    volatile LONG fin;              /* System() has returned               */
    UWORD         readers;          /* connections waiting on or reading it */
    UBYTE         forget;           /* DELETE asked; gone once it can be   */
    char          name[32];         /* the runner's task name, unique      */
    char          file[40];         /* the output file in T:               */
    char          infile[40];       /* its input file, "" for NIL:         */
    char          cmd[HTTP_JOB_CMD_MAX];
} HttpJob;

/* A new job, running.  `dir` is a lock the runner takes over and unlocks
   (0: httpd's own current directory).  `infile` is a file to read as its
   input, which the job deletes when it is forgotten (NULL: NIL:).
   `timeout_ms` 0 is none.  NULL with `*why` set, and `*status` the HTTP
   status to answer with; `infile` is then the caller's still. */
HttpJob *http_job_start(const char *cmd, const char *infile, BPTR dir,
                        ULONG timeout_ms, const char **why, ULONG *status);

/* Once a pass: timeouts, Ctrl-C, and forgetting finished jobs. */
VOID http_job_poll(VOID);

HttpJob *http_job_find(ULONG id);
/* The i-th remembered job, oldest first, or NULL past the last. */
HttpJob *http_job_at(ULONG i);

/* Ctrl-C to every process writing to the job's output.  The number of
   processes signalled. */
ULONG http_job_break(HttpJob *j);

/* A connection waits on or reads the job: it is not forgotten meanwhile. */
VOID http_job_hold(HttpJob *j);
VOID http_job_release(ULONG id);

/* Forget it once it has finished and nobody reads it. */
VOID http_job_forget(HttpJob *j);

/* Seconds it has run, or ran. */
ULONG http_job_seconds(const HttpJob *j);

/* Break every job and wait for every runner to end: httpd's code is the
   runners' code, so it cannot be unloaded under one. */
VOID http_job_shutdown(VOID);

#endif /* AMINETXDUO_HTTPJOB_H */
