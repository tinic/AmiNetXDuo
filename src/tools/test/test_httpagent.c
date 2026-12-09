/* Tests for httpagent.c: the routes, parameters, key names and job states of
 * httpd's control endpoints (/info, /screen.png, /run, /jobs, /tasks,
 * /signal, /input, /reboot).
 *
 * SPDX-License-Identifier: MIT
 */

#include "httpagent.h"

#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
        }                                                                    \
    } while (0)

static void test_routes(void)
{
    unsigned long id = 0;

    CHECK(http_agent_route("/info", NULL) == HTTP_AGENT_INFO);
    CHECK(http_agent_route("/INFO?x=1", NULL) == HTTP_AGENT_INFO);
    CHECK(http_agent_route("/screen.png", NULL) == HTTP_AGENT_SCREEN);
    CHECK(http_agent_route("/run?timeout=5", NULL) == HTTP_AGENT_RUN);
    CHECK(http_agent_route("/jobs", NULL) == HTTP_AGENT_JOBS);
    CHECK(http_agent_route("/jobs/", NULL) == HTTP_AGENT_JOBS);
    CHECK(http_agent_route("/jobs/17", &id) == HTTP_AGENT_JOB && id == 17);
    CHECK(http_agent_route("/jobs/3?x", &id) == HTTP_AGENT_JOB && id == 3);
    CHECK(http_agent_route("/jobs/x1", &id) == HTTP_AGENT_BAD_JOB);
    CHECK(http_agent_route("/jobs/1/2", &id) == HTTP_AGENT_BAD_JOB);
    CHECK(http_agent_route("/jobs/123456789012", &id) == HTTP_AGENT_BAD_JOB);
    CHECK(http_agent_route("/tasks", NULL) == HTTP_AGENT_TASKS);
    CHECK(http_agent_route("/signal?task=x", NULL) == HTTP_AGENT_SIGNAL);
    CHECK(http_agent_route("/input", NULL) == HTTP_AGENT_INPUT);
    CHECK(http_agent_route("/reboot", NULL) == HTTP_AGENT_REBOOT);

    /* Files and drawers that only start like an endpoint stay files. */
    CHECK(http_agent_route("/information", NULL) == HTTP_AGENT_NONE);
    CHECK(http_agent_route("/run/x", NULL) == HTTP_AGENT_NONE);
    CHECK(http_agent_route("/runner", NULL) == HTTP_AGENT_NONE);
    CHECK(http_agent_route("/screen.png.bak", NULL) == HTTP_AGENT_NONE);
    CHECK(http_agent_route("/jobsite", NULL) == HTTP_AGENT_NONE);
    CHECK(http_agent_route("/", NULL) == HTTP_AGENT_NONE);
    CHECK(http_agent_route("", NULL) == HTTP_AGENT_NONE);
    CHECK(http_agent_route(NULL, NULL) == HTTP_AGENT_NONE);

    CHECK(strcmp(http_agent_query("/run?timeout=5"), "timeout=5") == 0);
    CHECK(strcmp(http_agent_query("/run"), "") == 0);
}

static void test_params(void)
{
    char          v[16];
    unsigned long n = 0;

    CHECK(http_agent_param("a=1&dir=RAM%3AT&b", "dir", v, sizeof(v)) == 1);
    CHECK(strcmp(v, "RAM:T") == 0);
    CHECK(http_agent_param("type=hello+world%21", "type", v, sizeof(v)) == 1);
    CHECK(strcmp(v, "hello world!") == 0);
    CHECK(http_agent_param("TYPE=%2b", "type", v, sizeof(v)) == 1);
    CHECK(strcmp(v, "+") == 0);
    CHECK(http_agent_param("flag&x=1", "flag", v, sizeof(v)) == 1);
    CHECK(strcmp(v, "") == 0);
    CHECK(http_agent_param("xdir=1", "dir", v, sizeof(v)) == 0);
    CHECK(http_agent_param("", "dir", v, sizeof(v)) == 0);
    CHECK(http_agent_param("dir=%zz", "dir", v, sizeof(v)) == -1);
    CHECK(http_agent_param("dir=%4", "dir", v, sizeof(v)) == -1);
    CHECK(http_agent_param("dir=0123456789abcdef", "dir", v, sizeof(v)) == -1);
    CHECK(http_agent_param("dir=0123456789abcde", "dir", v, sizeof(v)) == 1);

    CHECK(http_agent_number("timeout=60", "timeout", 3600, &n) == 1 && n == 60);
    CHECK(http_agent_number("timeout=0", "timeout", 3600, &n) == 1 && n == 0);
    CHECK(http_agent_number("timeout=3601", "timeout", 3600, &n) == -1);
    CHECK(http_agent_number("timeout=99999999999", "timeout", 3600, &n) == -1);
    CHECK(http_agent_number("timeout=", "timeout", 3600, &n) == -1);
    CHECK(http_agent_number("timeout=5s", "timeout", 3600, &n) == -1);
    CHECK(http_agent_number("detach=1", "timeout", 3600, &n) == 0);
}

static void test_signals(void)
{
    CHECK(http_agent_signal_bit("") == 12);
    CHECK(http_agent_signal_bit(NULL) == 12);
    CHECK(http_agent_signal_bit("c") == 12);
    CHECK(http_agent_signal_bit("D") == 13);
    CHECK(http_agent_signal_bit("e") == 14);
    CHECK(http_agent_signal_bit("ctrl-f") == 15);
    CHECK(http_agent_signal_bit("CTRL-C") == 12);
    CHECK(http_agent_signal_bit("g") == -1);
    CHECK(http_agent_signal_bit("cd") == -1);
    CHECK(http_agent_signal_bit("ctrl-") == -1);
    CHECK(http_agent_signal_bit("ctrl") == -1);
}

static void test_keys(void)
{
    HttpAgentKey k;

    CHECK(http_agent_key("return", &k) && k.raw == 0x44 && k.qual == 0 && k.ch == 0);
    CHECK(http_agent_key("Escape", &k) && k.raw == 0x45);
    CHECK(http_agent_key("f10", &k) && k.raw == 0x59);
    CHECK(http_agent_key("up", &k) && k.raw == 0x4c);
    CHECK(http_agent_key("lamiga+m", &k) && k.ch == 'm' && k.qual == 0x0040);
    CHECK(http_agent_key("lamiga m", &k) && k.ch == 'm' && k.qual == 0x0040);
    CHECK(http_agent_key("ctrl+shift+left", &k) && k.raw == 0x4f && k.qual == 0x0009);
    CHECK(http_agent_key("ramiga+ralt+q", &k) && k.ch == 'q' && k.qual == 0x00a0);
    CHECK(http_agent_key("shift++", &k) && k.ch == '+' && k.qual == 0x0001);
    CHECK(http_agent_key("+", &k) && k.ch == '+');
    CHECK(http_agent_key("x", &k) && k.ch == 'x' && k.qual == 0);
    CHECK(http_agent_key("", &k) == 0);
    CHECK(http_agent_key("f11", &k) == 0);
    CHECK(http_agent_key("hyper+x", &k) == 0);
    CHECK(http_agent_key("lamiga+", &k) == 0);
}

static void test_clicks(void)
{
    long x = -1, y = -1;

    CHECK(http_agent_click("10,20", &x, &y) && x == 10 && y == 20);
    CHECK(http_agent_click("0,0", &x, &y) && x == 0 && y == 0);
    CHECK(http_agent_click("10", &x, &y) == 0);
    CHECK(http_agent_click("10,", &x, &y) == 0);
    CHECK(http_agent_click(",5", &x, &y) == 0);
    CHECK(http_agent_click("-1,5", &x, &y) == 0);
    CHECK(http_agent_click("1,2,3", &x, &y) == 0);
    CHECK(http_agent_click("40000,5", &x, &y) == 0);
}

static void test_jobs(void)
{
    HttpJobClock k;

    /* Finishes in time with RC 0, 5, 10, 20 and -1. */
    memset(&k, 0, sizeof(k));
    k.start = 1000; k.timeout = 2000;
    CHECK(http_job_step(&k, 1500, 0, 0) == HTTP_JOB_STEP_WAIT);
    CHECK(http_job_step(&k, 1600, 1, 5) == HTTP_JOB_STEP_SETTLED);
    CHECK(k.state == HTTP_JOB_DONE);
    CHECK(http_job_step(&k, 1700, 1, 5) == HTTP_JOB_STEP_WAIT);

    memset(&k, 0, sizeof(k));
    CHECK(http_job_step(&k, 1, 1, 10) == HTTP_JOB_STEP_SETTLED &&
          k.state == HTTP_JOB_FAILED);
    memset(&k, 0, sizeof(k));
    CHECK(http_job_step(&k, 1, 1, 20) == HTTP_JOB_STEP_SETTLED &&
          k.state == HTTP_JOB_FAILED);
    memset(&k, 0, sizeof(k));
    CHECK(http_job_step(&k, 1, 1, -1) == HTTP_JOB_STEP_SETTLED &&
          k.state == HTTP_JOB_FAILED);

    /* Times out, answers Ctrl-C inside the grace: timeout, whatever the RC. */
    memset(&k, 0, sizeof(k));
    k.start = 1000; k.timeout = 2000;
    CHECK(http_job_step(&k, 2999, 0, 0) == HTTP_JOB_STEP_WAIT);
    CHECK(http_job_step(&k, 3000, 0, 0) == HTTP_JOB_STEP_BREAK);
    CHECK(http_job_step(&k, 3001, 0, 0) == HTTP_JOB_STEP_WAIT);
    CHECK(http_job_step(&k, 3500, 1, 0) == HTTP_JOB_STEP_SETTLED);
    CHECK(k.state == HTTP_JOB_TIMEOUT);

    /* Ignores Ctrl-C: timeout once the grace is over, and it is left. */
    memset(&k, 0, sizeof(k));
    k.start = 1000; k.timeout = 2000;
    CHECK(http_job_step(&k, 3000, 0, 0) == HTTP_JOB_STEP_BREAK);
    CHECK(http_job_step(&k, 3000 + HTTP_JOB_GRACE_MS - 1, 0, 0) == HTTP_JOB_STEP_WAIT);
    CHECK(http_job_step(&k, 3000 + HTTP_JOB_GRACE_MS, 0, 0) == HTTP_JOB_STEP_SETTLED);
    CHECK(k.state == HTTP_JOB_TIMEOUT);

    /* No timeout: never broken.  And the clock wrapping is not an expiry. */
    memset(&k, 0, sizeof(k));
    k.start = 5;
    CHECK(http_job_step(&k, 0xfffffff0UL, 0, 0) == HTTP_JOB_STEP_WAIT);
    memset(&k, 0, sizeof(k));
    k.start = 0xfffffff0UL; k.timeout = 100;
    CHECK(http_job_step(&k, 0x20UL, 0, 0) == HTTP_JOB_STEP_WAIT);
    CHECK(http_job_step(&k, 0x60UL, 0, 0) == HTTP_JOB_STEP_BREAK);

    CHECK(strcmp(http_agent_state_name(HTTP_JOB_RUNNING), "running") == 0);
    CHECK(strcmp(http_agent_state_name(HTTP_JOB_DONE), "done") == 0);
    CHECK(strcmp(http_agent_state_name(HTTP_JOB_TIMEOUT), "timeout") == 0);
    CHECK(strcmp(http_agent_state_name(HTTP_JOB_FAILED), "failed") == 0);
}

static void test_kv(void)
{
    char          b[24];
    unsigned long u = 0;

    CHECK(http_agent_kv(b, sizeof(b), &u, "cpu", "68060"));
    CHECK(http_agent_kv_num(b, sizeof(b), &u, "rc", 20));
    CHECK(strcmp(b, "cpu=68060\nrc=20\n") == 0 && u == 16);
    CHECK(http_agent_kv(b, sizeof(b), &u, "x", "a\nb") == 1);
    CHECK(strcmp(b + 16, "x=a?b\n") == 0);
    CHECK(http_agent_kv(b, sizeof(b), &u, "long", "too long") == 0);
    CHECK(u == 22);
}

/* Every route the router answers has a row, every row's route answers to
   its own path, and /api and /api.json list each row with `enabled` as the
   switches say. */
static char api[16384];

static void test_api(void)
{
    static const int routes[] =
    {
        HTTP_AGENT_API, HTTP_AGENT_API_JSON, HTTP_AGENT_INFO,
        HTTP_AGENT_SCREEN, HTTP_AGENT_RUN, HTTP_AGENT_JOBS, HTTP_AGENT_JOB,
        HTTP_AGENT_TASKS, HTTP_AGENT_SIGNAL, HTTP_AGENT_INPUT,
        HTTP_AGENT_REBOOT
    };
    unsigned int  haves[4] = { 0, HTTP_AGENT_T, HTTP_AGENT_C,
                               HTTP_AGENT_T | HTTP_AGENT_C | HTTP_AGENT_F };
    unsigned long i, h, len;
    char          allow[96];

    for (i = 0; i < sizeof(routes) / sizeof(routes[0]); i++)
    {
        const HttpAgentEndpoint *e;
        unsigned long r;
        int found = 0;

        for (r = 0; (e = http_agent_endpoint(r)) != NULL; r++)
        {
            unsigned long id = 0;

            if (e->route != routes[i])
                continue;
            found = 1;
            CHECK(http_agent_allows(e->route, e->method));
            CHECK(e->example[0] != '\0');
            if (e->route == HTTP_AGENT_JOB)
                CHECK(http_agent_route("/jobs/1", &id) == e->route);
            else
                CHECK(http_agent_route(e->path, &id) == e->route);
        }
        CHECK(found);
    }

    CHECK(http_agent_allows(HTTP_AGENT_RUN, "POST"));
    CHECK(!http_agent_allows(HTTP_AGENT_RUN, "GET"));
    CHECK(http_agent_allows(HTTP_AGENT_INFO, "HEAD"));
    CHECK(http_agent_allows(HTTP_AGENT_JOB, "DELETE"));
    CHECK(!http_agent_allows(HTTP_AGENT_JOB, "PUT"));
    CHECK(http_agent_allow_list(HTTP_AGENT_JOB, allow, sizeof(allow)));
    CHECK(strcmp(allow, "GET, DELETE, HEAD, OPTIONS") == 0);
    CHECK(http_agent_allow_list(HTTP_AGENT_RUN, allow, sizeof(allow)));
    CHECK(strcmp(allow, "POST, OPTIONS") == 0);

    for (h = 0; h < 4; h++)
    {
        const HttpAgentEndpoint *e;
        unsigned long r;
        const char   *at;

        len = http_agent_api(api, sizeof(api), 0, haves[h], "1.2.3", "10.0.0.2");
        CHECK(len > 0 && len == strlen(api));
        CHECK(strncmp(api, "server=httpd\nversion=1.2.3\nformat=", 34) == 0);
        CHECK(strstr(api, "http://10.0.0.2/api") != NULL);
        CHECK(strstr(api, "HOST") == NULL);

        /* The blocks in table order, each with its own enabled line. */
        at = api;
        for (r = 0; (e = http_agent_endpoint(r)) != NULL; r++)
        {
            char line[96];
            const char *m, *p;

            snprintf(line, sizeof(line), "\nmethod=%s\npath=%s\nenabled=%s\n",
                     e->method, e->path,
                     http_agent_enabled(e, haves[h]) ? "yes" : "no");
            m = strstr(at, line);
            CHECK(m != NULL);
            if (m == NULL)
                break;
            p = strstr(m + 1, "\nstatus=");
            CHECK(p != NULL);
            at = m + 1;
        }

        CHECK(http_agent_api(api, sizeof(api), 1, haves[h], "1.2.3", "") > 0);
        CHECK(strstr(api, "\"server\":\"httpd\"") != NULL);
        CHECK(strstr(api, "http://AMIGA/api") != NULL);
    }

    CHECK(http_agent_enabled(http_agent_endpoint(0), 0));
    CHECK(http_agent_api(api, 64, 0, 0, "1", "h") == 0);
    CHECK(http_agent_api(api, 64, 1, 0, "1", "h") == 0);
}

int main(int argc, char **argv)
{
    /* `--json`: print /api.json with every switch on, for the ctest that
       parses it with Python's json. */
    if (argc > 1 && strcmp(argv[1], "--json") == 0)
    {
        if (http_agent_api(api, sizeof(api), 1,
                           HTTP_AGENT_T | HTTP_AGENT_C | HTTP_AGENT_F,
                           "test", "amiga") == 0)
            return 1;
        fputs(api, stdout);
        return 0;
    }

    test_api();
    test_routes();
    test_params();
    test_signals();
    test_keys();
    test_clicks();
    test_jobs();
    test_kv();

    printf("\n%d checks, %d failure(s)\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
