/*
 * The deciding half of httpd's control endpoints.  See httpagent.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "httpagent.h"

static int ha_lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

/* `a` (n bytes) equals the NUL-terminated `b`, case ignored. */
static int ha_is(const char *a, unsigned long n, const char *b)
{
    unsigned long i;

    for (i = 0; i < n; i++)
    {
        if (b[i] == '\0' || ha_lower((unsigned char)a[i]) != ha_lower((unsigned char)b[i]))
            return 0;
    }

    return b[n] == '\0';
}

/* Append, NUL-terminated.  0 when it does not fit; *used is then unusable
   and the caller gives the whole answer up. */
static int ha_cat(char *dst, unsigned long cap, unsigned long *used,
                  const char *src)
{
    unsigned long u = *used;

    while (*src != '\0')
    {
        if (u + 1UL >= cap)
            return 0;
        dst[u++] = *src++;
    }
    dst[u] = '\0';
    *used  = u;
    return 1;
}

/* The same, as the inside of a JSON string. */
static int ha_cat_json(char *dst, unsigned long cap, unsigned long *used,
                       const char *src)
{
    static const char hex[] = "0123456789abcdef";

    for (; *src != '\0'; src++)
    {
        unsigned char c = (unsigned char)*src;
        char          esc[7];

        if (c == '"' || c == '\\')
        {
            esc[0] = '\\'; esc[1] = (char)c; esc[2] = '\0';
        }
        else if (c < 0x20)
        {
            esc[0] = '\\'; esc[1] = 'u'; esc[2] = '0'; esc[3] = '0';
            esc[4] = hex[c >> 4]; esc[5] = hex[c & 15]; esc[6] = '\0';
        }
        else
        {
            esc[0] = (char)c; esc[1] = '\0';
        }

        if (!ha_cat(dst, cap, used, esc))
            return 0;
    }

    return 1;
}

/* "200 202 409" as the JSON numbers 200,202,409. */
static int ha_cat_list(char *dst, unsigned long cap, unsigned long *used,
                       const char *src)
{
    int first = 1;

    while (*src != '\0')
    {
        char          num[8];
        unsigned long n = 0;

        while (*src == ' ')
            src++;
        while (*src >= '0' && *src <= '9' && n + 1UL < sizeof(num))
            num[n++] = *src++;
        num[n] = '\0';
        if (n == 0UL)
            break;
        if ((!first && !ha_cat(dst, cap, used, ",")) ||
            !ha_cat(dst, cap, used, num))
            return 0;
        first = 0;
    }

    return 1;
}

/* ----------------------------------------------------------------- table -- */

/*
 * Every endpoint, once.  The router matches the paths of the HTTP_AGENT_
 * entries, httpd asks http_agent_allows() which methods a path takes, and
 * /api and /api.json are printed from the same rows, so what is described
 * is what is served.  The rows with route HTTP_AGENT_NONE are httpd's older
 * addresses, routed in httpd.c; they are here so that /api lists them too.
 */
static const HttpAgentEndpoint ha_table[] =
{
    { HTTP_AGENT_API, "GET", "/api", HTTP_AGENT_ALWAYS,
      "This list of endpoints.", "", "",
      "one block of key=value lines for each endpoint, a blank line between",
      "", "200",
      "curl -s http://HOST/api" },
    { HTTP_AGENT_API_JSON, "GET", "/api.json", HTTP_AGENT_ALWAYS,
      "This list of endpoints, as JSON.", "", "",
      "application/json: server, version and an endpoints array", "", "200",
      "curl -s http://HOST/api.json" },
    { HTTP_AGENT_INFO, "GET", "/info", HTTP_AGENT_T_OR_C,
      "The machine: versions, CPU, memory, uptime, interfaces, screen.",
      "", "", "key=value lines", "", "200",
      "curl -s http://HOST/info" },
    { HTTP_AGENT_SCREEN, "GET", "/screen.png", HTTP_AGENT_C,
      "The frontmost screen as it is now.", "", "",
      "image/png: indexed for a palette screen, RGB for HAM and RTG",
      "X-Amiga-Screen: <width>x<height>x<depth>", "200 503",
      "curl -s -o screen.png http://HOST/screen.png" },
    { HTTP_AGENT_INPUT, "POST", "/input", HTTP_AGENT_C,
      "Keys and mouse clicks into the frontmost screen.",
      "type=<text> (keystrokes through the keymap; %20 for a space); "
      "key=<name> (return, enter, escape, tab, backspace, del, space, help, "
      "up, down, left, right, f1-f10 or one character, after modifiers "
      "shift, ctrl, alt, lamiga, ramiga joined by +, as lamiga+m); "
      "click=<x>,<y> (screen pixels); button=left|right (default left)",
      "the same parameters as a form body, instead of the query",
      "input=ok, events=<n>", "", "200 400 503",
      "curl -s -X POST 'http://HOST/input?key=return'" },
    { HTTP_AGENT_RUN, "POST", "/run", HTTP_AGENT_T,
      "Run one AmigaDOS command line and answer with its output.",
      "timeout=<s> (default 60, 0 to 3600, 0 = none); "
      "detach=1 (answer 202 at once with job=<id>); "
      "dir=<path> (the current directory, default httpd's)",
      "the command line, as text (UTF-8)",
      "text/plain: what the command printed, UTF-8",
      "X-Amiga-Job, X-Amiga-State: done|timeout|failed, X-Amiga-RC, "
      "X-Amiga-Seconds", "200 202 400 404 413 503",
      "curl -s --data-binary 'Version' http://HOST/run" },
    { HTTP_AGENT_JOBS, "GET", "/jobs", HTTP_AGENT_T,
      "Every job: running ones and the last finished ones (8, 10 minutes).",
      "", "", "job.<id>.state, .rc, .seconds and .command lines", "", "200",
      "curl -s http://HOST/jobs" },
    { HTTP_AGENT_JOB, "GET", "/jobs/<id>", HTTP_AGENT_T,
      "One job: its state in the headers, its output so far as the body.",
      "", "", "text/plain: what the command has printed so far, UTF-8",
      "X-Amiga-Job, X-Amiga-State: running|done|timeout|failed, "
      "X-Amiga-RC, X-Amiga-Seconds", "200 404",
      "curl -s -D - http://HOST/jobs/1" },
    { HTTP_AGENT_JOB, "DELETE", "/jobs/<id>", HTTP_AGENT_T,
      "Ctrl-C to a running job; a finished job is forgotten.",
      "", "", "job=<id>, action=break|removed", "", "200 404",
      "curl -s -X DELETE http://HOST/jobs/1" },
    { HTTP_AGENT_TASKS, "GET", "/tasks", HTTP_AGENT_T,
      "Every task and process, one line each.", "", "",
      "task=<n> name=, type=task|process, state=run|ready|wait, pri=, "
      "stack=, stack_used=, cli=, command=", "", "200 503",
      "curl -s http://HOST/tasks" },
    { HTTP_AGENT_SIGNAL, "POST", "/signal", HTTP_AGENT_T,
      "A break signal to one process.",
      "task=<name, command name or CLI number>; sig=c|d|e|f (default c)",
      "", "signal=<c-f>, task=<name>, cli=<n>; on 409 one match= line each",
      "", "200 400 404 409",
      "curl -s -X POST 'http://HOST/signal?task=3&sig=c'" },
    { HTTP_AGENT_REBOOT, "POST", "/reboot", HTTP_AGENT_T,
      "Write every volume's buffers out, answer, then restart the machine.",
      "", "", "reboot=flushing, volumes=<n>; on 409 the volume that failed",
      "", "202 409",
      "curl -s -X POST http://HOST/reboot" },
    { HTTP_AGENT_NONE, "GET", "/shell", HTTP_AGENT_T,
      "A Shell in the browser; a WebSocket at the same address.",
      "", "", "text/html", "", "200 101", "" },
    { HTTP_AGENT_NONE, "GET", "/console", HTTP_AGENT_C,
      "The screen in the browser; a WebSocket at the same address.",
      "", "", "text/html", "", "200 101", "" },
    { HTTP_AGENT_NONE, "GET", "/files", HTTP_AGENT_F,
      "A file manager in the browser, over the WebDAV below.",
      "", "", "text/html", "", "200", "" },
    { HTTP_AGENT_NONE, "GET", "/iperf", HTTP_AGENT_ALWAYS,
      "Throughput: /iperf/<tcp-rx|udp-rx|tcp-tx|udp-tx>/<s>[/<peer>].",
      "", "", "application/json", "", "200 400 409",
      "curl -s http://HOST/iperf/tcp-rx/10" },
    { HTTP_AGENT_NONE, "GET, PUT, DELETE, MKCOL, COPY, MOVE, PROPFIND, "
      "PROPPATCH, LOCK, UNLOCK", "/<path>", HTTP_AGENT_ALWAYS,
      "The served volumes or drawer: files over HTTP and WebDAV.",
      "", "a file, for PUT", "the file, or an HTML listing of a drawer",
      "", "200 201 204 207 403 404 409", "curl -s http://HOST/" }
};

#define HA_TABLE_N  (sizeof(ha_table) / sizeof(ha_table[0]))

const HttpAgentEndpoint *http_agent_endpoint(unsigned long i)
{
    return (i < HA_TABLE_N) ? &ha_table[i] : 0;
}

/* ---------------------------------------------------------------- routes -- */

int http_agent_route(const char *target, unsigned long *id)
{
    unsigned long n = 0;
    unsigned long i;

    if (target == 0)
        return HTTP_AGENT_NONE;

    while (target[n] != '\0' && target[n] != '?')
        n++;

    for (i = 0; i < HA_TABLE_N; i++)
    {
        if (ha_table[i].route != HTTP_AGENT_NONE &&
            ha_table[i].route != HTTP_AGENT_JOB &&
            ha_is(target, n, ha_table[i].path))
            return ha_table[i].route;
    }

    if (ha_is(target, n, "/jobs/"))
        return HTTP_AGENT_JOBS;

    /* /jobs/<id>: decimal, at least one digit, nothing after it. */
    if (n > 6UL && ha_is(target, 6UL, "/jobs/"))
    {
        unsigned long v = 0;

        for (i = 6; i < n; i++)
        {
            if (target[i] < '0' || target[i] > '9' || v > 99999999UL)
                return HTTP_AGENT_BAD_JOB;
            v = v * 10UL + (unsigned long)(target[i] - '0');
        }

        if (id != 0)
            *id = v;
        return HTTP_AGENT_JOB;
    }

    return HTTP_AGENT_NONE;
}

/* Whether `method` is one of the rows of `route`.  HEAD goes with GET. */
int http_agent_allows(int route, const char *method)
{
    unsigned long i;
    unsigned long n = 0;

    if (method == 0)
        return 0;
    while (method[n] != '\0')
        n++;
    if (ha_is(method, n, "HEAD"))
        method = "GET", n = 3;

    for (i = 0; i < HA_TABLE_N; i++)
        if (ha_table[i].route == route && ha_is(method, n, ha_table[i].method))
            return 1;

    return 0;
}

/* `Allow:`'s value for `route`: its methods, then HEAD and OPTIONS. */
int http_agent_allow_list(int route, char *dst, unsigned long cap)
{
    unsigned long used = 0;
    unsigned long i;
    int           get = 0;

    dst[0] = '\0';
    for (i = 0; i < HA_TABLE_N; i++)
    {
        if (ha_table[i].route != route || route == HTTP_AGENT_NONE)
            continue;
        if (ha_is(ha_table[i].method, 3UL, "GET"))
            get = 1;
        if (!ha_cat(dst, cap, &used, ha_table[i].method) ||
            !ha_cat(dst, cap, &used, ", "))
            return 0;
    }

    return (get ? ha_cat(dst, cap, &used, "HEAD, ") : 1) &&
           ha_cat(dst, cap, &used, "OPTIONS");
}

int http_agent_enabled(const HttpAgentEndpoint *e, unsigned int have)
{
    switch (e->needs)
    {
        case HTTP_AGENT_ALWAYS: return 1;
        case HTTP_AGENT_T_OR_C:
            return (have & (HTTP_AGENT_T | HTTP_AGENT_C)) != 0U;
        default:                return (have & e->needs) != 0U;
    }
}

static const char *ha_switch(unsigned char needs)
{
    switch (needs)
    {
        case HTTP_AGENT_T:      return "-T";
        case HTTP_AGENT_C:      return "-C";
        case HTTP_AGENT_F:      return "-F";
        case HTTP_AGENT_T_OR_C: return "-T or -C";
        default:                return "";
    }
}

/* ------------------------------------------------------------------- /api -- */

/* `src` with every "HOST" replaced by `host`. */
static int ha_cat_host(char *dst, unsigned long cap, unsigned long *used,
                       const char *src, const char *host, int json)
{
    while (*src != '\0')
    {
        if (src[0] == 'H' && src[1] == 'O' && src[2] == 'S' && src[3] == 'T')
        {
            if (!(json ? ha_cat_json(dst, cap, used, host)
                       : ha_cat(dst, cap, used, host)))
                return 0;
            src += 4;
            continue;
        }

        {
            char one[2];

            one[0] = *src++;
            one[1] = '\0';
            if (!(json ? ha_cat_json(dst, cap, used, one)
                       : ha_cat(dst, cap, used, one)))
                return 0;
        }
    }

    return 1;
}

static const char ha_format[] =
    "Every answer is key=value text, one pair a line, unless its entry "
    "names another type. Errors are key=value too: error=<reason>.";

unsigned long http_agent_api(char *dst, unsigned long cap, int json,
                             unsigned int have, const char *version,
                             const char *host)
{
    unsigned long used = 0;
    unsigned long i;
    int           ok;

    if (host == 0 || host[0] == '\0')
        host = "AMIGA";

    if (json)
    {
        ok = ha_cat(dst, cap, &used, "{\"server\":\"httpd\",\"version\":\"") &&
             ha_cat_json(dst, cap, &used, version) &&
             ha_cat(dst, cap, &used, "\",\"format\":\"") &&
             ha_cat_json(dst, cap, &used, ha_format) &&
             ha_cat(dst, cap, &used, "\",\"endpoints\":[");
    }
    else
    {
        unsigned long u = used;

        ok = http_agent_kv(dst, cap, &u, "server", "httpd") &&
             http_agent_kv(dst, cap, &u, "version", version) &&
             http_agent_kv(dst, cap, &u, "format", ha_format) &&
             http_agent_kv_num(dst, cap, &u, "endpoints", HA_TABLE_N);
        used = u;
    }

    for (i = 0; ok && i < HA_TABLE_N; i++)
    {
        const HttpAgentEndpoint *e = &ha_table[i];
        const char *on = http_agent_enabled(e, have) ? "yes" : "no";
        static const char *const keys[9] =
        {
            "method", "path", "enabled", "enable_with", "summary",
            "query", "body", "answer", "headers"
        };
        const char *vals[9];
        unsigned long k;

        vals[0] = e->method;  vals[1] = e->path;   vals[2] = on;
        vals[3] = ha_switch(e->needs);              vals[4] = e->summary;
        vals[5] = e->query;   vals[6] = e->body;   vals[7] = e->answer;
        vals[8] = e->headers;

        ok = json ? ha_cat(dst, cap, &used, (i == 0UL) ? "{" : ",{")
                  : ha_cat(dst, cap, &used, "\n");

        for (k = 0; ok && k < 9UL; k++)
        {
            if (vals[k][0] == '\0')
                continue;
            if (json)
                ok = ha_cat(dst, cap, &used, (k == 0UL) ? "\"" : ",\"") &&
                     ha_cat(dst, cap, &used, keys[k]) &&
                     ha_cat(dst, cap, &used, "\":\"") &&
                     ha_cat_json(dst, cap, &used, vals[k]) &&
                     ha_cat(dst, cap, &used, "\"");
            else
                ok = http_agent_kv(dst, cap, &used, keys[k], vals[k]);
        }

        if (ok && json)
            ok = ha_cat(dst, cap, &used, ",\"status\":[") &&
                 ha_cat_list(dst, cap, &used, e->status) &&
                 ha_cat(dst, cap, &used, "]");
        else if (ok)
            ok = http_agent_kv(dst, cap, &used, "status", e->status);

        if (ok && e->example[0] != '\0')
            ok = ha_cat(dst, cap, &used, json ? ",\"example\":\"" : "example=") &&
                 ha_cat_host(dst, cap, &used, e->example, host, json) &&
                 ha_cat(dst, cap, &used, json ? "\"" : "\n");

        if (ok && json)
            ok = ha_cat(dst, cap, &used, "}");
    }

    if (ok && json)
        ok = ha_cat(dst, cap, &used, "]}\n");

    return ok ? used : 0UL;
}

const char *http_agent_query(const char *target)
{
    if (target == 0)
        return "";

    while (*target != '\0' && *target != '?')
        target++;

    return (*target == '?') ? target + 1 : target;
}

/* ------------------------------------------------------------ parameters -- */

static int ha_hex(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = ha_lower(c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int http_agent_param(const char *form, const char *name, char *out,
                     unsigned long cap)
{
    unsigned long nlen = 0;
    const char   *p = form;

    if (form == 0 || name == 0 || out == 0 || cap == 0UL)
        return -1;

    while (name[nlen] != '\0')
        nlen++;

    while (*p != '\0')
    {
        const char   *key = p;
        unsigned long klen = 0;

        while (key[klen] != '\0' && key[klen] != '=' && key[klen] != '&')
            klen++;

        if (klen == nlen && ha_is(key, klen, name))
        {
            const char   *v = key + klen;
            unsigned long o = 0;

            if (*v == '=')
                v++;

            while (*v != '\0' && *v != '&')
            {
                int c = (unsigned char)*v++;

                if (c == '+')
                {
                    c = ' ';
                }
                else if (c == '%')
                {
                    int hi = ha_hex((unsigned char)v[0]);
                    int lo = (hi < 0) ? -1 : ha_hex((unsigned char)v[1]);

                    if (lo < 0)
                        return -1;
                    c = hi * 16 + lo;
                    v += 2;
                }

                if (o + 1UL >= cap)
                    return -1;
                out[o++] = (char)c;
            }

            out[o] = '\0';
            return 1;
        }

        p = key + klen;
        while (*p != '\0' && *p != '&')
            p++;
        if (*p == '&')
            p++;
    }

    return 0;
}

int http_agent_number(const char *form, const char *name, unsigned long max,
                      unsigned long *out)
{
    char          text[12];
    unsigned long v = 0;
    unsigned long i;
    int           got = http_agent_param(form, name, text, sizeof(text));

    if (got <= 0)
        return got;

    if (text[0] == '\0')
        return -1;

    for (i = 0; text[i] != '\0'; i++)
    {
        if (text[i] < '0' || text[i] > '9')
            return -1;
        v = v * 10UL + (unsigned long)(text[i] - '0');
        if (v > max)
            return -1;
    }

    *out = v;
    return 1;
}

int http_agent_signal_bit(const char *name)
{
    int c;

    if (name == 0 || name[0] == '\0')
        return 12;

    /* "ctrl-c" as well as "c".  Each test stops at the first mismatch, so
       nothing past a short name's NUL is read. */
    if (ha_lower((unsigned char)name[0]) == 'c' &&
        ha_lower((unsigned char)name[1]) == 't' &&
        ha_lower((unsigned char)name[2]) == 'r' &&
        ha_lower((unsigned char)name[3]) == 'l' && name[4] == '-')
        name += 5;

    if (name[0] == '\0' || name[1] != '\0')
        return -1;

    c = ha_lower((unsigned char)name[0]);
    if (c < 'c' || c > 'f')
        return -1;

    return 12 + (c - 'c');
}

/* ------------------------------------------------------------------ keys -- */

/* IEQUALIFIER_ bits, spelled out so this file needs no AmigaOS header. */
#define HA_Q_LSHIFT     0x0001U
#define HA_Q_RSHIFT     0x0002U
#define HA_Q_CONTROL    0x0008U
#define HA_Q_LALT       0x0010U
#define HA_Q_RALT       0x0020U
#define HA_Q_LCOMMAND   0x0040U
#define HA_Q_RCOMMAND   0x0080U

static const struct
{
    const char    *name;
    unsigned short qual;
} ha_mods[] =
{
    { "shift",  HA_Q_LSHIFT },   { "lshift", HA_Q_LSHIFT },
    { "rshift", HA_Q_RSHIFT },   { "ctrl",   HA_Q_CONTROL },
    { "control", HA_Q_CONTROL }, { "alt",    HA_Q_LALT },
    { "lalt",   HA_Q_LALT },     { "ralt",   HA_Q_RALT },
    { "amiga",  HA_Q_LCOMMAND }, { "lamiga", HA_Q_LCOMMAND },
    { "ramiga", HA_Q_RCOMMAND },
    { 0, 0 }
};

static const struct
{
    const char    *name;
    unsigned short raw;
} ha_keys[] =
{
    { "return", 0x44 }, { "enter",  0x43 }, { "escape", 0x45 },
    { "esc",    0x45 }, { "tab",    0x42 }, { "backspace", 0x41 },
    { "del",    0x46 }, { "delete", 0x46 }, { "space",  0x40 },
    { "help",   0x5f }, { "up",     0x4c }, { "down",   0x4d },
    { "right",  0x4e }, { "left",   0x4f },
    { "f1", 0x50 }, { "f2", 0x51 }, { "f3", 0x52 }, { "f4", 0x53 },
    { "f5", 0x54 }, { "f6", 0x55 }, { "f7", 0x56 }, { "f8", 0x57 },
    { "f9", 0x58 }, { "f10", 0x59 },
    { 0, 0 }
};

int http_agent_key(const char *spec, HttpAgentKey *k)
{
    const char *p = spec;

    if (spec == 0 || k == 0)
        return 0;

    k->raw  = 0;
    k->qual = 0;
    k->ch   = 0;

    for (;;)
    {
        unsigned long n = 0;
        unsigned long i;
        int           last;

        while (p[n] != '\0' && p[n] != '+' && p[n] != ' ')
            n++;

        /* A lone '+' or ' ' is the key itself, as in "shift++". */
        if (n == 0UL)
        {
            if (p[0] == '\0' || p[1] != '\0')
                return 0;
            k->ch = p[0];
            return 1;
        }

        last = (p[n] == '\0');

        if (!last)
        {
            for (i = 0; ha_mods[i].name != 0; i++)
                if (ha_is(p, n, ha_mods[i].name))
                    break;
            if (ha_mods[i].name == 0)
                return 0;
            k->qual = (unsigned short)(k->qual | ha_mods[i].qual);
            p += n + 1UL;
            continue;
        }

        if (n == 1UL)
        {
            unsigned char c = (unsigned char)p[0];

            if (c < 0x21 || c > 0x7e)
                return 0;
            k->ch = (char)c;
            return 1;
        }

        for (i = 0; ha_keys[i].name != 0; i++)
        {
            if (ha_is(p, n, ha_keys[i].name))
            {
                k->raw = ha_keys[i].raw;
                return 1;
            }
        }

        return 0;
    }
}

static int ha_coord(const char **pp, char end, long *v)
{
    const char *p = *pp;
    long        n = 0;
    int         digits = 0;

    while (*p >= '0' && *p <= '9')
    {
        n = n * 10L + (long)(*p - '0');
        if (n > 32767L)
            return 0;
        p++;
        digits++;
    }

    if (digits == 0 || *p != end)
        return 0;

    *v  = n;
    *pp = (end == '\0') ? p : p + 1;
    return 1;
}

int http_agent_click(const char *spec, long *x, long *y)
{
    const char *p = spec;

    if (spec == 0)
        return 0;

    return ha_coord(&p, ',', x) && ha_coord(&p, '\0', y);
}

/* ------------------------------------------------------------------ jobs -- */

const char *http_agent_state_name(int state)
{
    switch (state)
    {
        case HTTP_JOB_RUNNING: return "running";
        case HTTP_JOB_DONE:    return "done";
        case HTTP_JOB_TIMEOUT: return "timeout";
        default:               return "failed";
    }
}

int http_job_step(HttpJobClock *k, unsigned long now, int finished, long rc)
{
    if (k->state != HTTP_JOB_RUNNING)
        return HTTP_JOB_STEP_WAIT;

    if (finished)
    {
        if (k->broke)
            k->state = HTTP_JOB_TIMEOUT;
        else if (rc < 0L || rc >= HTTP_JOB_FAIL_RC)
            k->state = HTTP_JOB_FAILED;
        else
            k->state = HTTP_JOB_DONE;
        return HTTP_JOB_STEP_SETTLED;
    }

    if (!k->broke && k->timeout != 0UL && ((now - k->start) & 0xffffffffUL) >= k->timeout)
    {
        k->broke    = 1;
        k->broke_at = now;
        return HTTP_JOB_STEP_BREAK;
    }

    if (k->broke && ((now - k->broke_at) & 0xffffffffUL) >= HTTP_JOB_GRACE_MS)
    {
        k->state = HTTP_JOB_TIMEOUT;
        return HTTP_JOB_STEP_SETTLED;
    }

    return HTTP_JOB_STEP_WAIT;
}

/* --------------------------------------------------------------- answers -- */

int http_agent_kv(char *dst, unsigned long cap, unsigned long *used,
                  const char *key, const char *value)
{
    unsigned long u = *used;
    const char   *s;

    if (value == 0)
        value = "";

    for (s = key; *s != '\0'; s++)
    {
        if (u + 1UL >= cap)
            return 0;
        dst[u++] = *s;
    }

    if (u + 1UL >= cap)
        return 0;
    dst[u++] = '=';

    for (s = value; *s != '\0'; s++)
    {
        unsigned char c = (unsigned char)*s;

        if (u + 1UL >= cap)
            return 0;
        dst[u++] = (c < 0x20 || c == 0x7f) ? '?' : (char)c;
    }

    if (u + 1UL >= cap)
        return 0;
    dst[u++] = '\n';
    dst[u]   = '\0';
    *used    = u;
    return 1;
}

int http_agent_kv_num(char *dst, unsigned long cap, unsigned long *used,
                      const char *key, unsigned long value)
{
    char  text[12];
    char *p = &text[sizeof(text) - 1];

    *p = '\0';
    do
    {
        *--p = (char)('0' + (int)(value % 10UL));
        value /= 10UL;
    } while (value != 0UL);

    return http_agent_kv(dst, cap, used, key, p);
}
