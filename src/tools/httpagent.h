/*
 * The plain-HTTP control endpoints httpd offers a script or an agent:
 * /info, /screen.png, /run, /jobs, /tasks, /signal, /input and /reboot.
 *
 * This half decides: which endpoint a target names, what its parameters say,
 * what a key name is and what state a job is in.  It calls nothing of
 * AmigaOS, so test/test_httpagent.c runs the exact code httpd does.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AMINETXDUO_HTTPAGENT_H
#define AMINETXDUO_HTTPAGENT_H

/* What a request target names.  HTTP_AGENT_NONE is everything else. */
enum
{
    HTTP_AGENT_NONE = 0,
    HTTP_AGENT_INFO,        /* /info                                    */
    HTTP_AGENT_SCREEN,      /* /screen.png                              */
    HTTP_AGENT_RUN,         /* /run                                     */
    HTTP_AGENT_JOBS,        /* /jobs                                    */
    HTTP_AGENT_JOB,         /* /jobs/<id>                               */
    HTTP_AGENT_TASKS,       /* /tasks                                   */
    HTTP_AGENT_SIGNAL,      /* /signal                                  */
    HTTP_AGENT_INPUT,       /* /input                                   */
    HTTP_AGENT_REBOOT,      /* /reboot                                  */
    HTTP_AGENT_BAD_JOB,     /* /jobs/<something that is not an id>      */
    HTTP_AGENT_API,         /* /api                                     */
    HTTP_AGENT_API_JSON     /* /api.json                                */
};

/* Which of httpd's switches an endpoint needs.  `have` below is the OR of the
   ones given. */
#define HTTP_AGENT_ALWAYS   0U
#define HTTP_AGENT_T        1U
#define HTTP_AGENT_C        2U
#define HTTP_AGENT_F        4U
#define HTTP_AGENT_T_OR_C   8U      /* a `needs` value only               */

/* One method on one path, as /api describes it. */
typedef struct HttpAgentEndpoint
{
    int           route;        /* HTTP_AGENT_NONE: routed by httpd.c     */
    const char   *method;
    const char   *path;
    unsigned char needs;
    const char   *summary;
    const char   *query;        /* "" when it takes none                  */
    const char   *body;
    const char   *answer;
    const char   *headers;
    const char   *status;       /* the codes, space-separated             */
    const char   *example;      /* HOST stands for the server's address   */
} HttpAgentEndpoint;

/* The i-th row, or NULL past the last. */
const HttpAgentEndpoint *http_agent_endpoint(unsigned long i);

/* Whether a row is served with the switches in `have`. */
int http_agent_enabled(const HttpAgentEndpoint *e, unsigned int have);

/* Whether `method` is served on `route` (HEAD as GET). */
int http_agent_allows(int route, const char *method);

/* Allow:'s value for `route` into dst.  0 when it does not fit. */
int http_agent_allow_list(int route, char *dst, unsigned long cap);

/* /api (json 0) or /api.json (json 1) into dst.  The length, or 0 when it
   does not fit in cap. */
unsigned long http_agent_api(char *dst, unsigned long cap, int json,
                             unsigned int have, const char *version,
                             const char *host);

/* The path of `target`, up to any query.  `*id` is set for HTTP_AGENT_JOB. */
int http_agent_route(const char *target, unsigned long *id);

/* What follows the '?', or "" when there is none. */
const char *http_agent_query(const char *target);

/*
 * One parameter of a form-encoded string (a query, or a POST body sent as
 * application/x-www-form-urlencoded): '+' is a space and %XX a byte.
 * 1 found (decoded into out, NUL-terminated), 0 absent, -1 malformed or
 * longer than cap - 1.
 */
int http_agent_param(const char *form, const char *name, char *out,
                     unsigned long cap);

/* A whole decimal number no larger than `max`.  1 found, 0 absent, -1 bad. */
int http_agent_number(const char *form, const char *name, unsigned long max,
                      unsigned long *out);

/* `c`, `d`, `e` or `f` (any case, "ctrl-c" too) as the SIGBREAKB_ bit, 12 to
   15; "" is Ctrl-C.  -1 for anything else. */
int http_agent_signal_bit(const char *name);

/* A key, as /input?key= names it: `return`, `f1`, `up`, a single printable
   character, with modifiers before it joined by '+' or ' ', for example
   `lamiga+m` or `ctrl+c`. */
typedef struct HttpAgentKey
{
    unsigned short raw;     /* the rawkey code, when `ch` is 0            */
    unsigned short qual;    /* IEQUALIFIER_ bits of the modifiers         */
    char           ch;      /* a character the keymap must map, or 0      */
} HttpAgentKey;

int http_agent_key(const char *spec, HttpAgentKey *k);

/* `x,y`, two whole numbers below 32768.  1 when it parses. */
int http_agent_click(const char *spec, long *x, long *y);

/* ------------------------------------------------------------------ jobs -- */

enum
{
    HTTP_JOB_RUNNING = 0,
    HTTP_JOB_DONE,          /* ran to its end with an RC below 10        */
    HTTP_JOB_TIMEOUT,       /* its time ran out; Ctrl-C was sent          */
    HTTP_JOB_FAILED         /* RC 10 (ERROR) or more, or it never ran    */
};

/* The RC from which a finished command is `failed`: RETURN_ERROR, where a
   Shell script with the default FAILAT stops. */
#define HTTP_JOB_FAIL_RC        10L
/* How long a job has after Ctrl-C before it is reported as timed out with
   whatever it has printed.  It keeps running; it is not waited for. */
#define HTTP_JOB_GRACE_MS       3000UL

const char *http_agent_state_name(int state);

/* A job's clock and state, all in milliseconds of one free-running clock. */
typedef struct HttpJobClock
{
    unsigned long start;
    unsigned long timeout;  /* 0: none                                    */
    unsigned long broke_at;
    unsigned char broke;    /* Ctrl-C has been sent                       */
    unsigned char state;
} HttpJobClock;

enum
{
    HTTP_JOB_STEP_WAIT = 0, /* nothing to do this pass                    */
    HTTP_JOB_STEP_BREAK,    /* send Ctrl-C to the command now             */
    HTTP_JOB_STEP_SETTLED   /* the state has just stopped being RUNNING   */
};

/* One look at a job.  `finished` is the runner having returned from the
   command, `rc` what it returned (-1 when the command could not be run). */
int http_job_step(HttpJobClock *k, unsigned long now, int finished, long rc);

/* --------------------------------------------------------------- answers -- */

/* `key=value\n` onto dst.  Control characters in the value become '?', so a
   line is always one line.  FALSE when it did not fit; *used is unchanged
   then. */
int http_agent_kv(char *dst, unsigned long cap, unsigned long *used,
                  const char *key, const char *value);
int http_agent_kv_num(char *dst, unsigned long cap, unsigned long *used,
                      const char *key, unsigned long value);

#endif /* AMINETXDUO_HTTPAGENT_H */
