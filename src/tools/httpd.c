/* httpd: an HTTP server with read-write WebDAV for the machine's volumes.
 * SPDX-License-Identifier: MIT
 */

#include "toolsock.h"
#include "httppath.h"
#include "httplock.h"
#include "httpif.h"
#include "httpframe.h"
#include "httpws.h"
#include "httpterm.h"
#include "httpfb.h"
#include "httpdate.h"
#include "httpfs.h"
#include "httpstr.h"
#include "httpvol.h"
#include "httprequest.h"
#include "httphead.h"
#include "httpstatus.h"
#include "httpiperf.h"
#include "httpxml.h"
#include "httpagent.h"
#include "httpjob.h"
#include "httppng.h"
#include "tool_reboot.h"
#include "iperfcore.h"
#include "aminetxduo/version.h"
#include "aminetxduo/textconv.h"
#include "aminetxduo/rfb_encode.h"
#include "aminetxduo/pgo.h"

#include <devices/timer.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <proto/timer.h>

extern struct Device *TimerBase;        /* compat.c, for ReadEClock()     */

const char *const tool_name = "httpd";

static const char version_tag[] __attribute__((used)) =
    TOOL_VERSTAG("httpd");

#define TEMPLATE                                                        \
    "ROOT,PORT/N,ADDRESS=-a/K,CONNECTIONS=-m/N/K,TIMEOUT=-w/N/K,"       \
    "VERBOSE=-v/S,TRACE/S,TERMINAL=-T/S,PAGE/K,CONSOLE=-C/S,"           \
    "CONSOLEPAGE/K,FILES=-F/S,FILEPAGE/K"

enum
{
    ARG_ROOT = 0,
    ARG_PORT,
    ARG_ADDRESS,
    ARG_CONNECTIONS,
    ARG_TIMEOUT,
    ARG_VERBOSE,
    ARG_TRACE,
    ARG_TERMINAL,
    ARG_PAGE,
    ARG_CONSOLE,
    ARG_CONSOLEPAGE,
    ARG_FILES,
    ARG_FILEPAGE,
    ARG_COUNT
};

/* Where a bare -T looks for its page, in order.  The AmiNetXDuo: assign must
   match the one Install-AmiNetXDuo writes into S:User-Startup. */
static const char *const httpd_term_places[] = {
    "AmiNetXDuo:Terminal/shell.html",
    "PROGDIR:Terminal/shell.html",
    "PROGDIR:shell.html"
};

#define HTTPD_TERM_PLACES                                               \
    ((ULONG)(sizeof(httpd_term_places) / sizeof(httpd_term_places[0])))

/* The same three places for -C's page.  Both pages live in Terminal/, which is
   the drawer the installer copies whole. */
static const char *const httpd_console_places[] = {
    "AmiNetXDuo:Terminal/console.html",
    "PROGDIR:Terminal/console.html",
    "PROGDIR:console.html"
};

#define HTTPD_CONSOLE_PLACES                                            \
    ((ULONG)(sizeof(httpd_console_places) /                             \
             sizeof(httpd_console_places[0])))

/* The browser file manager is another self-contained page in the same
   installed drawer.  It speaks ordinary WebDAV back to this server. */
static const char *const httpd_files_places[] = {
    "AmiNetXDuo:Terminal/files.html",
    "PROGDIR:Terminal/files.html",
    "PROGDIR:files.html"
};

#define HTTPD_FILES_PLACES                                              \
    ((ULONG)(sizeof(httpd_files_places) / sizeof(httpd_files_places[0])))

/* --------------------------------------------------------------- limits --- */

#define HTTPD_CONN_MAX      16
#define HTTPD_CONN_DEFAULT   8

#define HTTPD_IN_MAX        2048    /* request line and headers together    */
#define HTTPD_OUT_MAX       2048    /* one send() worth of answer           */
/* A file goes out through its own buffer, taken when a connection first
   serves one and kept for as long as the connection lives.  out[] is one
   send() of headers; a file read 2 KB at a time was the download rate:
   6.5 ms a Read() on a CF card, so 100-150 KB/s on a machine whose socket
   alone moves 400+, and every 2 KB a segment and a half on the wire.  32 KB
   reads move 1.4 MB/s off the same card and leave the tail of one segment
   per 32 KB, not per 2.  Eight connections at 32 KB is 256 KB, and only for
   connections that have served a file; a machine that cannot spare it
   falls back to out[]. */
#define HTTPD_FILE_BUF     32768UL
#define HTTPD_CHUNK_MAX     1400    /* one generated piece, framed into out */
/* The request-body read/sink chunk.  Big so a bulk upload recv()s and
   Write()s a whole receive window at a time: at 512 bytes it did two dozen
   recv()+Write() rounds per window and WebDAV PUT sat at ~1.3 Mbit/s on a
   real A3000 whatever the network did (the socket drained slower than it
   filled, so the window sat at zero half the time).  16 KB clears the
   card's 8-segment window (11,680 bytes) in one read. */
#define HTTPD_BODY_BUF     16384UL
#define HTTPD_BODY_MAX     65536UL  /* a buffered request body: the XML     */
#define HTTPD_TIMEOUT_DEF     30UL  /* seconds of no progress               */

#define HTTPD_WS_IDLE_DEF     10UL  /* seconds before a quiet viewer loses it */
#define HTTPD_TERM_KEEP      300UL /* detached Shell's reconnect window      */
#define HTTPD_BACKLOG          8

#define HTTPD_WALK_MAX     20000UL

#define HTTPD_WALK_SLICE       1    /* directory entries acted on          */
#define HTTPD_COPY_SLICE       8    /* scratch-fulls of a file copied      */

#define HTTPD_WALK_DEPTH      24

#define HTTPD_FAILS_MAX        8
#define HTTPD_FAIL_MAX       768

#define HTTPD_LOCK_DEF      180UL   /* seconds granted when none was asked  */
/* The request-head limits, HTTPD_HEADERS_MAX and the header widths, are in
   httphead.h; the skimmer's, HTTPD_PROPS_MAX and the rest, in httpxml.h. */

/* How long WaitSelect() can sleep with nothing happening.  It is what makes
   Ctrl-C and the connection timeout noticed, and nothing else depends on it. */
#define HTTPD_TICK_MICROS  250000

/* And how long it can sleep with a tree walk outstanding.  Short, because the
   walk wants the processor, but not zero, which WaitSelect() reads as a poll
   and answers without yielding at all. */
#define HTTPD_WALK_MICROS    2000

/* ------------------------------------------------------------- terminal --- */

/* The one address the terminal answers on.  Checked before the path is
   resolved, so it never reaches the served drawer. */
#define HTTPD_TERM_URL      "/shell"

/* And the console's, on the same rule.  A second reserved name and not a
   parameter of the first: they are two apps, and a machine can be running
   either, both or neither. */
#define HTTPD_CONSOLE_URL   "/console"

/* A file called "files" beneath the served drawer remains reachable unless
   -F is enabled.  With -F this address belongs to the application, exactly as
   /shell belongs to -T. */
#define HTTPD_FILES_URL     "/files"

/* Sec-WebSocket-Key is 24 characters and the accept it produces is 28.  The
   key's width and HTTPD_WS_VERSION are in httphead.h with the header that
   carries them. */
#define HTTPD_WS_ACC_MAX    32

/* --------------------------------------------------------------- methods --- */

enum
{
    HTTPD_M_UNKNOWN = 0,
    HTTPD_M_GET,
    HTTPD_M_HEAD,
    HTTPD_M_OPTIONS,
    HTTPD_M_PROPFIND,
    HTTPD_M_PUT,
    HTTPD_M_DELETE,
    HTTPD_M_MKCOL,
    HTTPD_M_COPY,
    HTTPD_M_MOVE,
    HTTPD_M_PROPPATCH,
    HTTPD_M_LOCK,
    HTTPD_M_UNLOCK,
    HTTPD_M_POST
};

/* A method can carry a request body. */
#define HTTPD_F_BODY    0x01
/* Changes the tree: the lock check and the Destination check hang off this,
   so a verb added to the table gets both by saying what it is. */
#define HTTPD_F_WRITE   0x02
/* The body is written out as it arrives rather than held, so its length is
   the client's business and not HTTPD_BODY_MAX's.  PUT, and nothing else. */
#define HTTPD_F_UPLOAD  0x04

typedef struct HttpConn HttpConn;

/* What a request to one of the endpoints at /api carries past the pass it was
   parsed in: its query, and a POST's body.  Taken only for those requests. */
#define HTTPD_AGENT_Q_MAX       256
#define HTTPD_AGENT_BODY_MAX    1024

typedef struct HttpAgentReq
{
    char  query[HTTPD_AGENT_Q_MAX];
    UWORD len;
    UBYTE over;                     /* the body was longer than the buffer */
    char  body[HTTPD_AGENT_BODY_MAX + 1];
} HttpAgentReq;

typedef struct HttpMethod
{
    const char *name;
    UBYTE       id;
    UBYTE       flags;
    VOID      (*handle)(HttpConn *c);
    /* Where the request body goes.  NULL discards it, which is what a method
       with nothing to read from one wants. */
    VOID      (*sink)(HttpConn *c, const UBYTE *data, LONG len);
    /* Run once the head has been read and before a byte reaches the sink, so
       a PUT that cannot be started is refused before the client uploads
       anything.  FALSE when it has already answered. */
    BOOL      (*begin)(HttpConn *c);
} HttpMethod;

/* ----------------------------------------------------------- connections --- */

enum
{
    CONN_FREE = 0,
    CONN_REQUEST,       /* reading the request head                        */
    CONN_CONTINUE,      /* pushing the interim 100 out before the body     */
    CONN_BODY,          /* reading the body through the sink               */
    CONN_WALK,          /* a slice of a tree walk per pass, no socket work */
    CONN_SEND,          /* pushing out[], refilled by the producer         */
    CONN_DRAIN,         /* reading away a refused request's body           */
    CONN_WS,            /* the 101 has gone, this is frames from here on   */
    CONN_IPERF,         /* a slice of a throughput run per pass, as WALK   */
    CONN_FB,            /* the console: a screen grab per pass, and frames */
    CONN_JOB            /* a /run waiting for its command, no socket work  */
};

/* Where a tree walk has got to.  DELETE and COPY of a drawer are the only work
   here that carries a position between passes of the loop. */
enum
{
    WALK_NONE = 0,
    WALK_ENTER,         /* lock and examine what the path names            */
    WALK_SCAN,          /* one entry of the drawer being walked            */
    WALK_RMDIR,         /* the drawer itself, once it is empty             */
    WALK_MKDIR,         /* the copy's matching drawer                      */
    WALK_OPEN,          /* a file copy: both ends                          */
    WALK_FILE,          /* a file copy: one slice of it                    */
    WALK_SHUT,          /* a file copy: close, and carry the date over     */
    WALK_UP,            /* out of this drawer, on with the one above       */
    WALK_DONE
};

/* What the walk was for, and so what happens when it ends. */
enum
{
    WALK_FOR_DELETE = 0,    /* the DELETE method's own walk                */
    WALK_FOR_CLEAR,         /* the destination of a COPY or MOVE           */
    WALK_FOR_COPY,          /* the copy itself                             */
    WALK_FOR_MOVED          /* a moved source, once the copy is in place   */
};

enum
{
    PROD_NONE = 0,      /* what is in out[] is the whole answer            */
    PROD_FILE,          /* the rest of an open file                        */
    PROD_INDEX,         /* a generated HTML directory listing              */
    PROD_PROPFIND,      /* a generated 207 multistatus                     */
    PROD_MEM,           /* file_left bytes already in fbuf                 */
    PROD_PNG,           /* /screen.png, a band of rows a pass              */
    PROD_JOB            /* a job's output file, as UTF-8                   */
};

enum
{
    DIR_SELF = 0,       /* the collection's own entry                      */
    DIR_CHILDREN,
    DIR_TRAILER,
    DIR_DONE
};

struct HttpConn
{
    LONG    sock;                   /* -1 when the slot is free            */
    UBYTE   state;
    UBYTE   producer;
    UBYTE   keepalive;
    UBYTE   head_only;              /* HEAD: the headers without the body  */

    ULONG   progress;               /* seconds, when this last did anything */
    ULONG   requests;               /* served on this connection            */
    char    peer[TOOL_ADDR_STRLEN];

    ULONG   in_len;
    UBYTE   in[HTTPD_IN_MAX];

    /* what the request said: the headers in head, httphead.c's, and what
       this server made of them here */
    HttpHead head;
    const HttpMethod *method;
    HttpPath path;
    UBYTE   had_body;               /* a body arrived, whatever its length */
    UBYTE   framed;                 /* the whole head was read, so the     */
                                    /* body's length is known              */
    UBYTE   drain;                  /* a refused body still to be read away */
    ULONG   body_start;             /* seconds, when the body began         */
    ULONG   body_got;               /* bytes of it that have arrived        */
    HttpPath dest;                  /* what Destination: resolved to       */

    /* PUT: the temporary file the body goes to, until the rename */
    BPTR    put;
    char    put_temp[HTTP_PATH_MAX];
    LONG    put_err;                /* the DOS error that stopped it       */

    /* what the skimmer found in the body, httpxml.c's, and the one value
       of it that is an AmigaDOS date */
    HttpXml xml;
    struct DateStamp prop_date;

    /* a tree walk, carried between passes of the loop */
    UBYTE   walk;
    UBYTE   walk_for;
    UBYTE   walk_copy;              /* copying rather than deleting        */
    UBYTE   walk_one;               /* a single file, not a drawer         */
    UBYTE   walk_depth;
    UBYTE   walk_new;               /* the destination was not there before */
    UBYTE   walk_move;              /* the copy is half of a MOVE          */
    UBYTE   fails;                  /* <D:response> elements recorded      */
    ULONG   walk_steps;
    ULONG   walk_dirty;             /* bit d: something under depth d stayed */
    ULONG   walk_status;            /* what stopped a copy                 */
    ULONG   fails_len;
    BPTR    walk_lock;              /* the drawer being scanned right now  */
    UWORD   walk_seen;              /* subdrawers counted in this scan     */
    UWORD   walk_skip[HTTPD_WALK_DEPTH];    /* and walked, per level       */
    char    walk_src[HTTP_PATH_MAX];
    char    walk_dst[HTTP_PATH_MAX];
    char    fail_xml[HTTPD_FAIL_MAX];

    /* the answer */
    UBYTE   out[HTTPD_OUT_MAX];
    UBYTE  *fbuf;                   /* HTTPD_FILE_BUF, or NULL: see above  */
    UBYTE   out_in_fbuf;            /* out_len/out_sent index fbuf, not out */
    ULONG   out_len;
    ULONG   out_sent;
    ULONG   wrote;                  /* what send() has accepted, in total   */
    UBYTE   overflow;               /* the head did not fit, 500 instead */
    UBYTE   chunked;
    ULONG   status;

    /* where the body comes from */
    BPTR    file;
    ULONG   file_left;
    BPTR    dirlock;
    struct FileInfoBlock *fib;
    UBYTE   dir_stage;

    /* The terminal.  Present on every connection because the WebSocket is a
       state a connection enters rather than a second kind of connection: the
       same slot, the same buffers and the same event loop carry it. */
    UBYTE   is_term;                /* this request is for /shell          */
    UBYTE   is_console;             /* this request is for /console        */
    UBYTE   is_files;               /* this request is for /files          */
    UBYTE   is_volumes_root;        /* / in machine-wide volume mode       */
    UWORD   volume_index;           /* next mounted volume in a listing    */
    UBYTE   fb_owner;               /* this connection holds the console   */
    UBYTE   ws_owner;               /* this connection holds the Shell     */
    UBYTE   ws_take;                /* ?take=1: claim it from whoever has  */
    UBYTE   ws_fresh;               /* ?fresh=1: replay the prompt (first  */
    UBYTE   ws_slot;                /* ?session=0/1, default 0             */

    /* The endpoints at /api: which one, a /jobs/<id>'s id, and the job this
       connection waits on or reads. */
    UBYTE   agent;                  /* HTTP_AGENT_, 0 for anything else    */
    UBYTE   agent_reboot;           /* restart once this answer has left   */
    UBYTE   job_held;
    UBYTE   job_follow;             /* ?stream=1: send output as it comes  */
    UBYTE   job_wait;               /* nothing new yet: back to CONN_JOB   */
    ULONG   agent_id;
    ULONG   job_id;
    HttpAgentReq *areq;

    /* Everything after the 101 is httpterm.c's, and this is the whole of what
       that costs a connection here. */
    HttpTermSock ws;
};

static HttpConn *httpd_conn;

/* Shared scratches, static because a Shell command has 4 KB of stack.  Safe
   only because exactly one request is parsed and one answer produced per pass:
   the connections interleave between passes, never inside one. */
static char httpd_scratch[HTTPD_CHUNK_MAX];
/* x9: a local byte is up to three bytes of UTF-8 (U+0800 and up, which
   ISO-8859-2 and other codesets map to), and each escapes to three. */
static char httpd_escape[(HTTP_URL_MAX + HTTP_NAME_MAX + 2) * 9];
/* The request-body read buffer, static for the reason above and large for
   the reason at HTTPD_BODY_BUF.  Filled and drained inside one
   httpd_readable() pass, so it shares the "one request per pass" safety. */
static UBYTE httpd_body_buf[HTTPD_BODY_BUF];
static char httpd_text[HTTP_URL_MAX * 6];
static char httpd_href_buf[HTTP_URL_MAX + HTTP_NAME_MAX + 2];
static char httpd_target[HTTP_URL_MAX];
static char httpd_value[HTTP_URL_MAX];
static char httpd_page[512];

/* Filled and finished with inside one dispatch.  A path that outlives its
   handler must not be here: a walk spans passes, so its two paths and a COPY
   or MOVE's resolved destination live in the connection instead. */
static char     httpd_probe[HTTP_PATH_MAX];
static HttpPath httpd_ifpath;

/* The lock table is in httplock.c.  Static rather than allocated with the
   connections: a lock outlives the connection that took it. */
static ULONG    httpd_token_seed;
static ULONG    httpd_token_start;      /* the clock when the server started   */

static char        httpd_root_buf[HTTP_PATH_MAX];
static const char *httpd_root = "";
/* With no ROOT argument, / is a virtual list of mounted volumes. */
static BOOL   httpd_volumes = FALSE;
static ULONG  httpd_conns   = HTTPD_CONN_DEFAULT;
static ULONG  httpd_timeout = HTTPD_TIMEOUT_DEF;
static ULONG  httpd_ws_idle = HTTPD_WS_IDLE_DEF;
static ULONG  httpd_term_detached[HTTP_TERM_SLOTS];
static BOOL   httpd_verbose = FALSE;
static BOOL   httpd_trace   = FALSE;
/* The HTML file -T resolved to, and "" when -T was not given.  One string
   answers both questions, where the page is and whether there is a terminal at
   all, because there is no third state. */
static char   httpd_term_page[HTTP_PATH_MAX];
/* The same name with .gz on the end.  A name only, because whether a file of it
   exists is asked per request and not here, and "" when it would not fit. */
static char   httpd_term_gz[HTTP_PATH_MAX];
/* The console's page and its compressed sibling, on exactly the same rule:
   one string answers both where it is and whether there is a console. */
static char   httpd_console_page[HTTP_PATH_MAX];
static char   httpd_console_gz[HTTP_PATH_MAX];
/* The file manager's page and compressed sibling. */
static char   httpd_files_page[HTTP_PATH_MAX];
static char   httpd_files_gz[HTTP_PATH_MAX];

/* Which connection holds the console, or NULL.  A pointer and not a scan over
   fb_owner: the 101 goes out a pass before the session starts, and in between
   http_fb_available() is still true. */
static HttpConn *httpd_fb_owner;
static struct Library *httpd_sb = NULL;

static VOID httpd_term_expire(ULONG now)
{
    UWORD slot;

    for (slot = 0; slot < HTTP_TERM_SLOTS; slot++)
    {
        ULONG since = httpd_term_detached[slot];

        if (since != 0UL && now < since)
        {
            httpd_term_detached[slot] = now; /* the Amiga clock stepped back */
            continue;
        }
        if (since != 0UL && now - since >= HTTPD_TERM_KEEP)
        {
            (VOID)http_term_select(slot);
            http_term_stop();
            httpd_term_detached[slot] = 0;
        }
    }
}

/* ------------------------------------------------------------------- log --- */

/* CON: needs the layer lock of its screen, which the console holds for as long
   as a mouse button is down, so a log line written then deadlocks this task
   inside Write().  Dropped instead, and only when Output() is a console. */
static BOOL   httpd_log_console;        /* Output() is a console handler   */
static ULONG  httpd_log_dropped;

static BOOL httpd_may_log(VOID)
{
    if (!httpd_log_console || !http_fb_buttons_held())
        return TRUE;

    httpd_log_dropped++;
    return FALSE;
}

/* Once the console lets go, the dropped count goes out. */
static VOID httpd_log_resume(VOID)
{
    ULONG n = httpd_log_dropped;

    if (n == 0UL)
        return;

    if (httpd_log_console && http_fb_buttons_held())
        return;

    httpd_log_dropped = 0;
    tool_printf("[-] %lu log lines dropped (console button held)\n",
                (LONG)n);
    (VOID)Flush(Output());
}

static VOID httpd_log(const HttpConn *c, const char *fmt, LONG a, LONG b)
{
    if (!httpd_may_log())
        return;

    tool_printf("[%ld] ", (LONG)(c - httpd_conn));
    tool_printf(fmt, a, b);
    tool_printf("\n");
    (VOID)Flush(Output());
}

/* Not behind -v: this is the successful-session counterpart of the
   unconditional failure line.  The geometry is the one http_fb_start()
   selected now, not the possibly stale screen from the startup banner. */
static VOID httpd_log_console_start(const HttpConn *c,
                                    UWORD width, UWORD height, UWORD depth)
{
    if (!httpd_may_log())
        return;

    tool_printf("[%ld] console started: frontmost screen %ldx%ldx%ld\n",
                (LONG)(c - httpd_conn), (LONG)width, (LONG)height,
                (LONG)depth);
    (VOID)Flush(Output());
}

/* Every line the client sent, in the order it sent it. */
static VOID httpd_trace_head(const HttpConn *c, const UBYTE *head, ULONG len)
{
    ULONG i = 0;

    if (!httpd_may_log())
        return;

    while (i < len)
    {
        char  line[200];
        ULONG n = 0;

        while (i < len && head[i] != '\n')
        {
            if (head[i] != '\r' && n + 1UL < sizeof(line))
                line[n++] = (char)head[i];
            i++;
        }
        i++;

        line[n] = '\0';

        if (n > 0UL)
            tool_printf("[%ld] < %s\n", (LONG)(c - httpd_conn), (LONG)line);
    }

    (VOID)Flush(Output());
}

/* ------------------------------------------------------------- responding --- */

static VOID httpd_out(HttpConn *c, const char *text)
{
    ULONG used = c->out_len;

    if (!hs_append((char *)c->out, sizeof(c->out), &used, text))
    {
        c->overflow = 1;
        return;
    }

    c->out_len = used;
}

static VOID httpd_out_num(HttpConn *c, ULONG value)
{
    ULONG used = c->out_len;

    if (!hs_append_num((char *)c->out, sizeof(c->out), &used, value))
    {
        c->overflow = 1;
        return;
    }

    c->out_len = used;
}

static VOID httpd_begin(HttpConn *c, ULONG status)
{
    char  date[40];
    struct DateStamp ds;

    c->out_len  = 0;
    c->out_sent = 0;
    c->overflow = 0;
    c->status   = status;

    /* Keep a defined epoch fallback if dos.library does not fill the stamp. */
    ds.ds_Days   = 0;
    ds.ds_Minute = 0;
    ds.ds_Tick   = 0;
    (VOID)DateStamp(&ds);
    httpd_rfc1123(httpd_stamp_secs(&ds), date);

    httpd_out(c, "HTTP/1.1 ");
    httpd_out_num(c, status);
    httpd_out(c, " ");
    httpd_out(c, http_status_reason(status));
    httpd_out(c, "\r\nDate: ");
    httpd_out(c, date);
    httpd_out(c, "\r\nServer: AmiNetXDuo-httpd/" AMINETXDUO_VERSION "\r\n");
    /* RFC 8631: where a client that knows only the address finds the rest. */
    httpd_out(c, "Link: </api>; rel=\"service-desc\"\r\n");
}

static VOID httpd_header(HttpConn *c, const char *name, const char *value)
{
    httpd_out(c, name);
    httpd_out(c, ": ");
    httpd_out(c, value);
    httpd_out(c, "\r\n");
}

static VOID httpd_header_num(HttpConn *c, const char *name, ULONG value)
{
    httpd_out(c, name);
    httpd_out(c, ": ");
    httpd_out_num(c, value);
    httpd_out(c, "\r\n");
}

/* The methods there are, built from the table so that the answer cannot drift
   from what is dispatched. */
static VOID httpd_allow_header(HttpConn *c);

static VOID httpd_finish_head(HttpConn *c)
{
    httpd_header(c, "Connection", c->head.keepalive ? "keep-alive" : "close");
    httpd_out(c, "\r\n");

    if (c->overflow)
    {
        /* The head did not fit, so nothing about the answer can be trusted.
           The only safe answer left is a fixed reply, with the connection
           closed rather than left in an unknown frame. */
        static const char oops[] =
            "HTTP/1.1 500 Internal Server Error\r\n"
            "Content-Length: 0\r\nConnection: close\r\n\r\n";

        hs_copy((char *)c->out, sizeof(c->out), oops);
        c->out_len   = hs_len(oops);
        c->out_sent  = 0;
        c->status    = 500;
        c->head.keepalive = 0;
        c->producer  = PROD_NONE;
        c->chunked   = 0;
    }

    c->state = CONN_SEND;
}

/* A body whose length is not known until it has been produced.  HTTP/1.1 gets
   chunked framing; HTTP/1.0 has none, so the end of the body has to be the end
   of the connection. */
static VOID httpd_begin_stream(HttpConn *c)
{
    c->chunked = c->head.http11;

    if (c->chunked)
        httpd_header(c, "Transfer-Encoding", "chunked");
    else
        c->head.keepalive = 0;

    httpd_finish_head(c);
}

/* An answer that is a status line and nothing else.  204 carries no
   Content-Length at all, RFC 7230 8.1.2, and 201 after a PUT is the one
   answer a client reads before it will believe the file is there. */
static VOID httpd_empty(HttpConn *c, ULONG status)
{
    httpd_begin(c, status);

    if (status != 204)
        httpd_header_num(c, "Content-Length", 0);

    httpd_finish_head(c);
    c->producer = PROD_NONE;
}

/* A body that is already known in full: the errors, and the small answers. */
static VOID httpd_body_text(HttpConn *c, const char *type, const char *body)
{
    ULONG len = hs_len(body);

    httpd_header(c, "Content-Type", type);
    httpd_header_num(c, "Content-Length", len);
    httpd_finish_head(c);

    if (!c->head_only && !c->overflow)
        httpd_out(c, body);

    c->producer = PROD_NONE;
}

static VOID httpd_error(HttpConn *c, ULONG status, const char *detail)
{
    ULONG used = 0;
    BOOL  ok;

    httpd_begin(c, status);

    if (status == 405 || status == 501)
        httpd_allow_header(c);

    ok = hs_append(httpd_page, sizeof(httpd_page), &used,
                   "<html><head><title>");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, status);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used,
                         "</title></head><body><h1>");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, status);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, " ");
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used,
                         http_status_reason(status));
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, "</h1><p>");
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used,
                         (detail != NULL) ? detail : "");
    if (status == 404 || status == 405)
        ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used,
                             "</p><p>This server's endpoints are listed at "
                             "<a href=\"/api\">/api</a>.");
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used,
                         "</p></body></html>\r\n");

    if (!ok)
        hs_copy(httpd_page, sizeof(httpd_page), "error\r\n");

    /* A framing failure is not recoverable mid-connection: what follows in the
       stream is no longer known to be a request. */
    if (status == 400 || status == 413 || status == 414 || status == 431 ||
        status == 500 || status == 408)
        c->head.keepalive = 0;

    httpd_body_text(c, "text/html; charset=utf-8", httpd_page);
}

/* ---------------------------------------------------------------- clients --- */

/* Declared here because the walk is defined below and the connection has to be
   able to end one, the same way the Allow header is declared above the table it
   is generated from. */
static VOID httpd_walk_release(HttpConn *c);
static VOID httpd_iperf_release(HttpConn *c);
static VOID httpd_agent_release(HttpConn *c);

/* A PUT that never finished.  The temporary is deleted rather than left, so the
   client sees the old file or the new one and never a third thing. */
static VOID httpd_put_abandon(HttpConn *c)
{
    if (c->put != (BPTR)0)
    {
        (VOID)Close(c->put);
        c->put = (BPTR)0;
    }

    if (c->put_temp[0] != '\0')
    {
        (VOID)DeleteFile((CONST_STRPTR)c->put_temp);
        c->put_temp[0] = '\0';
    }
}

static VOID httpd_close(HttpConn *c)
{
    if (c->file != (BPTR)0)
    {
        (VOID)Close(c->file);
        c->file = (BPTR)0;
    }

    ami_free(c->fbuf);
    c->fbuf        = NULL;
    c->out_in_fbuf = 0;

    if (c->dirlock != (BPTR)0)
    {
        UnLock(c->dirlock);
        c->dirlock = (BPTR)0;
    }

    httpd_walk_release(c);
    httpd_put_abandon(c);
    httpd_iperf_release(c);
    httpd_agent_release(c);
    c->agent_reboot = 0;

    /* Keep the Shell briefly so this slot can be reattached after a browser
       reload or dropped connection. The event loop expires detached slots. */
    if (c->ws_owner)
    {
        httpd_term_detached[c->ws_slot] = httpd_now();
        c->ws_owner = 0;
    }

    /* The same for the console: the viewer has gone, so the screen buffers go
       with it.  AmigaOS reclaims nothing at process exit and nothing at
       connection exit either, so this is the only place they are given back. */
    if (c->fb_owner)
    {
        http_fb_stop();
        c->fb_owner = 0;
    }

    if (httpd_fb_owner == c)
        httpd_fb_owner = NULL;

    if (c->sock >= 0)
    {
        (VOID)tool_sock_close(httpd_sb, c->sock);
        c->sock = -1;
    }

    c->state    = CONN_FREE;
    c->producer = PROD_NONE;
    c->in_len   = 0;
    c->out_len  = 0;
    c->out_sent = 0;
}

static int httpd_xml_date(void *ctx, const char *text);

/* Between requests on a kept-alive connection.  The socket and whatever the
   client has already pipelined survive.  Everything about the last request does
   not. */
static VOID httpd_reset(HttpConn *c)
{
    if (c->file != (BPTR)0)
    {
        (VOID)Close(c->file);
        c->file = (BPTR)0;
    }

    if (c->dirlock != (BPTR)0)
    {
        UnLock(c->dirlock);
        c->dirlock = (BPTR)0;
    }

    httpd_walk_release(c);
    httpd_put_abandon(c);
    httpd_agent_release(c);

    c->state     = CONN_REQUEST;
    c->producer  = PROD_NONE;
    c->method    = NULL;
    c->out_len   = 0;
    c->out_sent  = 0;
    c->out_in_fbuf = 0;
    c->overflow  = 0;
    c->chunked   = 0;
    c->head_only = 0;
    c->file_left = 0;
    c->dir_stage = DIR_SELF;
    c->wrote     = 0;

    /* Everything a header said.  keepalive and http11 stay: a refusal made
       before the version is read answers with the connection's current
       state. */
    http_head_reset(&c->head);

    c->had_body    = 0;
    c->framed      = 0;
    c->drain       = 0;
    c->body_start  = 0;
    c->body_got    = 0;
    c->dest.path[0] = '\0';
    c->put_err     = 0;

    http_xml_reset(&c->xml);
    c->xml.date     = httpd_xml_date;
    c->xml.date_ctx = c;

    c->walk       = WALK_NONE;
    c->walk_move  = 0;
    c->walk_new   = 0;
    c->fails      = 0;
    c->fails_len  = 0;
    c->walk_status = 0;

    c->is_term       = 0;
    c->is_console    = 0;
    c->is_files      = 0;
    c->is_volumes_root = 0;
    c->volume_index    = 0;
    c->ws_take       = 0;
    c->ws_fresh      = 0;
    c->ws_slot       = 0;
    /* Not ws_owner: a connection that holds the Shell never comes back through
       here, it is in CONN_WS until it closes.  Clearing it would say the Shell
       is free while this connection is still typing into it. */
}

/* ------------------------------------------------------------ the volume --- */

/* One extra FileInfoBlock and one InfoData, taken once at startup: a Shell
   command has 4 KB of stack.  Both are only ever used inside a handler, which
   runs to completion in one pass of the loop. */
static struct FileInfoBlock *httpd_fib2;
static struct InfoData      *httpd_info;

/* Copy one live volume name out from under the DosList lock.  The lock is
   never carried across a producer pass: filesystem handlers can need the same
   list while this server is waiting for a client to read. */
static BOOL httpd_volume_at(UWORD wanted, char *out, ULONG outlen)
{
    return http_vol_at(wanted, out, outlen);
}

static HttpPathResult httpd_resolve_path(const char *target, HttpPath *out)
{
    return http_vol_resolve(httpd_volumes, httpd_root, target, out);
}

/* The state machine speaks in server terms; this narrow adapter is the only
   place its single-task scratch objects enter the filesystem-policy module. */
static ULONG httpd_dos_status(LONG err)
{
    return http_fs_status(err);
}

static BOOL httpd_parent(const char *path, char *out, ULONG outlen)
{
    return http_fs_parent(path, out, outlen);
}

static BOOL httpd_name_differs(const struct FileInfoBlock *fib,
                               const char *name)
{
    return http_fs_name_differs(fib, name);
}

static BOOL httpd_name_cut(const char *path, const char *name)
{
    return http_fs_name_cut(httpd_fib2, path, name);
}

static BOOL httpd_name_survives(const char *path, const char *name)
{
    return http_fs_name_survives(httpd_fib2, path, name);
}

static BOOL httpd_entry_is_link(LONG type)
{
    return http_fs_entry_is_link(type);
}

static VOID httpd_etag(ULONG size, const struct DateStamp *ds,
                       char *out, ULONG outlen)
{
    http_fs_etag(size, ds, out, outlen);
}

static VOID httpd_etag_of(const char *path, char *out, ULONG outlen)
{
    http_fs_etag_of(httpd_fib2, path, out, outlen);
}

static LONG httpd_kind(const char *path)
{
    return http_fs_kind(httpd_fib2, path);
}

static ULONG httpd_free_bytes(const char *path)
{
    return http_fs_free_bytes(httpd_info, path);
}

/* The URL a walked path corresponds to, escaped for an href.  In volume mode
   the first colon becomes the root's volume segment; a restricted share drops
   its configured document-root prefix as before. */
static const char *httpd_url_of(const char *path)
{
    if (http_path_url(httpd_volumes, httpd_root, path,
                      httpd_href_buf, sizeof(httpd_href_buf),
                      httpd_escape, sizeof(httpd_escape)) == 0UL)
        return NULL;

    return httpd_escape;
}

/* An href onto dst; FALSE, and nothing written, when there is none: a name
   that does not fit is refused, never shortened into another URL. */
static BOOL httpd_append_href(char *dst, ULONG dstlen, ULONG *used,
                              const char *href)
{
    return href != NULL && hs_append(dst, dstlen, used, href);
}

/* --------------------------------------------------------------- walking --- */

/* A walk advances by a slice per pass, so its position lives in the connection.
   There is one FileInfoBlock per connection, so a level remembers by ordinal
   and re-reads its drawer; walk_dirty is one bit per level. */

/* Everything below this level failed with it, so no drawer above can go and
   none of them can be retried. */
static VOID httpd_walk_mark(HttpConn *c)
{
    c->walk_dirty |= (1UL << (ULONG)(c->walk_depth + 1)) - 1UL;
}

/* One <D:response> for something that would not go.  Bounded twice over,
   HTTPD_FAILS_MAX of them and HTTPD_FAIL_MAX bytes of them. */
static VOID httpd_walk_failed(HttpConn *c, const char *path, ULONG status)
{
    ULONG used = c->fails_len;
    BOOL  ok;

    if (c->fails >= (UBYTE)HTTPD_FAILS_MAX)
        return;

    ok = hs_append(c->fail_xml, sizeof(c->fail_xml), &used,
                   "<D:response><D:href>");
    ok = ok && httpd_append_href(c->fail_xml, sizeof(c->fail_xml), &used,
                                 httpd_url_of(path));
    ok = ok && hs_append(c->fail_xml, sizeof(c->fail_xml), &used,
                         "</D:href><D:status>HTTP/1.1 ");
    ok = ok && hs_append_num(c->fail_xml, sizeof(c->fail_xml), &used, status);
    ok = ok && hs_append(c->fail_xml, sizeof(c->fail_xml), &used, " ");
    ok = ok && hs_append(c->fail_xml, sizeof(c->fail_xml), &used,
                         http_status_reason(status));
    ok = ok && hs_append(c->fail_xml, sizeof(c->fail_xml), &used,
                         "</D:status></D:response>\n");

    if (!ok)
    {
        /* It did not fit, so the one before it is the last.  The count goes
           to the ceiling so nothing tries to add another. */
        c->fail_xml[c->fails_len] = '\0';
        c->fails = (UBYTE)HTTPD_FAILS_MAX;
        return;
    }

    c->fails_len = used;
    c->fails++;
}

/* Every lock a walk is holding.  Called when it ends, and when the connection
   goes away under it. */
static VOID httpd_walk_release(HttpConn *c)
{
    if (c->walk_lock != (BPTR)0)
    {
        UnLock(c->walk_lock);
        c->walk_lock = (BPTR)0;
    }

    c->walk = WALK_NONE;
}

static VOID httpd_walk_begin(HttpConn *c, UBYTE what, BOOL copy, UBYTE first)
{
    httpd_walk_release(c);

    c->walk_skip[0] = 0;
    c->walk_seen    = 0;
    c->walk_for   = what;
    c->walk_copy  = copy ? 1 : 0;
    c->walk_one   = 0;
    c->walk_depth = 0;
    c->walk_dirty = 0;
    c->walk_steps = 0;
    c->walk       = first;
    c->state      = CONN_WALK;
}

/* The 204 or the 207, once a walk that was asked for by name has finished. */
static VOID httpd_walk_answer(HttpConn *c, ULONG plain)
{
    ULONG used = 0;
    BOOL  ok;

    if (c->fails == 0)
    {
        httpd_empty(c, plain);
        return;
    }

    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                   "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                   "<D:multistatus xmlns:D=\"DAV:\">\n");
    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         c->fail_xml);
    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         "</D:multistatus>\n");

    if (!ok)
    {
        httpd_error(c, 500, "that answer did not fit");
        return;
    }

    httpd_begin(c, 207);
    httpd_body_text(c, "text/xml; charset=utf-8", httpd_scratch);
}

/* The copy half of a COPY or a MOVE, once the destination is out of the way.  A
   MOVE tries Rename() first and falls back on ERROR_RENAME_ACROSS_DEVICES:
   guessing from the device names is wrong across an assign. */
static VOID httpd_walk_copy_stage(HttpConn *c)
{
    LONG kind;

    if (c->walk_move)
    {
        LONG err;

        if (Rename((CONST_STRPTR)c->path.path, (CONST_STRPTR)c->dest.path))
        {
            /* The source name is gone, so nothing is holding it any more. */
            httplock_drop(c->path.path);
            httpd_empty(c, c->walk_new ? 201 : 204);
            return;
        }

        err = IoErr();

        if (err != ERROR_RENAME_ACROSS_DEVICES)
        {
            httpd_error(c, httpd_dos_status(err), "that cannot be moved");
            return;
        }
    }

    kind = httpd_kind(c->path.path);
    if (kind < 0)
    {
        httpd_error(c, 404, "there is nothing there to copy");
        return;
    }

    hs_copy(c->walk_src, sizeof(c->walk_src), c->path.path);
    hs_copy(c->walk_dst, sizeof(c->walk_dst), c->dest.path);

    c->fails     = 0;
    c->fails_len = 0;
    c->fail_xml[0] = '\0';
    c->walk_status = 0;

    if (kind == 0)
    {
        httpd_walk_begin(c, WALK_FOR_COPY, TRUE, WALK_OPEN);
        c->walk_one = 1;
        return;
    }

    /* Depth: 0 on a collection copies the collection and not what is in it,
       RFC 4918 9.8.3.  A MOVE is always infinity. */
    if (!c->walk_move && c->head.depth == 0)
    {
        BPTR made = CreateDir((CONST_STRPTR)c->dest.path);

        if (made == (BPTR)0)
        {
            httpd_error(c, httpd_dos_status(IoErr()),
                        "that drawer cannot be made");
            return;
        }
        UnLock(made);

        httpd_empty(c, c->walk_new ? 201 : 204);
        return;
    }

    httpd_walk_begin(c, WALK_FOR_COPY, TRUE, WALK_MKDIR);
}

static VOID httpd_log_status(HttpConn *c);

/* A walk has reached WALK_DONE.  What happens next is what it was for. */
static VOID httpd_walk_end(HttpConn *c)
{
    httpd_walk_release(c);

    switch (c->walk_for)
    {
        case WALK_FOR_DELETE:
            /* RFC 4918 9.6.  Only when the whole tree went: a name that is
               still there is still the resource its lock was taken on. */
            if (c->fails == 0)
                httplock_drop(c->path.path);
            httpd_walk_answer(c, 204);
            break;

        case WALK_FOR_CLEAR:
            if (c->fails != 0 || c->walk_status != 0)
            {
                httpd_error(c, (c->walk_status != 0) ? c->walk_status : 409,
                            "existing destination cannot be removed");
                break;
            }
            httpd_walk_copy_stage(c);
            break;

        case WALK_FOR_COPY:
            /* Nonfatal to an ordinary COPY, which can report a 207.
               Fatal to the second half of a MOVE: deleting the source
               after even one skipped entry turns this into data loss. */
            if (c->walk_status != 0 || c->fails != 0)
            {
                httpd_walk_answer(c, 500);
                break;
            }

            if (!c->walk_move)
            {
                httpd_walk_answer(c, c->walk_new ? 201 : 204);
                break;
            }

            /* The copy is in place, so the original goes, and only now, so that
               a copy that failed has cost the client nothing. */
            hs_copy(c->walk_src, sizeof(c->walk_src), c->path.path);
            httpd_walk_begin(c, WALK_FOR_MOVED, FALSE, WALK_ENTER);
            break;

        default:                        /* WALK_FOR_MOVED                  */
            if (c->fails == 0)
                httplock_drop(c->path.path);
            httpd_walk_answer(c, c->walk_new ? 201 : 204);
            break;
    }

    /* A walk that has started another one has not answered yet. */
    if (c->state != CONN_WALK)
        httpd_log_status(c);
}

/* One slice.  Called once per pass of the event loop for every connection that
   is walking: a bounded amount of AmigaDOS, then return. */
static VOID httpd_walk_slice(HttpConn *c)
{
    ULONG n;

    for (n = 0; n < (ULONG)HTTPD_WALK_SLICE && c->walk != WALK_DONE; n++)
    {
        if (++c->walk_steps > HTTPD_WALK_MAX)
        {
            httpd_walk_failed(c, c->walk_src, 500);
            c->walk_status = 500;
            c->walk = WALK_DONE;
            break;
        }

        switch (c->walk)
        {
            case WALK_ENTER:
            {
                BPTR lock = Lock((CONST_STRPTR)c->walk_src, ACCESS_READ);

                if (lock == (BPTR)0)
                {
                    httpd_walk_failed(c, c->walk_src,
                                      httpd_dos_status(IoErr()));
                    httpd_walk_mark(c);
                    c->walk = WALK_UP;
                    break;
                }

                if (!Examine(lock, c->fib))
                {
                    UnLock(lock);
                    httpd_walk_failed(c, c->walk_src, 500);
                    httpd_walk_mark(c);
                    c->walk = WALK_UP;
                    break;
                }

                /* A file only reaches here as the whole of a DELETE: one
                   inside a drawer goes in the scan, and a file copy starts at
                   WALK_OPEN. */
                if (c->fib->fib_DirEntryType <= 0)
                {
                    UnLock(lock);

                    if (!DeleteFile((CONST_STRPTR)c->walk_src))
                    {
                        httpd_walk_failed(c, c->walk_src,
                                          httpd_dos_status(IoErr()));
                        httpd_walk_mark(c);
                    }

                    c->walk = WALK_UP;
                    break;
                }

                c->walk_lock = lock;
                c->walk_seen = 0;
                c->walk = WALK_SCAN;
                break;
            }

            case WALK_MKDIR:
            {
                const char *name = (c->walk_depth == 0U)
                                       ? c->dest.name
                                       : (const char *)c->fib->fib_FileName;
                BPTR made;

                /* Every child can cross onto a filesystem with a shorter
                   name limit, where a successful CreateDir() can mean a
                   different, cut name. */
                if (!httpd_name_survives(c->walk_dst, name))
                {
                    c->walk_status = 400;
                    httpd_walk_failed(c, c->walk_dst, 400);
                    c->walk = WALK_DONE;
                    break;
                }

                made = CreateDir((CONST_STRPTR)c->walk_dst);

                if (made == (BPTR)0)
                {
                    /* Nothing below a drawer that cannot be made is going to
                       land either, so the copy stops rather than failing once
                       per file underneath it. */
                    c->walk_status = httpd_dos_status(IoErr());
                    httpd_walk_failed(c, c->walk_dst, c->walk_status);
                    c->walk = WALK_DONE;
                    break;
                }

                UnLock(made);

                /* A level of a copy is the drawer first and the source lock
                   second, so WALK_ENTER is the same step for both walks. */
                c->walk = WALK_ENTER;
                break;
            }

            case WALK_SCAN:
            {
                if (c->walk_lock == (BPTR)0)
                {
                    httpd_walk_failed(c, c->walk_src, 500);
                    httpd_walk_mark(c);
                    c->walk_status = 500;
                    c->walk = WALK_DONE;
                    break;
                }

                if (!ExNext(c->walk_lock, c->fib))
                {
                    LONG err = IoErr();

                    UnLock(c->walk_lock);
                    c->walk_lock = (BPTR)0;

                    /* False means both ordinary end-of-directory and a read
                       failure.  Treating both as the former made a COPY omit
                       the unread tail and still answer success. */
                    if (err != ERROR_NO_MORE_ENTRIES)
                    {
                        httpd_walk_failed(c, c->walk_src, 500);
                        httpd_walk_mark(c);

                        if (c->walk_copy)
                        {
                            c->walk_status = 500;
                            c->walk = WALK_DONE;
                        }
                        else
                        {
                            /* Do not remove a drawer whose contents could not
                               be enumerated.  The entries already removed are
                               reported as a partial DELETE through the 207. */
                            c->walk = WALK_UP;
                        }
                        break;
                    }

                    /* Nothing left, and no subdrawer this pass was going to
                       take, so this level is finished with. */
                    c->walk = c->walk_copy ? WALK_UP : WALK_RMDIR;
                    break;
                }

                /* A link is not walked through, whatever it points at, and
                   this is the only place one can be recognised.  The entry
                   itself still goes on a DELETE. */
                if (httpd_entry_is_link((LONG)c->fib->fib_DirEntryType))
                {
                    if (!http_path_join(c->walk_src, sizeof(c->walk_src),
                                        (const char *)c->fib->fib_FileName))
                    {
                        httpd_walk_failed(c, c->walk_src, 414);
                        httpd_walk_mark(c);
                        break;
                    }

                    if (c->walk_copy)
                    {
                        /* Copying it would copy what it points at, which is
                           not what was asked for and can be outside the tree
                           entirely. */
                        httpd_walk_failed(c, c->walk_src, 403);
                        httpd_walk_mark(c);
                    }
                    else if (!DeleteFile((CONST_STRPTR)c->walk_src))
                    {
                        httpd_walk_failed(c, c->walk_src,
                                          httpd_dos_status(IoErr()));
                        httpd_walk_mark(c);
                    }

                    http_path_up(c->walk_src);
                    break;
                }

                if (c->fib->fib_DirEntryType > 0)
                {
                    /* The (skip + 1)th subdrawer of this level is the one
                       that has not been walked yet.  Everything before it
                       has, and is either gone or was named as a failure. */
                    c->walk_seen++;

                    if (c->walk_seen <= c->walk_skip[c->walk_depth])
                        break;

                    if (c->walk_depth + 1 >= (UWORD)HTTPD_WALK_DEPTH)
                    {
                        httpd_walk_failed(c, c->walk_src, 409);
                        httpd_walk_mark(c);
                        c->walk_skip[c->walk_depth]++;
                        break;
                    }

                    if (!http_path_join(c->walk_src, sizeof(c->walk_src),
                                        (const char *)c->fib->fib_FileName) ||
                        (c->walk_copy &&
                         !http_path_join(c->walk_dst, sizeof(c->walk_dst),
                                         (const char *)c->fib->fib_FileName)))
                    {
                        httpd_walk_failed(c, c->walk_src, 414);
                        httpd_walk_mark(c);
                        c->walk_skip[c->walk_depth]++;
                        break;
                    }

                    /* The scan of this level is abandoned rather than kept:
                       the FileInfoBlock is about to be the subdrawer's, and
                       the ordinal is what brings this level back. */
                    UnLock(c->walk_lock);
                    c->walk_lock = (BPTR)0;

                    c->walk_skip[c->walk_depth]++;
                    c->walk_depth++;
                    c->walk_skip[c->walk_depth] = 0;
                    c->walk = c->walk_copy ? WALK_MKDIR : WALK_ENTER;
                    break;
                }

                if (!http_path_join(c->walk_src, sizeof(c->walk_src),
                                    (const char *)c->fib->fib_FileName))
                {
                    httpd_walk_failed(c, c->walk_src, 414);
                    httpd_walk_mark(c);
                    break;
                }

                if (c->walk_copy)
                {
                    LONG dst_kind;

                    if (!http_path_join(c->walk_dst, sizeof(c->walk_dst),
                                        (const char *)c->fib->fib_FileName))
                    {
                        http_path_up(c->walk_src);
                        c->walk_status = 414;
                        httpd_walk_failed(c, c->walk_src, 414);
                        c->walk = WALK_DONE;
                        break;
                    }

                    dst_kind = httpd_kind(c->walk_dst);

                    /* A drawer is read again once per subdrawer, so a
                       file already at the far end was copied on an earlier
                       pass.  It must be there under this exact name. */
                    if (dst_kind >= 0)
                    {
                        if (httpd_name_cut(
                                c->walk_dst,
                                (const char *)c->fib->fib_FileName))
                        {
                            c->walk_status = 400;
                            httpd_walk_failed(c, c->walk_dst, 400);
                            c->walk = WALK_DONE;
                            break;
                        }

                        http_path_up(c->walk_src);
                        http_path_up(c->walk_dst);
                        break;
                    }

                    if (!httpd_name_survives(
                            c->walk_dst,
                            (const char *)c->fib->fib_FileName))
                    {
                        c->walk_status = 400;
                        httpd_walk_failed(c, c->walk_dst, 400);
                        c->walk = WALK_DONE;
                        break;
                    }

                    c->walk = WALK_OPEN;
                    break;
                }

                if (!DeleteFile((CONST_STRPTR)c->walk_src))
                {
                    httpd_walk_failed(c, c->walk_src,
                                      httpd_dos_status(IoErr()));
                    httpd_walk_mark(c);
                }

                http_path_up(c->walk_src);
                break;
            }

            case WALK_RMDIR:
            {
                LONG err;

                if (DeleteFile((CONST_STRPTR)c->walk_src))
                {
                    c->walk = WALK_UP;
                    break;
                }

                err = IoErr();

                if (err == ERROR_DIRECTORY_NOT_EMPTY &&
                    (c->walk_dirty & (1UL << (ULONG)c->walk_depth)) == 0UL)
                {
                    /* ExNext() is not promised across the deletions it
                       just made, so the scan is what is wrong.  Nothing
                       here failed, so going round again terminates. */
                    c->walk_skip[c->walk_depth] = 0;
                    c->walk = WALK_ENTER;
                    break;
                }

                /* A drawer that is only still full has already had whatever
                   is in it named, and naming the drawer as well is noise the
                   client cannot act on. */
                if (err != ERROR_DIRECTORY_NOT_EMPTY)
                    httpd_walk_failed(c, c->walk_src, httpd_dos_status(err));

                httpd_walk_mark(c);
                c->walk = WALK_UP;
                break;
            }

            case WALK_OPEN:
                c->file = Open((CONST_STRPTR)c->walk_src, MODE_OLDFILE);
                if (c->file == (BPTR)0)
                {
                    c->walk_status = httpd_dos_status(IoErr());
                    httpd_walk_failed(c, c->walk_src, c->walk_status);
                    c->walk = WALK_DONE;
                    break;
                }

                c->put = Open((CONST_STRPTR)c->walk_dst, MODE_NEWFILE);
                if (c->put == (BPTR)0)
                {
                    c->walk_status = httpd_dos_status(IoErr());
                    httpd_walk_failed(c, c->walk_dst, c->walk_status);
                    (VOID)Close(c->file);
                    c->file = (BPTR)0;
                    c->walk = WALK_DONE;
                    break;
                }

                /* The half-written destination is the temporary as far as
                   httpd_put_abandon() is concerned, so a client that hangs up
                   in the middle of a copy leaves no part-file behind. */
                hs_copy(c->put_temp, sizeof(c->put_temp), c->walk_dst);

                c->walk = WALK_FILE;
                break;

            case WALK_FILE:
            {
                ULONG k;

                for (k = 0; k < (ULONG)HTTPD_COPY_SLICE; k++)
                {
                    LONG got = Read(c->file, (APTR)httpd_scratch,
                                    (LONG)sizeof(httpd_scratch));

                    if (got < 0)
                    {
                        c->walk_status = 500;
                        httpd_walk_failed(c, c->walk_src, 500);
                        c->walk = WALK_DONE;
                        break;
                    }

                    if (got == 0)
                    {
                        c->walk = WALK_SHUT;
                        break;
                    }

                    if (Write(c->put, (APTR)httpd_scratch, got) != got)
                    {
                        c->walk_status = httpd_dos_status(IoErr());
                        httpd_walk_failed(c, c->walk_dst, c->walk_status);
                        c->walk = WALK_DONE;
                        break;
                    }
                }
                break;
            }

            case WALK_SHUT:
            {
                BPTR lock;
                LONG err = 0;

                if (Close(c->put) == 0)
                {
                    err = IoErr();
                    if (err == 0)
                        err = ERROR_DISK_FULL;
                }
                c->put = (BPTR)0;
                (VOID)Close(c->file);
                c->file = (BPTR)0;

                if (err != 0)
                {
                    c->walk_status = httpd_dos_status(err);
                    httpd_walk_failed(c, c->walk_dst, c->walk_status);
                    httpd_put_abandon(c);
                    c->walk = WALK_DONE;
                    break;
                }

                c->put_temp[0] = '\0';

                /* The date and the protection bits follow the file.
                   httpd_fib2 and not c->fib, which is holding the place in
                   the drawer this file came out of. */
                lock = Lock((CONST_STRPTR)c->walk_src, ACCESS_READ);
                if (lock != (BPTR)0)
                {
                    if (httpd_fib2 != NULL && Examine(lock, httpd_fib2))
                    {
                        (VOID)SetFileDate((CONST_STRPTR)c->walk_dst,
                                          &httpd_fib2->fib_Date);
                        (VOID)SetProtection(
                            (CONST_STRPTR)c->walk_dst,
                            (LONG)httpd_fib2->fib_Protection);
                    }
                    UnLock(lock);
                }

                if (c->walk_one)
                {
                    c->walk = WALK_DONE;
                    break;
                }

                http_path_up(c->walk_src);
                http_path_up(c->walk_dst);
                c->walk = WALK_SCAN;
                break;
            }

            default:                    /* WALK_UP                         */
                if (c->walk_lock != (BPTR)0)
                {
                    UnLock(c->walk_lock);
                    c->walk_lock = (BPTR)0;
                }

                if (c->walk_depth == 0)
                {
                    c->walk = WALK_DONE;
                    break;
                }

                http_path_up(c->walk_src);
                if (c->walk_copy)
                    http_path_up(c->walk_dst);

                c->walk_depth--;
                c->walk = WALK_ENTER;   /* the ordinal takes it on from here */
                break;
        }
    }

    /* A walk that is getting somewhere is a connection that is getting
       somewhere, or the no-progress timeout would close it under itself. */
    c->progress = httpd_now();

    if (c->walk == WALK_DONE)
        httpd_walk_end(c);
}

/* --------------------------------------------------------------- locking --- */

/* Class 2 is not an extra: Finder reads a `DAV: 1` answer as a share it cannot
   write to, so the lock table is what makes macOS write at all.  Exclusive
   write locks only.  The table and the rules are in httplock.c. */

/* The 423 that tells a client to take a lock rather than to keep retrying. */
static VOID httpd_locked(HttpConn *c)
{
    httpd_begin(c, 423);
    httpd_body_text(c, "text/xml; charset=utf-8",
                    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                    "<D:error xmlns:D=\"DAV:\">"
                    "<D:lock-token-submitted/></D:error>\n");
}

static HttpLock *httpd_lock_on(const char *path)
{
    return httplock_on(path, httpd_now());
}

static BOOL httpd_holds(const HttpConn *c, const HttpLock *l)
{
    return httplock_held(c->head.iftoken[0], c->head.iftoken[1], l) ? TRUE : FALSE;
}

static BOOL httpd_lock_allows(HttpConn *c, const char *path)
{
    if (httplock_allows(c->head.iftoken[0], c->head.iftoken[1], path, httpd_now()))
        return TRUE;

    httpd_locked(c);

    return FALSE;
}

/* The same question asked downwards as well.  DELETE and MOVE take everything
   below the address with them, so a lock on something inside stops them,
   RFC 4918 9.6.1. */
static BOOL httpd_lock_allows_tree(HttpConn *c, const char *path)
{
    if (httplock_allows_tree(c->head.iftoken[0], c->head.iftoken[1], path, httpd_now()))
        return TRUE;

    httpd_locked(c);

    return FALSE;
}

/* The lock on the drawer this address is in.  See httplock.h for why. */
static BOOL httpd_lock_allows_parent(HttpConn *c, const char *path)
{
    if (httplock_allows_parent(c->head.iftoken[0], c->head.iftoken[1], path, httpd_now()))
        return TRUE;

    httpd_locked(c);

    return FALSE;
}

/* "opaquelocktoken:" and 32 hex digits.  There is no entropy source on this
   machine, so two properties are aimed at instead: a token is never issued
   twice in a run, and one from a previous run names no lock in this one. */
static VOID httpd_make_token(char *out, ULONG outlen)
{
    static const char hex[] = "0123456789abcdef";
    static ULONG      count;

    ULONG used = 0;
    ULONG word[4];
    ULONG w;
    LONG  shift;

    count++;

    /* Four words, each stepped from the last, so the whole 128 bits move
       rather than the low ones repeating a pattern the high ones set. */
    word[0] = httpd_token_start ^ count;
    word[1] = httpd_now();
    word[2] = httpd_token_seed;
    word[3] = count;

    for (w = 0; w < 4UL; w++)
    {
        httpd_token_seed = (httpd_token_seed * 1103515245UL) + 12345UL;
        word[w] ^= httpd_token_seed;
        word[w] ^= word[w] >> 13;
        word[w]  = (word[w] * 2654435761UL) + w;
    }

    out[0] = '\0';
    (VOID)hs_append(out, outlen, &used, "opaquelocktoken:");

    for (w = 0; w < 4UL; w++)
    {
        for (shift = 28; shift >= 0; shift -= 4)
        {
            char one[2];

            one[0] = hex[(word[w] >> (ULONG)shift) & 0xfUL];
            one[1] = '\0';
            (VOID)hs_append(out, outlen, &used, one);
        }
    }
}

/* One <D:activelock>.  Appended rather than returned, so the caller decides
   what element it goes inside. */
static BOOL httpd_activelock(const HttpLock *l, char *out, ULONG outlen,
                             ULONG *used)
{
    BOOL ok;

    ok = hs_append(out, outlen, used,
                   "<D:activelock><D:locktype><D:write/></D:locktype>"
                   "<D:lockscope><D:exclusive/></D:lockscope><D:depth>");
    ok = ok && hs_append(out, outlen, used,
                         (l->depth != 0) ? "infinity" : "0");
    ok = ok && hs_append(out, outlen, used, "</D:depth>");

    if (l->owner[0] != '\0')
    {
        (VOID)http_xml_escape(l->owner, httpd_text, sizeof(httpd_text));
        ok = ok && hs_append(out, outlen, used, "<D:owner>");
        ok = ok && hs_append(out, outlen, used, httpd_text);
        ok = ok && hs_append(out, outlen, used, "</D:owner>");
    }

    ok = ok && hs_append(out, outlen, used, "<D:timeout>Second-");
    ok = ok && hs_append_num(out, outlen, used, l->timeout);
    ok = ok && hs_append(out, outlen, used,
                         "</D:timeout><D:locktoken><D:href>");
    ok = ok && hs_append(out, outlen, used, l->token);
    ok = ok && hs_append(out, outlen, used,
                         "</D:href></D:locktoken><D:lockroot><D:href>");
    ok = ok && httpd_append_href(out, outlen, used, httpd_url_of(l->path));
    ok = ok && hs_append(out, outlen, used,
                         "</D:href></D:lockroot></D:activelock>");

    return ok;
}

/* -------------------------------------------------------------- skimming --- */

/* The skimmer is httpxml.c.  What it hands back here is the one property
   value that maps to an AmigaDOS call: the modification time, which the 207
   reports as set only when it parsed. */
static int httpd_xml_date(void *ctx, const char *text)
{
    HttpConn *c = (HttpConn *)ctx;

    return httpd_parse_rfc1123(text, &c->prop_date) ? 1 : 0;
}

/* Every method that reads XML reads it the same way.  PROPPATCH's <prop> is a
   set of values and PROPFIND's is a list of names, and only the skimmer's
   caller knows which method this is. */
static VOID httpd_sink_xml(HttpConn *c, const UBYTE *data, LONG len)
{
    c->xml.propfind = (c->method != NULL &&
                       c->method->id == (UBYTE)HTTPD_M_PROPFIND) ? 1 : 0;
    http_xml_feed(&c->xml, data, len);
}

/* ------------------------------------------------------------- the answer --- */

/* A collection's href always ends in a slash: Finder and the Windows
   redirector both treat the trailing slash as part of the identity of a
   collection. */
static const char *httpd_href(const HttpPath *p, const char *child, BOOL dir)
{
    ULONG used = 0;
    BOOL  ok;

    ok = hs_append(httpd_href_buf, sizeof(httpd_href_buf), &used, p->url);

    if (child != NULL)
    {
        if (used > 0UL && httpd_href_buf[used - 1] != '/')
            ok = ok && hs_append(httpd_href_buf, sizeof(httpd_href_buf), &used,
                                 "/");
        ok = ok && hs_append(httpd_href_buf, sizeof(httpd_href_buf), &used,
                             child);
    }

    if (dir && used > 0UL && httpd_href_buf[used - 1] != '/')
        ok = ok && hs_append(httpd_href_buf, sizeof(httpd_href_buf), &used, "/");

    if (!ok)
        return NULL;

    /* Percent-encoding leaves no &, < or > behind, so an escaped href needs
       no XML escaping on top of it. */
    if (http_url_escape(httpd_href_buf, httpd_escape,
                        sizeof(httpd_escape)) == 0UL)
        return NULL;

    return httpd_escape;
}

/* Whether this property belongs in the 207, and a note that it was asked for:
   http_xml_want(), over what the skimmer found. */
static BOOL httpd_pf_want(HttpConn *c, const char *name)
{
    return http_xml_want(&c->xml, name) ? TRUE : FALSE;
}

static ULONG httpd_propfind_entry(HttpConn *c, const char *href, const char *name,
                                  const char *path,
                                  BOOL is_dir, ULONG size,
                                  const struct DateStamp *date)
{
    BOOL names_only = (c->xml.pf_mode == (UBYTE)HTTPD_PF_PROPNAME) ? TRUE : FALSE;
    const HttpLock *l = (path != NULL) ? httpd_lock_on(path) : NULL;
    char  modified[40];
    char  created[32];
    ULONG used = 0;
    ULONG secs = httpd_stamp_secs(date);
    BOOL  ok;

    httpd_rfc1123(secs, modified);
    httpd_iso8601(secs, created);

    (VOID)http_xml_escape_name(name, httpd_text, sizeof(httpd_text));

    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                   "<D:response><D:href>");
    ok = ok && httpd_append_href(httpd_scratch, sizeof(httpd_scratch), &used,
                                 href);
    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         "</D:href><D:propstat><D:prop>");

    if (httpd_pf_want(c, "displayname"))
    {
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:displayname>");
        if (!names_only)
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, httpd_text);
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:displayname>");
    }

    if (httpd_pf_want(c, "creationdate"))
    {
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:creationdate>");
        if (!names_only)
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, created);
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:creationdate>");
    }

    if (httpd_pf_want(c, "getlastmodified"))
    {
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:getlastmodified>");
        if (!names_only)
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, modified);
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:getlastmodified>");
    }

    if (httpd_pf_want(c, "resourcetype"))
    {
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:resourcetype>");
        if (is_dir && !names_only)
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:collection/>");
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:resourcetype>");
    }

    if (!is_dir)
    {
        char etag[HTTPD_ETAG_MAX];

        if (httpd_pf_want(c, "getcontentlength"))
        {
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:getcontentlength>");
            if (!names_only)
                ok = ok && hs_append_num(httpd_scratch, sizeof(httpd_scratch), &used, size);
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:getcontentlength>");
        }

        if (httpd_pf_want(c, "getcontenttype"))
        {
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:getcontenttype>");
            if (!names_only)
                ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, http_content_type(name));
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:getcontenttype>");
        }

        /* The same tag GET answers with, so a client can condition a write on
           what it last read without fetching the file again. */
        httpd_etag(size, date, etag, sizeof(etag));

        if (etag[0] != '\0' && httpd_pf_want(c, "getetag"))
        {
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:getetag>");
            if (!names_only)
                ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, etag);
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:getetag>");
        }
    }

    if (httpd_pf_want(c, "supportedlock"))
    {
        if (names_only)
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:supportedlock/>");
        else
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 "<D:supportedlock><D:lockentry>"
                                 "<D:lockscope><D:exclusive/></D:lockscope>"
                                 "<D:locktype><D:write/></D:locktype>"
                                 "</D:lockentry></D:supportedlock>");
    }

    if (httpd_pf_want(c, "lockdiscovery"))
    {
        if (l != NULL && !names_only)
        {
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:lockdiscovery>");
            ok = ok && httpd_activelock(l, httpd_scratch,
                                        sizeof(httpd_scratch), &used);
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:lockdiscovery>");
        }
        else
        {
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:lockdiscovery/>");
        }
    }

    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         "</D:prop><D:status>HTTP/1.1 200 OK</D:status>"
                         "</D:propstat>");

    /* RFC 4918 9.1.1: a named property this server does not keep is reported in
       its own propstat with 404, not left out.  Leaving it out would say the
       property is absent from the resource rather than from the server. */
    if (c->xml.pf_mode == (UBYTE)HTTPD_PF_NAMED)
    {
        UBYTE i;
        BOOL  any = FALSE;

        for (i = 0; i < c->xml.props; i++)
        {
            if (c->xml.prop_ok[i])
                continue;

            if (!any)
            {
                ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<D:propstat><D:prop>");
                any = TRUE;
            }

            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<");
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, c->xml.prop_name[i]);
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "/>");
        }

        if (any)
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 "</D:prop>"
                                 "<D:status>HTTP/1.1 404 Not Found</D:status>"
                                 "</D:propstat>");
    }

    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "</D:response>\n");

    return ok ? used : 0UL;
}

/* One row of a generated directory index, for a browser rather than a client. */
static ULONG httpd_index_entry(const char *href, const char *name,
                               BOOL is_dir, ULONG size)
{
    ULONG used = 0;
    BOOL  ok;

    (VOID)http_xml_escape_name(name, httpd_text, sizeof(httpd_text));

    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "<li><a href=\"");
    ok = ok && httpd_append_href(httpd_scratch, sizeof(httpd_scratch), &used,
                                 href);
    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, "\">");
    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, httpd_text);
    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         is_dir ? "/</a></li>\n" : "</a> ");

    if (!is_dir)
    {
        ok = ok && hs_append_num(httpd_scratch, sizeof(httpd_scratch), &used,
                                 size);
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                             " bytes</li>\n");
    }

    return ok ? used : 0UL;
}

/* Frame whatever is in the scratch as one chunk of a chunked response.  The
   generated answers have no length anybody can know in advance. */
static VOID httpd_emit_chunk(HttpConn *c, ULONG len)
{
    static const char hex[] = "0123456789abcdef";
    char  size[12];
    ULONG n = 0;
    ULONG shift;
    BOOL  seen = FALSE;

    if (len == 0UL)
        return;

    /* An HTTP/1.0 client has no chunked encoding to decode, so the body is sent
       as it comes and the end of it is the end of the connection. */
    if (!c->chunked)
    {
        httpd_out(c, httpd_scratch);
        return;
    }

    for (shift = 28; ; shift -= 4)
    {
        ULONG digit = (len >> shift) & 0xfUL;

        if (digit != 0UL || seen || shift == 0UL)
        {
            size[n++] = hex[digit];
            seen = TRUE;
        }

        if (shift == 0UL)
            break;
    }

    size[n] = '\0';

    httpd_out(c, size);
    httpd_out(c, "\r\n");
    httpd_out(c, httpd_scratch);
    httpd_out(c, "\r\n");
}

/* The next piece of a streamed answer.  TRUE while there is more to come.
   Called only when out[] has been fully sent, so it can fill it from scratch
   each time; the connection carries the position it left off at. */
static BOOL httpd_produce_png(HttpConn *c);
static BOOL httpd_produce_job(HttpConn *c);

static BOOL httpd_produce(HttpConn *c)
{
    c->out_len     = 0;
    c->out_sent    = 0;
    c->out_in_fbuf = 0;

    switch (c->producer)
    {
        case PROD_MEM:
            if (c->file_left == 0UL || c->fbuf == NULL)
                return FALSE;
            c->out_in_fbuf = 1;
            c->out_len     = c->file_left;
            c->file_left   = 0;
            return TRUE;

        case PROD_PNG:
            return httpd_produce_png(c);

        case PROD_JOB:
            return httpd_produce_job(c);

        case PROD_FILE:
        {
            UBYTE *buf = c->out;
            LONG   want = (LONG)sizeof(c->out);
            LONG   got;

            if (c->file_left == 0UL || c->file == (BPTR)0)
                return FALSE;

            if (c->fbuf == NULL)
                c->fbuf = (UBYTE *)ami_alloc(HTTPD_FILE_BUF);
            if (c->fbuf != NULL)
            {
                buf  = c->fbuf;
                want = (LONG)HTTPD_FILE_BUF;
                c->out_in_fbuf = 1;
            }

            if ((ULONG)want > c->file_left)
                want = (LONG)c->file_left;

            got = Read(c->file, (APTR)buf, want);


            if (got <= 0)
            {
                /* Short of what Examine() said, so the file changed while it
                   was being read.  The frame is already committed to a length,
                   so the only truthful end is to stop sending and close. */
                c->file_left = 0;
                c->head.keepalive = 0;
                return FALSE;
            }

            c->out_len    = (ULONG)got;
            c->file_left -= (ULONG)got;

            return TRUE;
        }

        case PROD_INDEX:
        case PROD_PROPFIND:
        {
            BOOL propfind = (c->producer == PROD_PROPFIND) ? TRUE : FALSE;

            for (;;)
            {
                ULONG len = 0;

                switch (c->dir_stage)
                {
                    case DIR_SELF:
                    {
                        struct DateStamp date;
                        BOOL is_dir = (c->is_volumes_root ||
                                       c->dirlock != (BPTR)0) ? TRUE : FALSE;
                        ULONG size = 0;
                        char  rootname[HTTP_NAME_MAX];

                        date.ds_Days   = 0;
                        date.ds_Minute = 0;
                        date.ds_Tick   = 0;

                        /* The synthetic volumes root has no Examine() result.
                           The slot's FIB may hold a previous client's date. */
                        if (!c->is_volumes_root && c->fib != NULL)
                        {
                            date = c->fib->fib_Date;
                            if (c->fib->fib_DirEntryType <= 0)
                                size = (ULONG)c->fib->fib_Size;
                        }

                        /* Depth is PROPFIND's question and not GET's.  A
                           listing always lists, and Depth: 0 asks about the
                           drawer itself and not what is in it. */
                        c->dir_stage = (!is_dir || (propfind && c->head.depth == 0))
                                           ? DIR_TRAILER : DIR_CHILDREN;

                        if (propfind)
                        {
                            const char *name = c->path.name;

                            if (name[0] == '\0' && httpd_volumes &&
                                c->path.segments == 1)
                            {
                                ULONG i = 0;

                                while (c->path.path[i] != '\0' &&
                                       c->path.path[i] != ':' &&
                                       i + 1UL < sizeof(rootname))
                                {
                                    rootname[i] = c->path.path[i];
                                    i++;
                                }
                                rootname[i] = '\0';
                                name = rootname;
                            }
                            else if (name[0] == '\0')
                                name = "/";

                            len = httpd_propfind_entry(c,
                                      httpd_href(&c->path, NULL, is_dir),
                                      name,
                                      c->is_volumes_root ? NULL : c->path.path,
                                      is_dir, size,
                                      &date);
                        }
                        else
                        {
                            ULONG used = 0;

                            (VOID)hs_append(httpd_scratch,
                                            sizeof(httpd_scratch), &used,
                                            "<ul>\n");
                            len = used;
                        }
                        break;
                    }

                    case DIR_CHILDREN:
                    {
                        BOOL is_dir;
                        const char *name;

                        if (c->is_volumes_root)
                        {
                            struct DateStamp date;
                            char             volume[HTTP_NAME_MAX];

                            if (!httpd_volume_at(c->volume_index++, volume,
                                                 sizeof(volume)))
                            {
                                c->dir_stage = DIR_TRAILER;
                                continue;
                            }

                            date.ds_Days   = 0;
                            date.ds_Minute = 0;
                            date.ds_Tick   = 0;

                            if (propfind)
                                len = httpd_propfind_entry(c,
                                          httpd_href(&c->path, volume, TRUE),
                                          volume, NULL, TRUE, 0, &date);
                            else
                                len = httpd_index_entry(
                                          httpd_href(&c->path, volume, TRUE),
                                          volume, TRUE, 0);

                            if (len == 0UL)
                            {
                                ULONG used = 0;

                                (VOID)hs_append(httpd_scratch,
                                                sizeof(httpd_scratch), &used,
                                                "<!-- volume omitted: "
                                                "representation too large -->\n");
                                len = used;
                            }
                            break;
                        }

                        if (c->dirlock == (BPTR)0 || c->fib == NULL)
                        {
                            c->head.keepalive = 0;
                            c->producer  = PROD_NONE;
                            return FALSE;
                        }

                        if (!ExNext(c->dirlock, c->fib))
                        {
                            if (IoErr() == ERROR_NO_MORE_ENTRIES)
                            {
                                c->dir_stage = DIR_TRAILER;
                                continue;
                            }

                            /* The status has already gone, so no
                               second HTTP error can be sent.  Omitting the
                               terminating chunk makes the client reject it. */
                            c->head.keepalive = 0;
                            c->producer  = PROD_NONE;
                            return FALSE;
                        }

                        name   = (const char *)c->fib->fib_FileName;
                        is_dir = (c->fib->fib_DirEntryType > 0) ? TRUE : FALSE;

                        if (propfind)
                        {
                            const char *full = NULL;

                            hs_copy(httpd_probe, sizeof(httpd_probe),
                                    c->path.path);

                            if (http_path_join(httpd_probe,
                                                sizeof(httpd_probe), name))
                                full = httpd_probe;

                            len = httpd_propfind_entry(c,
                                      httpd_href(&c->path, name, is_dir),
                                      name, full, is_dir,
                                      (ULONG)c->fib->fib_Size,
                                      &c->fib->fib_Date);
                        }
                        else
                            len = httpd_index_entry(
                                      httpd_href(&c->path, name, is_dir),
                                      name, is_dir,
                                      (ULONG)c->fib->fib_Size);

                        /* An entry that does not fit is skipped and the
                           listing carries on, but must still consume one
                           producer pass or a drawer of them stops the task. */
                        if (len == 0UL)
                        {
                            ULONG used = 0;

                            /* Escaped rather than raw: AmigaOS
                               allows 0x9B in a file name, and 0x9B is
                               the console's CSI. */
                            (VOID)http_url_escape(name, httpd_escape,
                                                  sizeof(httpd_escape));
                            httpd_log(c, "listing entry skipped (too large): "
                                         "%s", (LONG)httpd_escape, 0);

                            /* Valid between elements in both the
                               HTML index and the XML multistatus,
                               and contains no "--". */
                            (VOID)hs_append(httpd_scratch,
                                            sizeof(httpd_scratch), &used,
                                            "<!-- listing entry omitted: "
                                            "representation too large -->\n");
                            len = used;
                        }

                        break;
                    }

                    case DIR_TRAILER:
                    {
                        ULONG used = 0;

                        c->dir_stage = DIR_DONE;

                        (VOID)hs_append(httpd_scratch, sizeof(httpd_scratch),
                                        &used,
                                        propfind ? "</D:multistatus>\n"
                                                 : "</ul></body></html>\n");
                        len = used;
                        break;
                    }

                    default:
                        /* The zero chunk that ends a chunked body.  A body
                           that was not chunked ends by closing instead. */
                        if (c->chunked)
                            httpd_out(c, "0\r\n\r\n");
                        c->producer = PROD_NONE;
                        return (c->out_len > 0UL) ? TRUE : FALSE;
                }

                /* Only DIR_SELF and DIR_TRAILER reach here with nothing to
                   say, and neither can be left out.  Omitting the final
                   chunk makes the client reject what it has. */
                if (len == 0UL)
                {
                    c->head.keepalive = 0;
                    c->producer  = PROD_NONE;
                    return FALSE;
                }

                httpd_emit_chunk(c, len);
                return TRUE;
            }
        }

        default:
            break;
    }

    return FALSE;
}

/* --------------------------------------------------------------- methods --- */

static VOID httpd_do_options(HttpConn *c)
{
    httpd_begin(c, 200);

    /* DAV: 1,2.  Finder mounts a class 1 share read-only whatever else the
       server answers, so the 2 is what decides whether the drive is writable
       and LOCK has to exist for it to be true. */
    httpd_header(c, "DAV", "1,2");
    httpd_allow_header(c);
    /* The Windows redirector looks for this before it will treat an http://
       URL as a WebDAV share at all rather than as a web page. */
    httpd_header(c, "MS-Author-Via", "DAV");
    httpd_header_num(c, "Content-Length", 0);
    httpd_finish_head(c);

    c->producer = PROD_NONE;
}

/* The document root itself, or a file or drawer under it.  Leaves the lock open
   when the answer is going to be a listing, because the listing is produced
   across later passes.  FALSE when it has already answered with the reason. */
static BOOL httpd_examine(HttpConn *c, BOOL *is_dir, BOOL keep_lock)
{
    BPTR lock;

    if (c->fib == NULL)
    {
        httpd_error(c, 500, "no memory for a directory entry");
        return FALSE;
    }

    lock = Lock((CONST_STRPTR)c->path.path, ACCESS_READ);
    if (lock == (BPTR)0)
    {
        httpd_error(c, 404, "no such file");
        return FALSE;
    }

    if (!Examine(lock, c->fib))
    {
        UnLock(lock);
        httpd_error(c, 500, "that file cannot be examined");
        return FALSE;
    }

    /* What the filesystem holds is not what was asked for, so the address
       truncated onto somebody else's file.  Reading it would serve that file
       under this name.  The block is already in hand, so this costs nothing. */
    if (httpd_name_differs(c->fib, c->path.name))
    {
        UnLock(lock);
        httpd_error(c, 400,
                    "name too long");
        return FALSE;
    }

    *is_dir = (c->fib->fib_DirEntryType > 0) ? TRUE : FALSE;

    if (keep_lock && *is_dir)
        c->dirlock = lock;
    else
        UnLock(lock);

    return TRUE;
}

static VOID httpd_do_propfind(HttpConn *c)
{
    BOOL is_dir = FALSE;

    /* Depth: infinity is refused, as RFC 4918 8.1 allows: a recursive PROPFIND
       over a hard drive is unbounded work the client cannot cancel. */
    if (c->head.depth < 0)
    {
        httpd_begin(c, 403);
        httpd_body_text(c, "text/xml; charset=utf-8",
                        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                        "<D:error xmlns:D=\"DAV:\">"
                        "<D:propfind-finite-depth/></D:error>\n");
        return;
    }

    /* More names than there is room to report on.  A 207 that answered only
       about the first eight would read as one about all of them, so the request
       is refused here as PROPPATCH refuses it. */
    if (c->xml.props_cut)
    {
        httpd_error(c, 400, "too many properties");
        return;
    }

    if (c->is_volumes_root)
        is_dir = TRUE;
    else if (!httpd_examine(c, &is_dir, TRUE))
        return;

    httpd_begin(c, 207);
    httpd_header(c, "DAV", "1,2");
    httpd_header(c, "Content-Type", "text/xml; charset=utf-8");
    if (httpd_volumes)
        httpd_header(c, "X-AmiNetXDuo-Root", "volumes");

    if (c->head_only)
    {
        httpd_finish_head(c);
        c->producer = PROD_NONE;
        return;
    }

    httpd_begin_stream(c);

    if (c->overflow)
        return;

    c->dir_stage = DIR_SELF;
    c->producer  = PROD_PROPFIND;

    /* The preamble is the first chunk.  Everything after it comes from
       httpd_produce(). */
    {
        ULONG used = 0;

        (VOID)hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                        "<D:multistatus xmlns:D=\"DAV:\">\n");
        httpd_emit_chunk(c, used);
    }
}

static VOID httpd_do_get(HttpConn *c)
{
    const char *content_type;
    BOOL        inspected = FALSE;
    BOOL        is_dir = FALSE;
    ULONG       size;
    ULONG       from = 0;
    ULONG       to;

    if (c->is_volumes_root)
        is_dir = TRUE;
    else if (!httpd_examine(c, &is_dir, TRUE))
        return;

    if (is_dir)
    {
        /* A collection without the trailing slash is redirected rather than
           served, or every relative link in the listing would be resolved
           against the parent. */
        if (!c->path.trailing_slash && c->path.segments > 0)
        {
            const char *href = httpd_href(&c->path, NULL, TRUE);

            UnLock(c->dirlock);
            c->dirlock = (BPTR)0;

            if (href == NULL)
            {
                httpd_error(c, 414, "The drawer's URL is too long.");
                return;
            }
            httpd_begin(c, 301);
            httpd_header(c, "Location", href);
            httpd_body_text(c, "text/html; charset=utf-8",
                            "<html><body>It is a drawer.</body></html>\r\n");
            return;
        }

        httpd_begin(c, 200);
        httpd_header(c, "Content-Type", "text/html; charset=utf-8");

        if (c->head_only)
        {
            httpd_finish_head(c);
            c->producer = PROD_NONE;
            return;
        }

        httpd_begin_stream(c);

        if (c->overflow)
            return;

        c->dir_stage = DIR_SELF;
        c->producer  = PROD_INDEX;

        {
            ULONG used = 0;
            BOOL  ok;

            (VOID)http_xml_escape_name(c->path.url, httpd_text, sizeof(httpd_text));

            ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                           "<html><head><title>");
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 httpd_text);
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 "</title></head><body><h1>");
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 httpd_text);
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 "</h1>\n");

            /* Root-only discovery for a client that reads HTML as text.  The
               optional lines describe only services actually enabled here. */
            if (ok && c->path.segments == 0)
            {
                ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                    "<!-- AmiNetXDuo HTTP: GET/PUT paths; OPTIONS/PROPFIND WebDAV. "
                    "Mounted volumes appear as /Volume/file. No authentication.\n");
                ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch),
                    &used, "GET /api: every endpoint, key=value; /api.json.\n");
                if (ok && httpd_files_page[0] != '\0')
                    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                        "GET /files: browser file manager.\n");
                if (ok && httpd_term_page[0] != '\0')
                    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                        "GET /shell: browser Shell; WS /shell: binary UTF-8 I/O, "
                        "text break/eof. Send Echo \"TOKEN RC=$RC\" after a command "
                        "to delimit output and return code. ?session=0|1 "
                        "selects a Shell (default 0); reconnect within 5 min.\n");
                if (ok && httpd_console_page[0] != '\0')
                    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                        "GET /console: browser display; WS /console: binary "
                        "screen deltas, text m X Y BUTTONS / kd RAW QUAL / "
                        "ku RAW QUAL / refresh. One session.\n");
                if (ok)
                    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                   "-->\n<p><a href=\"/api\">/api</a>: "
                                   "the endpoints for scripts.</p>\n");
            }

            if (ok)
                httpd_emit_chunk(c, used);
        }

        return;
    }

    size = (ULONG)c->fib->fib_Size;
    to   = (size > 0UL) ? (size - 1UL) : 0UL;

    if (c->head.has_range)
    {
        from = c->head.range_from;
        to   = (c->head.range_to < size) ? c->head.range_to : ((size > 0UL) ? size - 1UL : 0UL);

        if (size == 0UL || from >= size || from > to)
        {
            httpd_begin(c, 416);
            httpd_out(c, "Content-Range: bytes */");
            httpd_out_num(c, size);
            httpd_out(c, "\r\n");
            httpd_body_text(c, "text/html; charset=utf-8",
                            "<html><body>Not that part.</body></html>\r\n");
            return;
        }
    }

    c->file = Open((CONST_STRPTR)c->path.path, MODE_OLDFILE);
    if (c->file == (BPTR)0)
    {
        httpd_error(c, 403, "that file will not open");
        return;
    }

    content_type = http_content_type(c->path.name);

    /* AmigaDOS has many text files with no suffix: startup-sequence,
       user-startup, mountlists and tool configuration among them.  A browser
       downloads an unknown type, so look at a bounded prefix before giving up
       on it.  High bytes remain text; NUL and non-whitespace controls do not.
       Known types never incur this read. */
    if (hs_equal(content_type, "application/octet-stream"))
    {
        LONG got = 0;

        if (size > 0UL)
        {
            LONG want = (size < sizeof(httpd_probe))
                            ? (LONG)size : (LONG)sizeof(httpd_probe);

            got = Read(c->file, (APTR)httpd_probe, want);
            inspected = TRUE;
        }

        if (size == 0UL ||
            (got > 0 && http_content_looks_text(
                            (const unsigned char *)httpd_probe, (ULONG)got)))
            content_type = "text/plain";
    }

    if ((inspected || from > 0UL) &&
        Seek(c->file, (LONG)from, OFFSET_BEGINNING) < 0)
    {
        (VOID)Close(c->file);
        c->file = (BPTR)0;
        httpd_error(c, 416, "that file will not seek");
        return;
    }

    httpd_begin(c, c->head.has_range ? 206 : 200);
    httpd_header(c, "Content-Type", content_type);
    httpd_header_num(c, "Content-Length", (size > 0UL) ? (to - from + 1UL) : 0UL);
    /* A client that knows it can ask for a part will ask, which is how a 50 MB
       ADF gets opened without being copied first. */
    httpd_header(c, "Accept-Ranges", "bytes");

    {
        char modified[40];
        char etag[HTTPD_ETAG_MAX];

        httpd_rfc1123(httpd_stamp_secs(&c->fib->fib_Date), modified);
        httpd_header(c, "Last-Modified", modified);

        httpd_etag(size, &c->fib->fib_Date, etag, sizeof(etag));
        if (etag[0] != '\0')
            httpd_header(c, "ETag", etag);
    }

    if (c->head.has_range)
    {
        httpd_out(c, "Content-Range: bytes ");
        httpd_out_num(c, from);
        httpd_out(c, "-");
        httpd_out_num(c, to);
        httpd_out(c, "/");
        httpd_out_num(c, size);
        httpd_out(c, "\r\n");
    }

    httpd_finish_head(c);

    if (c->head_only || c->overflow || size == 0UL)
    {
        (VOID)Close(c->file);
        c->file     = (BPTR)0;
        c->producer = PROD_NONE;
        return;
    }

    c->file_left = to - from + 1UL;
    c->producer  = PROD_FILE;
}

/* -------------------------------------------------------------- terminal --- */

/* The page, served through the ordinary file producer.  A `.gz` sibling is
   looked for by spelling per request rather than remembered at startup, so a
   page with none is served exactly as it is.  Cache-Control stays no-cache. */
/* One page server, two pages.  `what` is the word that goes in the two
   diagnostics. */
static VOID httpd_app_page_get(HttpConn *c, const char *plain, const char *gz,
                               const char *what)
{
    const char *path = plain;
    BOOL        gzipped = FALSE;
    char        etag[HTTPD_ETAG_MAX];
    LONG        size;

    c->file = (BPTR)0;

    if (c->head.gzip_ok && gz[0] != '\0')
    {
        c->file = Open((CONST_STRPTR)gz, MODE_OLDFILE);
        if (c->file != (BPTR)0)
        {
            path    = gz;
            gzipped = TRUE;
        }
    }

    /* `path` is still the plain page unless the line above moved it, so this
       is both the ordinary open and the fallback. */
    if (c->file == (BPTR)0)
        c->file = Open((CONST_STRPTR)path, MODE_OLDFILE);

    if (c->file == (BPTR)0)
    {
        /* The command line named it and it was there when the server started,
           so the file has gone since.  503 and not 404: the address is right
           and the server is the one that cannot answer. */
        httpd_error(c, 503, what);
        return;
    }

    if (Seek(c->file, 0, OFFSET_END) < 0 ||
        (size = Seek(c->file, 0, OFFSET_BEGINNING)) < 0)
    {
        (VOID)Close(c->file);
        c->file = (BPTR)0;
        httpd_error(c, 503, what);
        return;
    }

    /* Of the file being served, so the two forms of the page never share a
       validator.  They are different bytes, and a client that was handed one
       must not be told the other is what it already has. */
    httpd_etag_of(path, etag, sizeof(etag));

    if (etag[0] != '\0' && c->head.ifnone[0] != '\0' &&
        http_frame_etag_listed(c->head.ifnone, etag, TRUE))
    {
        (VOID)Close(c->file);
        c->file = (BPTR)0;

        /* RFC 7232 4.1: a 304 carries the validator and no body, and no
           Content-Length either.  The status is what ends it. */
        httpd_begin(c, 304);
        httpd_header(c, "ETag", etag);
        httpd_header(c, "Cache-Control", "no-cache");
        httpd_header(c, "Vary", "Accept-Encoding");
        httpd_finish_head(c);
        c->producer = PROD_NONE;
        return;
    }

    httpd_begin(c, 200);
    httpd_header(c, "Content-Type", "text/html; charset=iso-8859-1");
    if (gzipped)
        httpd_header(c, "Content-Encoding", "gzip");
    /* Two answers on one address, and which one arrived depends on a request
       header, so anything between here and the browser has to key on it too. */
    httpd_header(c, "Vary", "Accept-Encoding");
    httpd_header_num(c, "Content-Length", (ULONG)size);
    httpd_header(c, "Cache-Control", "no-cache");
    if (etag[0] != '\0')
        httpd_header(c, "ETag", etag);

    httpd_finish_head(c);

    if (c->head_only || c->overflow || size == 0)
    {
        (VOID)Close(c->file);
        c->file     = (BPTR)0;
        c->producer = PROD_NONE;
        return;
    }

    c->file_left = (ULONG)size;
    c->producer  = PROD_FILE;
}

static VOID httpd_term_page_get(HttpConn *c)
{
    httpd_app_page_get(c, httpd_term_page, httpd_term_gz,
                       "the terminal's page will not open");
}

static VOID httpd_console_page_get(HttpConn *c)
{
    httpd_app_page_get(c, httpd_console_page, httpd_console_gz,
                       "the console's page will not open");
}

static VOID httpd_files_page_get(HttpConn *c)
{
    httpd_app_page_get(c, httpd_files_page, httpd_files_gz,
                       "the file manager's page will not open");
}

static VOID httpd_do_files(HttpConn *c)
{
    if (c->method->id != HTTPD_M_GET && c->method->id != HTTPD_M_HEAD)
    {
        httpd_begin(c, 405);
        httpd_header(c, "Allow", "GET, HEAD");
        httpd_body_text(c, "text/plain; charset=utf-8",
                        "The file manager answers GET.\r\n");
        return;
    }

    httpd_files_page_get(c);
}

/* Take the terminal off whoever has it.  TRUE when somebody was let go of.  A
   session that has stopped answering is taken with no permission; a live one
   only when the request asked, `?take=1`.  Nothing here starts a Shell. */
static BOOL httpd_term_reclaim(HttpConn *asking, ULONG now)
{
    ULONG i;

    for (i = 0; i < httpd_conns; i++)
    {
        HttpConn *h = &httpd_conn[i];

        if (h == asking || h->state == CONN_FREE || !h->ws_owner ||
            h->ws_slot != asking->ws_slot)
            continue;

        if (!asking->ws_take &&
            !http_term_sock_stale(&h->ws, now, httpd_ws_idle))
            return FALSE;

        if (httpd_verbose || httpd_trace)
            httpd_log(h, "terminal taken over (%s)",
                      (LONG)(asking->ws_take ? "asked for" : "stopped answering"),
                      0);

        /* A 101 still in CONN_SEND has not initialized its WebSocket state. */
        if (h->state == CONN_WS)
            http_term_sock_evict(&h->ws, HTTP_WS_CLOSE_GOING);
        httpd_close(h);
        return TRUE;
    }

    /* Nobody holds it and it is still not available: the last Shell is on its
       way out.  Not a takeover, so the caller asks the client to come back. */
    return FALSE;
}

/* The upgrade.  Everything RFC 6455 4.2.1 requires of the request is checked
   here, and each failure has its own answer. */
static VOID httpd_do_terminal(HttpConn *c)
{
    char accept[HTTPD_WS_ACC_MAX];
    BOOL started = FALSE;

    if (c->ws_slot >= HTTP_TERM_SLOTS)
    {
        httpd_error(c, 400, "session must be 0 or 1");
        return;
    }

    /* The page and the socket share an address, so the verb has to be the one
       both of them use. */
    if (c->method->id != HTTPD_M_GET && c->method->id != HTTPD_M_HEAD)
    {
        httpd_begin(c, 405);
        httpd_header(c, "Allow", "GET, HEAD");
        httpd_body_text(c, "text/plain; charset=utf-8",
                        "The terminal answers GET.\r\n");
        return;
    }

    /* No upgrade asked for: this is a browser fetching the page. */
    if (!c->head.ws_upgrade)
    {
        httpd_term_page_get(c);
        return;
    }

    /* RFC 6455 4.1: the Upgrade header alone is not the request.  Without the
       Connection token a proxy in the middle will not forward it. */
    if (!c->head.ws_connection)
    {
        httpd_error(c, 400, "an upgrade needs Connection: Upgrade too");
        return;
    }

    /* RFC 6455 4.4.  The version goes back so the client can retry, which is
       what distinguishes this from a flat refusal. */
    if (c->head.ws_version != HTTPD_WS_VERSION)
    {
        httpd_begin(c, 426);
        httpd_header(c, "Sec-WebSocket-Version", "13");
        httpd_body_text(c, "text/plain; charset=utf-8",
                        "This server speaks WebSocket version 13.\r\n");
        return;
    }

    /* The key is a nonce and not a credential: it proves the answer was
       computed and not replayed.  Refused before anything is started. */
    if (!http_ws_accept(c->head.ws_key, accept, sizeof(accept)))
    {
        httpd_error(c, 400, "that is not a Sec-WebSocket-Key");
        return;
    }

    (VOID)http_term_select(c->ws_slot);
    if (!http_term_init())
    {
        httpd_error(c, 503, "the terminal slot could not be initialized");
        return;
    }

    /* Ownership belongs to this slot only. A closed socket leaves its Shell
       alive for HTTPD_TERM_KEEP seconds; the next socket attaches to it. */
    if (!http_term_available() &&
        httpd_term_reclaim(c, httpd_now()))
    {
        httpd_begin(c, 503);
        httpd_header(c, "Retry-After", "1");
        httpd_body_text(c, "text/plain; charset=utf-8",
                        "Terminal released.\r\n");
        return;
    }

    /* A live owner may not be displaced without ?take=1. */
    {
        ULONG i;
        for (i = 0; i < httpd_conns; i++)
            if (&httpd_conn[i] != c && httpd_conn[i].ws_owner &&
                httpd_conn[i].ws_slot == c->ws_slot)
            {
                httpd_begin(c, 503);
                httpd_header(c, "Retry-After", "5");
                httpd_body_text(c, "text/plain; charset=utf-8",
                                "Terminal in use.\r\n");
                return;
            }
    }

    if (http_term_running())
        http_term_reattach(c->ws_fresh);
    else if (http_term_available())
    {
        if (!http_term_start())
        {
            httpd_error(c, 503, "the terminal's Shell did not start");
            return;
        }
        started = TRUE;
    }
    else
    {
        httpd_begin(c, 503);
        httpd_header(c, "Retry-After", "1");
        httpd_body_text(c, "text/plain; charset=utf-8",
                        "Previous Shell stopping.\r\n");
        return;
    }

    /* The 101, by hand.  httpd_begin() and httpd_finish_head() would decide
       about Content-Length and Connection, and both are wrong on a 101. */
    c->out_len  = 0;
    c->out_sent = 0;
    c->overflow = 0;
    c->status   = 101;

    httpd_out(c, "HTTP/1.1 101 Switching Protocols\r\n"
                 "Upgrade: websocket\r\n"
                 "Connection: Upgrade\r\n"
                 "Sec-WebSocket-Accept: ");
    httpd_out(c, accept);
    httpd_out(c, "\r\n\r\n");

    if (c->overflow)
    {
        if (started)
            http_term_stop();
        httpd_error(c, 500, "the answer did not fit");
        return;
    }

    c->ws_owner  = 1;
    httpd_term_detached[c->ws_slot] = 0;
    c->head.keepalive = 0;               /* there is no next request on this one */
    c->producer  = PROD_NONE;

    /* Anything the client pipelined behind the head is the first frames.  It
       is already in c->in and must not be thrown away. */
    c->state = CONN_SEND;
}

/* --------------------------------------------------------------- console --- */

/* Take the console off whoever has it, on the terminal's rule: a session that
   has stopped answering is taken with no permission, a live one only when the
   request asked for it with `?take=1`. */
static BOOL httpd_console_reclaim(HttpConn *asking, ULONG now)
{
    ULONG i;

    for (i = 0; i < httpd_conns; i++)
    {
        HttpConn *h = &httpd_conn[i];

        if (h == asking || h->state == CONN_FREE || !h->fb_owner)
            continue;

        if (!asking->ws_take && !http_fb_stale(now, httpd_ws_idle))
            return FALSE;

        if (httpd_verbose || httpd_trace)
            httpd_log(h, "console taken over (%s)",
                      (LONG)(asking->ws_take ? "asked for" : "stopped answering"),
                      0);

        http_fb_evict(HTTP_WS_CLOSE_GOING);
        httpd_close(h);
        return TRUE;
    }

    return FALSE;
}

/* The upgrade, checked exactly as httpd_do_terminal() checks it.  Deliberately
   not one function with a flag: what they start and what can fail differ
   entirely. */
static VOID httpd_do_console(HttpConn *c)
{
    char accept[HTTPD_WS_ACC_MAX];

    if (c->method->id != HTTPD_M_GET && c->method->id != HTTPD_M_HEAD)
    {
        httpd_begin(c, 405);
        httpd_header(c, "Allow", "GET, HEAD");
        httpd_body_text(c, "text/plain; charset=utf-8",
                        "The console answers GET.\r\n");
        return;
    }

    /* No upgrade asked for: this is a browser fetching the page. */
    if (!c->head.ws_upgrade)
    {
        httpd_console_page_get(c);
        return;
    }

    if (!c->head.ws_connection)
    {
        httpd_error(c, 400, "an upgrade needs Connection: Upgrade too");
        return;
    }

    if (c->head.ws_version != HTTPD_WS_VERSION)
    {
        httpd_begin(c, 426);
        httpd_header(c, "Sec-WebSocket-Version", "13");
        httpd_body_text(c, "text/plain; charset=utf-8",
                        "This server speaks WebSocket version 13.\r\n");
        return;
    }

    if (!http_ws_accept(c->head.ws_key, accept, sizeof(accept)))
    {
        httpd_error(c, 400, "that is not a Sec-WebSocket-Key");
        return;
    }

    if (httpd_fb_owner != NULL || !http_fb_available())
    {
        BOOL took = httpd_console_reclaim(c, httpd_now());

        httpd_begin(c, 503);
        httpd_header(c, "Retry-After", took ? "1" : "5");
        httpd_body_text(c, "text/plain; charset=utf-8",
                        took ? "Console released.\r\n"
                             : "Console in use.\r\n");
        return;
    }

    /* The 101, by hand, for httpd_do_terminal()'s reason.  The session is
       started once the 101 has actually left, in httpd_flush(): its first
       act is to queue a geom word and there is nowhere to put one yet. */
    c->out_len  = 0;
    c->out_sent = 0;
    c->overflow = 0;
    c->status   = 101;

    httpd_out(c, "HTTP/1.1 101 Switching Protocols\r\n"
                 "Upgrade: websocket\r\n"
                 "Connection: Upgrade\r\n"
                 "Sec-WebSocket-Accept: ");
    httpd_out(c, accept);
    httpd_out(c, "\r\n\r\n");

    if (c->overflow)
    {
        httpd_error(c, 500, "the answer did not fit");
        return;
    }

    c->fb_owner    = 1;
    httpd_fb_owner = c;
    c->head.keepalive   = 0;             /* there is no next request on this one */
    c->producer    = PROD_NONE;
    c->state       = CONN_SEND;
}

/* --------------------------------------------------------------- writing --- */

/* What every write goes through first.  Neither a restricted document root
   nor a mounted volume itself is a resource a client can replace or remove. */
static BOOL httpd_may_write(HttpConn *c)
{
    if (c->path.segments == 0 || (httpd_volumes && c->path.segments == 1))
    {
        httpd_error(c, 403, httpd_volumes
                                   ? "a volume itself is not replaceable"
                                   : "the served drawer itself is not writable");
        return FALSE;
    }

    /* On a filesystem that truncates, the address resolves to a file with a
       different name, so a DELETE of one long name removes another.  Refused
       for every write rather than only the ones that create a name. */
    if (httpd_name_cut(c->path.path, c->path.name))
    {
        httpd_error(c, 400,
                    "name too long");
        return FALSE;
    }

    return httpd_lock_allows(c, c->path.path);
}

/* A short unused leaf in the target's drawer.  PUT uses one for the incoming
   bytes and, while replacing, one for the old file until the new name is in
   place.  MODE_NEWFILE is never called until this has proved the name free. */
static BOOL httpd_spare_name(HttpConn *c, const char *stem,
                             char *out, ULONG outlen)
{
    char  leaf[20];
    ULONG attempt;

    if (!httpd_parent(c->path.path, httpd_probe, sizeof(httpd_probe)))
        return FALSE;

    for (attempt = 0; attempt < (ULONG)HTTPD_CONN_MAX * 2UL; attempt++)
    {
        ULONG used = 0;

        leaf[0] = '\0';
        if (!hs_append(leaf, sizeof(leaf), &used, stem) ||
            !hs_append_num(leaf, sizeof(leaf), &used,
                           (ULONG)(c - httpd_conn)) ||
            !hs_append(leaf, sizeof(leaf), &used, "-") ||
            !hs_append_num(leaf, sizeof(leaf), &used, attempt))
            return FALSE;

        hs_copy(out, outlen, httpd_probe);

        if (!http_path_join(out, outlen, leaf))
            return FALSE;

        if (!hs_equal(out, c->path.path) && httpd_kind(out) < 0)
            return TRUE;
    }

    return FALSE;
}

/* The temporary a PUT is written to.  It goes in the destination drawer and not
   in T:, because a rename between volumes is a copy.  Everything that can
   refuse the transfer refuses it here, before the client has sent a byte. */
static BOOL httpd_begin_put(HttpConn *c)
{
    if (!httpd_may_write(c))
        return FALSE;

    if (httpd_kind(c->path.path) > 0 || c->path.trailing_slash)
    {
        httpd_error(c, 405, "that address is a drawer");
        return FALSE;
    }

    /* A PUT that creates the file adds a name to the drawer above and needs
       that drawer's token.  A PUT over a file already there does not, RFC
       4918 7.1. */
    if (httpd_kind(c->path.path) < 0 &&
        !httpd_lock_allows_parent(c, c->path.path))
        return FALSE;

    if (!httpd_parent(c->path.path, c->put_temp, sizeof(c->put_temp)) ||
        httpd_kind(c->put_temp) <= 0)
    {
        c->put_temp[0] = '\0';
        httpd_error(c, 409, "there is no drawer to put that in");
        return FALSE;
    }

    /* A chunked upload cannot be measured here: it does not say how long
       it is until it has finished.  It is bounded on the way in instead,
       where httpd_sink_put() turns a short write into a 507. */
    if (c->head.body_left > 0UL)
    {
        ULONG room = httpd_free_bytes(c->put_temp);

        if (room > 0UL && c->head.body_left > room)
        {
            c->put_temp[0] = '\0';
            httpd_error(c, 507, "volume full");
            return FALSE;
        }
    }

    /* MODE_NEWFILE truncates an existing file, so the hidden name has to be
       proved unused rather than merely be unlikely. */
    if (!httpd_spare_name(c, ".httpd-put-", c->put_temp,
                          sizeof(c->put_temp)))
    {
        c->put_temp[0] = '\0';
        httpd_error(c, 503, "no free temporary name");
        return FALSE;
    }

    c->put = Open((CONST_STRPTR)c->put_temp, MODE_NEWFILE);
    if (c->put == (BPTR)0)
    {
        ULONG why = httpd_dos_status(IoErr());

        c->put_temp[0] = '\0';
        httpd_error(c, why, "that file cannot be written here");
        return FALSE;
    }

    return TRUE;
}

static VOID httpd_sink_put(HttpConn *c, const UBYTE *data, LONG len)
{
    if (c->put == (BPTR)0 || c->put_err != 0)
        return;

    if (Write(c->put, (APTR)data, len) != len)
    {
        c->put_err = IoErr();

        /* A short write with nothing in IoErr() is still a full disk as far
           as the client needs to know. */
        if (c->put_err == 0)
            c->put_err = ERROR_DISK_FULL;
    }
}

static VOID httpd_do_put(HttpConn *c)
{
    BOOL existed;
    BOOL kept_old = FALSE;
    LONG close_err = 0;

    if (c->put == (BPTR)0)
        return;                     /* begin() answered already            */

    if (Close(c->put) == 0)
    {
        close_err = IoErr();
        if (close_err == 0)
            close_err = ERROR_DISK_FULL;
    }
    c->put = (BPTR)0;

    if (c->put_err == 0)
        c->put_err = close_err;

    if (c->put_err != 0)
    {
        ULONG why = httpd_dos_status(c->put_err);

        httpd_put_abandon(c);
        httpd_error(c, why, "that file cannot be written");
        return;
    }

    /* The name the client asked for has to be the name that would be used,
       or the rename below lands on a file somebody else put there. */
    if (httpd_name_cut(c->path.path, c->path.name))
    {
        httpd_put_abandon(c);
        httpd_error(c, 400,
                    "name too long");
        return;
    }

    existed = (httpd_kind(c->path.path) >= 0) ? TRUE : FALSE;

    /* AmigaDOS cannot rename over an existing name.  Keep the old file under a
       spare name until the completed temporary has taken its place; deleting
       first made a failed final rename destroy the old version too. */
    if (existed)
    {
        LONG err;

        if (!httpd_spare_name(c, ".httpd-old-", c->walk_dst,
                              sizeof(c->walk_dst)))
        {
            httpd_put_abandon(c);
            httpd_error(c, 503, "no free recovery name");
            return;
        }

        if (!Rename((CONST_STRPTR)c->path.path,
                    (CONST_STRPTR)c->walk_dst))
        {
            err = IoErr();
            httpd_put_abandon(c);
            httpd_error(c, httpd_dos_status(err),
                        "old file cannot be kept for rollback");
            return;
        }

        kept_old = TRUE;
    }

    if (!Rename((CONST_STRPTR)c->put_temp, (CONST_STRPTR)c->path.path))
    {
        LONG err = IoErr();

        if (kept_old &&
            !Rename((CONST_STRPTR)c->walk_dst,
                    (CONST_STRPTR)c->path.path))
        {
            /* The bytes are still present under the recovery name.  This log
               is the only way to name it if the filesystem also refused the
               rollback. */
            httpd_log(c, "PUT rollback kept the old file at %s",
                      (LONG)c->walk_dst, 0);
        }

        httpd_put_abandon(c);
        httpd_error(c, httpd_dos_status(err),
                    "that file cannot be put in place");
        return;
    }

    c->put_temp[0] = '\0';

    if (kept_old && !DeleteFile((CONST_STRPTR)c->walk_dst))
    {
        /* The requested name now holds the complete new file.  Do not turn a
           cleanup failure into a retry that writes it again; retain and name
           the old bytes for the operator instead. */
        httpd_log(c, "PUT left the old file at %s",
                  (LONG)c->walk_dst, 0);
    }

    /* What landed can carry a different name to the one asked for.  It has
       to be undone rather than reported: the file would be reachable under
       two addresses and every read of it refused. */
    if (httpd_name_cut(c->path.path, c->path.name))
    {
        (VOID)DeleteFile((CONST_STRPTR)c->path.path);
        httpd_error(c, 400,
                    "name too long");
        return;
    }

    httpd_empty(c, existed ? 204 : 201);
}

/* DELETE on a collection is Depth infinity and nothing else.  The walk finishes
   some passes of the loop later, in httpd_walk_end(), which is what answers. */
static VOID httpd_do_delete(HttpConn *c)
{
    if (!httpd_may_write(c))
        return;

    /* Everything under the address goes too, so a lock on anything inside it
       stops this, RFC 4918 9.6.1. */
    if (!httpd_lock_allows_tree(c, c->path.path))
        return;

    /* And it takes a name out of the drawer above, which a lock on that
       drawer protects however deep it is, RFC 4918 7.1. */
    if (!httpd_lock_allows_parent(c, c->path.path))
        return;

    if (httpd_kind(c->path.path) < 0)
    {
        httpd_error(c, 404, "there is no such file to remove");
        return;
    }

    hs_copy(c->walk_src, sizeof(c->walk_src), c->path.path);

    c->fails       = 0;
    c->fails_len   = 0;
    c->fail_xml[0] = '\0';
    c->walk_status = 0;
    c->walk_move   = 0;

    httpd_walk_begin(c, WALK_FOR_DELETE, FALSE, WALK_ENTER);
}

static VOID httpd_do_mkcol(HttpConn *c)
{
    BPTR made;

    if (!httpd_may_write(c))
        return;

    /* A new name in the drawer above, which a lock on that drawer protects
       whatever its depth, RFC 4918 7.1. */
    if (!httpd_lock_allows_parent(c, c->path.path))
        return;

    /* RFC 4918 9.3: a body the server does not understand is a 415, and this
       server understands none. */
    if (c->had_body)
    {
        httpd_error(c, 415, "this server takes no body on MKCOL");
        return;
    }

    /* A name the filesystem would truncate onto something else has already
       been refused by httpd_may_write(), so what is here is a real clash. */
    if (httpd_kind(c->path.path) >= 0)
    {
        httpd_error(c, 405, "something of that name is there already");
        return;
    }

    if (!httpd_parent(c->path.path, httpd_probe, sizeof(httpd_probe)) ||
        httpd_kind(httpd_probe) <= 0)
    {
        httpd_error(c, 409, "there is no drawer to make that in");
        return;
    }

    made = CreateDir((CONST_STRPTR)c->path.path);
    if (made == (BPTR)0)
    {
        httpd_error(c, httpd_dos_status(IoErr()),
                    "that drawer cannot be made");
        return;
    }
    UnLock(made);

    /* Made under a name the filesystem shortened, so it answers to two
       addresses and reads under both are refused.  Undone, as PUT's is. */
    if (httpd_name_cut(c->path.path, c->path.name))
    {
        (VOID)DeleteFile((CONST_STRPTR)c->path.path);
        httpd_error(c, 400,
                    "name too long");
        return;
    }

    httpd_empty(c, 201);
}

static BOOL httpd_resolve_dest(HttpConn *c)
{
    HttpPathResult why;

    if (c->head.dest_url[0] == '\0')
    {
        httpd_error(c, 400, "that method needs a Destination");
        return FALSE;
    }

    /* http_path_resolve() throws the authority away, which is right for the
       request target but would make a COPY to another host land on this one.
       RFC 4918 9.8.4: this server does not copy between hosts. */
    if (!http_path_destination_is_local(c->head.dest_url, c->head.host))
    {
        httpd_error(c, 502, "that destination is on another server");
        return FALSE;
    }

    why = httpd_resolve_path(c->head.dest_url, &c->dest);
    if (why != HTTP_PATH_OK)
    {
        if (httpd_verbose || httpd_trace)
            httpd_log(c, "refused destination \"%s\": %s", (LONG)c->head.dest_url,
                      (LONG)http_path_error(why));

        if (why == HTTP_PATH_BAD_UTF8)
            httpd_error(c, 400, "the destination is not UTF-8");
        else if (why == HTTP_PATH_UNMAPPABLE)
            httpd_error(c, 409,
                        "the name has a character this machine cannot store");
        else
            httpd_error(c, 403,
                        "destination refused");
        return FALSE;
    }

    if (c->dest.segments == 0 || (httpd_volumes && c->dest.segments == 1))
    {
        httpd_error(c, 403, httpd_volumes
                                   ? "a volume itself is not a destination"
                                   : "the served drawer itself is not a destination");
        return FALSE;
    }

    if (hs_equal(c->dest.path, c->path.path))
    {
        httpd_error(c, 403, "the source and the destination are the same");
        return FALSE;
    }

    /* Into itself is the one that would not stop: a to a/b is a walk that keeps
       finding what it has just copied. */
    if (http_path_within(c->path.path, c->dest.path))
    {
        httpd_error(c, 409, "that destination is inside the source");
        return FALSE;
    }

    /* Overwrite clears an existing destination before the copy starts.  If
       the source is below it, that clear deletes the source itself and the
       later copy can only report that it has gone. */
    if (http_path_within(c->dest.path, c->path.path))
    {
        httpd_error(c, 409, "the source is inside that destination");
        return FALSE;
    }

    return httpd_lock_allows(c, c->dest.path);
}

/* COPY and MOVE do at most three things, each a walk that runs across passes of
   the loop: clear the destination, put the source there, and for a MOVE remove
   the original.  httpd_walk_end() is what strings them together. */
static VOID httpd_copy_or_move(HttpConn *c, BOOL moving)
{
    LONG dst_kind;

    if (!httpd_may_write(c))
        return;

    /* A MOVE removes the source, so what is locked below it stops the move
       the way it stops a DELETE.  A COPY leaves the source where it is. */
    if (moving && !httpd_lock_allows_tree(c, c->path.path))
        return;

    /* A MOVE also takes the source's name out of the drawer above it. */
    if (moving && !httpd_lock_allows_parent(c, c->path.path))
        return;

    if (httpd_kind(c->path.path) < 0)
    {
        httpd_error(c, 404, "there is nothing there to copy");
        return;
    }

    if (!httpd_resolve_dest(c))
        return;

    if (!httpd_parent(c->dest.path, httpd_probe, sizeof(httpd_probe)) ||
        httpd_kind(httpd_probe) <= 0)
    {
        httpd_error(c, 409, "there is no drawer to put that in");
        return;
    }

    if (httpd_name_cut(c->dest.path, c->dest.name))
    {
        httpd_error(c, 400,
                    "name too long");
        return;
    }

    dst_kind = httpd_kind(c->dest.path);

    /* The destination is a name in its own drawer, so that drawer's lock has to
       allow it whether or not the destination itself is locked.  Asked after
       the destination resolves, because the drawer is not known before. */
    if (dst_kind < 0 && !httpd_lock_allows_parent(c, c->dest.path))
        return;

    /* With nothing at the destination the check above says nothing, and the
       destination is created shortened.  PUT and MKCOL undo that afterwards;
       a copied tree is too much to undo, so it is asked before the walk. */
    if (dst_kind < 0 &&
        !httpd_name_survives(c->dest.path, c->dest.name))
    {
        httpd_error(c, 400,
                    "name too long");
        return;
    }

    c->walk_move = moving ? 1 : 0;
    c->walk_new  = (dst_kind < 0) ? 1 : 0;

    c->fails       = 0;
    c->fails_len   = 0;
    c->fail_xml[0] = '\0';
    c->walk_status = 0;

    if (dst_kind >= 0)
    {
        if (!c->head.overwrite)
        {
            httpd_error(c, 412,
                        "destination exists (Overwrite: F)");
            return;
        }

        hs_copy(c->walk_src, sizeof(c->walk_src), c->dest.path);
        httpd_walk_begin(c, WALK_FOR_CLEAR, FALSE, WALK_ENTER);
        return;
    }

    httpd_walk_copy_stage(c);
}

static VOID httpd_do_copy(HttpConn *c)
{
    httpd_copy_or_move(c, FALSE);
}

static VOID httpd_do_move(HttpConn *c)
{
    httpd_copy_or_move(c, TRUE);
}

/* A file on this machine has one date and no other settable property.  RFC 4918
   9.2 wants every instruction executed or none, so the settable ones are
   counted first and the rest get 403 while their siblings get 424. */
static VOID httpd_do_proppatch(HttpConn *c)
{
    ULONG used = 0;
    ULONG pass;
    UBYTE i;
    BOOL  all = TRUE;
    BOOL  ok;

    if (!httpd_may_write(c))
        return;

    if (httpd_kind(c->path.path) < 0)
    {
        httpd_error(c, 404, "there is no such file");
        return;
    }

    /* No property named at all.  RFC 4918 14.24: a response carries either a
       status or at least one propstat, so an empty <D:response> is not a legal
       answer.  400 covers all three ways of getting here. */
    if (c->xml.props == 0)
    {
        httpd_error(c, 400, "that PROPPATCH names no property");
        return;
    }

    /* More names than there is room to report on.  RFC 4918 9.2 wants all of
       them executed or none, and a partial answer reads as a complete one. */
    if (c->xml.props_cut)
    {
        httpd_error(c, 400, "too many properties");
        return;
    }

    for (i = 0; i < c->xml.props; i++)
    {
        if (c->xml.prop_ok[i] == 0)
            all = FALSE;
    }

    if (all && c->xml.have_date &&
        !SetFileDate((CONST_STRPTR)c->path.path, &c->prop_date))
    {
        /* The one call there was did not go, so nothing was done and every
           name is refused rather than blamed on another. */
        for (i = 0; i < c->xml.props; i++)
            c->xml.prop_ok[i] = 0;

        all = FALSE;
    }

    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                   "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                   "<D:multistatus xmlns:D=\"DAV:\"");

    for (i = 0; i < c->xml.nsdecls; i++)
    {
        /* xmlns:D is ours already, and declaring it twice is not well formed. */
        if (hs_nicmp(c->xml.nsdecl[i], "xmlns:D=", 8) == 0)
            continue;

        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used, " ");
        ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                             c->xml.nsdecl[i]);
    }

    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         ">\n<D:response><D:href>");
    ok = ok && httpd_append_href(httpd_scratch, sizeof(httpd_scratch), &used,
                                 httpd_href(&c->path, NULL, FALSE));
    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         "</D:href>");

    /* One propstat for what was set and one for what was not, rather than one
       each, because the client reads the status off the group. */
    for (pass = 0; pass < 2UL; pass++)
    {
        UBYTE wanted = (pass == 0UL) ? 1 : 0;
        BOOL  any = FALSE;

        for (i = 0; i < c->xml.props; i++)
        {
            if (c->xml.prop_ok[i] != wanted)
                continue;

            if (!any)
            {
                ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch),
                                     &used, "<D:propstat><D:prop>");
                any = TRUE;
            }

            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 "<");
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 c->xml.prop_name[i]);
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 "/>");
        }

        if (any)
        {
            const char *status;

            if (wanted == 0)
                status = "HTTP/1.1 403 Forbidden";
            else if (all)
                status = "HTTP/1.1 200 OK";
            else
                status = "HTTP/1.1 424 Failed Dependency";

            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 "</D:prop><D:status>");
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 status);
            ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                                 "</D:status></D:propstat>");
        }
    }

    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         "</D:response>\n</D:multistatus>\n");

    if (!ok)
    {
        httpd_error(c, 500, "that answer did not fit");
        return;
    }

    httpd_begin(c, 207);
    httpd_body_text(c, "text/xml; charset=utf-8", httpd_scratch);
}

static VOID httpd_do_lock(HttpConn *c)
{
    HttpLock *exact = NULL;
    HttpLock *held;
    HttpLock *l;
    ULONG     secs;
    ULONG     used = 0;
    BOOL      created;
    BOOL      ok;

    if (c->is_volumes_root)
    {
        httpd_error(c, 403, "the volume list itself is not lockable");
        return;
    }

    /* A restricted root and an individual volume root are lockable, so LOCK
       does not go through httpd_may_write().  The virtual list was refused
       above; the truncation check every other method gets is made here. */
    if (httpd_name_cut(c->path.path, c->path.name))
    {
        httpd_error(c, 400,
                    "name too long");
        return;
    }

    secs = (c->head.lock_secs > 0UL) ? c->head.lock_secs : HTTPD_LOCK_DEF;
    if (secs > HTTPD_LOCK_CAP)
        secs = HTTPD_LOCK_CAP;

    /* A LOCK with no body is a refresh of the token in If:, RFC 4918 9.10.2,
       and it is what a client sends every few minutes to keep a long copy
       alive, so answering it wrong ends the copy. */
    if (!c->had_body)
    {
        l = httplock_by_token(c->head.iftoken[0], httpd_now());
        if (l == NULL)
            l = httplock_by_token(c->head.iftoken[1], httpd_now());

        if (l == NULL)
        {
            httpd_error(c, 412, "that is not a lock this server is holding");
            return;
        }

        /* And it has to be a lock on the resource this request is about, or any
           client holding any token could refresh any lock in the table. */
        if (!httplock_covers(l, c->path.path))
        {
            httpd_error(c, 412, "that lock is not on that resource");
            return;
        }

        l->timeout = secs;
        l->expires = httpd_now() + secs;
    }
    else
    {
        held = httpd_lock_on(c->path.path);

        if (held != NULL && !httpd_holds(c, held))
        {
            /* RFC 4918 9.10.6 names the precondition: a lock is already there
               and this one would conflict with it. */
            httpd_begin(c, 423);
            httpd_body_text(c, "text/xml; charset=utf-8",
                            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                            "<D:error xmlns:D=\"DAV:\">"
                            "<D:no-conflicting-lock/></D:error>\n");
            return;
        }

        exact = httplock_exact(c->path.path);
        l     = exact;

        if (l == NULL)
        {
            l = httplock_free_slot();

            if (l == NULL)
            {
                httpd_error(c, 503,
                            "lock table full");
                return;
            }

            httpd_make_token(l->token, sizeof(l->token));
        }

        l->used    = 1;
        l->depth   = (c->head.depth != 0) ? 1 : 0;
        l->timeout = secs;
        l->expires = httpd_now() + secs;
        hs_copy(l->path, sizeof(l->path), c->path.path);
        hs_copy(l->owner, sizeof(l->owner), c->xml.owner);
    }

    /* A LOCK on a name that is not there yet is how Finder starts an upload,
       and RFC 4918 7.3 answers it 201 with a lock and no resource.  Nothing
       is created here, so a lock the client abandons leaves no empty file. */
    created = (httpd_kind(c->path.path) < 0) ? TRUE : FALSE;

    ok = hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                   "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
                   "<D:prop xmlns:D=\"DAV:\"><D:lockdiscovery>");
    ok = ok && httpd_activelock(l, httpd_scratch, sizeof(httpd_scratch),
                                &used);
    ok = ok && hs_append(httpd_scratch, sizeof(httpd_scratch), &used,
                         "</D:lockdiscovery></D:prop>\n");

    if (!ok)
    {
        httpd_error(c, 500, "that answer did not fit");
        return;
    }

    httpd_begin(c, created ? 201 : 200);
    httpd_out(c, "Lock-Token: <");
    httpd_out(c, l->token);
    httpd_out(c, ">\r\n");
    httpd_body_text(c, "text/xml; charset=utf-8", httpd_scratch);
}

static VOID httpd_do_unlock(HttpConn *c)
{
    HttpLock *l;

    /* No header at all is a malformed request, RFC 4918 9.11: the Lock-Token is
       what an UNLOCK consists of. */
    if (c->head.unlock_token[0] == '\0')
    {
        httpd_error(c, 400, "UNLOCK needs a Lock-Token");
        return;
    }

    l = httplock_by_token(c->head.unlock_token, httpd_now());

    if (l == NULL)
    {
        httpd_error(c, 409, "that is not a lock this server is holding");
        return;
    }

    /* RFC 4918 9.11.1: the token has to name a lock that covers the address
       the request was made against, or one client can unlock another's. */
    if (!httplock_covers(l, c->path.path))
    {
        httpd_error(c, 409, "that lock is not on that address");
        return;
    }

    l->used = 0;

    httpd_empty(c, 204);
}

static BOOL httpd_agent_on(int route);
static VOID httpd_do_agent(HttpConn *c);
static BOOL httpd_begin_post(HttpConn *c);
static VOID httpd_sink_agent(HttpConn *c, const UBYTE *data, LONG len);

/* Only reached for an endpoint: httpd_dispatch() sends those to
   httpd_do_agent() first, and begin() refused every other POST. */
static VOID httpd_do_post(HttpConn *c)
{
    httpd_do_agent(c);
}

/* The table.  The Allow header is generated from it, so the two cannot
   disagree. */
static const HttpMethod httpd_methods[] =
{
    { "GET",      HTTPD_M_GET,      0,            httpd_do_get,      NULL,
      NULL },
    { "HEAD",     HTTPD_M_HEAD,     0,            httpd_do_get,      NULL,
      NULL },
    { "OPTIONS",  HTTPD_M_OPTIONS,  0,            httpd_do_options,  NULL,
      NULL },
    /* The body goes through the skimmer, which is where <allprop/>,
       <propname/> and a named <prop> list are told apart. */
    { "PROPFIND", HTTPD_M_PROPFIND, HTTPD_F_BODY, httpd_do_propfind,
      httpd_sink_xml, NULL },
    { "PUT",      HTTPD_M_PUT,      HTTPD_F_BODY | HTTPD_F_WRITE |
                                    HTTPD_F_UPLOAD,
                                                  httpd_do_put,
      httpd_sink_put, httpd_begin_put },
    { "DELETE",   HTTPD_M_DELETE,   HTTPD_F_WRITE, httpd_do_delete,  NULL,
      NULL },
    { "MKCOL",    HTTPD_M_MKCOL,    HTTPD_F_BODY | HTTPD_F_WRITE,
                                                   httpd_do_mkcol,   NULL,
      NULL },
    { "COPY",     HTTPD_M_COPY,     HTTPD_F_WRITE, httpd_do_copy,    NULL,
      NULL },
    { "MOVE",     HTTPD_M_MOVE,     HTTPD_F_WRITE, httpd_do_move,    NULL,
      NULL },
    { "PROPPATCH", HTTPD_M_PROPPATCH, HTTPD_F_BODY | HTTPD_F_WRITE,
                                                   httpd_do_proppatch,
      httpd_sink_xml, NULL },
    { "LOCK",     HTTPD_M_LOCK,     HTTPD_F_BODY | HTTPD_F_WRITE,
                                                   httpd_do_lock,
      httpd_sink_xml, NULL },
    { "UNLOCK",   HTTPD_M_UNLOCK,   HTTPD_F_WRITE, httpd_do_unlock,  NULL,
      NULL },
    /* The endpoints at /api only; anywhere else it is refused in begin(),
       before the body is read. */
    { "POST",     HTTPD_M_POST,     HTTPD_F_BODY, httpd_do_post,
      httpd_sink_agent, httpd_begin_post },
    { NULL,       HTTPD_M_UNKNOWN,  0,             NULL,             NULL,
      NULL }
};

static VOID httpd_allow_header(HttpConn *c)
{
    ULONG i;

    httpd_out(c, "Allow: ");

    for (i = 0; httpd_methods[i].name != NULL; i++)
    {
        if (i > 0UL)
            httpd_out(c, ", ");
        httpd_out(c, httpd_methods[i].name);
    }

    httpd_out(c, "\r\n");
}

static const HttpMethod *httpd_lookup(const char *name)
{
    ULONG i;

    for (i = 0; httpd_methods[i].name != NULL; i++)
    {
        if (hs_equal(name, httpd_methods[i].name))
            return &httpd_methods[i];
    }

    return NULL;
}

/* --------------------------------------------------------------- parsing --- */

/* The request head, from the first byte to the blank line.  FALSE when it has
   already answered.  The headers are read by httphead.c; what they mean for
   this server, the method, the reserved addresses and the path, is decided
   here. */
static BOOL httpd_parse(HttpConn *c, ULONG headlen)
{
    ULONG          status;
    HttpPathResult why;

    status = http_head_parse(&c->head, c->in, headlen,
                             httpd_target, sizeof(httpd_target),
                             httpd_value, sizeof(httpd_value));
    if (status != 0UL)
    {
        if (c->head.note != NULL && (httpd_verbose || httpd_trace))
            httpd_log(c, "refused Content-Length: %s", (LONG)c->head.note, 0);

        httpd_error(c, status, c->head.reason);
        return FALSE;
    }

    /* ---- what to do with it ------------------------------------------ */

    /* Past this point Content-Length and Transfer-Encoding have been read, so a
       refusal knows whether there is a body and how long it is.  A refusal
       before it does not, and must close rather than guess. */
    c->framed = 1;

    c->method = httpd_lookup(c->head.method);

    if (c->method == NULL)
    {
        /* 405 and not 501: the address is fine, the verb is not, and the
           Allow header names what there is instead. */
        httpd_error(c, 405, "unsupported method");
        return FALSE;
    }

    c->head_only = (c->method->id == HTTPD_M_HEAD) ? 1 : 0;
    c->had_body  = (c->head.body_left > 0UL ||
                    c->head.chunk.state != HTTP_CHUNK_OFF) ? 1 : 0;

    /* The ceiling is on a body this server holds.  A PUT's goes to a file as
       it arrives, so an upload is not measured against a buffer it never
       occupies. */
    if (c->head.body_left > HTTPD_BODY_MAX &&
        (c->method->flags & HTTPD_F_UPLOAD) == 0)
    {
        httpd_error(c, 413, "request body too large");
        return FALSE;
    }

    if (c->had_body && (c->method->flags & HTTPD_F_BODY) == 0)
    {
        httpd_error(c, 400, "that method takes no request body");
        return FALSE;
    }

    /* "OPTIONS *" asks about the server rather than about a resource. */
    if (c->method->id == HTTPD_M_OPTIONS && httpd_target[0] == '*')
    {
        hs_copy(c->path.path, sizeof(c->path.path), httpd_root);
        hs_copy(c->path.url, sizeof(c->path.url), "/");
        c->path.name[0]      = '\0';
        c->path.segments     = 0;
        c->path.trailing_slash = 1;
        c->is_volumes_root = httpd_volumes ? 1 : 0;
        return TRUE;
    }

    /* The terminal's own address, decided before the path is resolved.  It
       names no file, so there is nothing under the document root a relative
       segment or an encoding can reach.  A query string is allowed. */
    if (httpd_term_page[0] != '\0')
    {
        ULONG n = 0;

        while (httpd_target[n] != '\0' && httpd_target[n] != '?')
            n++;

        if (n == hs_len(HTTPD_TERM_URL) &&
            hs_nicmp(httpd_target, HTTPD_TERM_URL, n) == 0)
        {
            c->is_term = 1;
            hs_copy(c->path.url, sizeof(c->path.url), HTTPD_TERM_URL);
            c->path.path[0] = '\0';
            c->path.name[0] = '\0';

            /* `?take=1` is a request to take the terminal off whoever has it.
               Looked for anywhere in the string, because no other parameter
               is read. */
            if (httpd_target[n] == '?')
            {
                int slot = http_request_query_session(httpd_target);

                c->ws_slot = (slot < 0) ? HTTP_TERM_SLOTS : (UBYTE)slot;
                c->ws_take = http_request_query_take(httpd_target) ? 1 : 0;
                c->ws_fresh = http_request_query_fresh(httpd_target) ? 1 : 0;
            }

            return TRUE;
        }
    }

    /* And the console's, on exactly the same rule.  `?take=1` means the same
       thing here: claim the session from whoever is holding it. */
    if (httpd_console_page[0] != '\0')
    {
        ULONG n = 0;

        while (httpd_target[n] != '\0' && httpd_target[n] != '?')
            n++;

        if (n == hs_len(HTTPD_CONSOLE_URL) &&
            hs_nicmp(httpd_target, HTTPD_CONSOLE_URL, n) == 0)
        {
            c->is_console = 1;
            hs_copy(c->path.url, sizeof(c->path.url), HTTPD_CONSOLE_URL);
            c->path.path[0] = '\0';
            c->path.name[0] = '\0';

            if (httpd_target[n] == '?')
                c->ws_take = http_request_query_take(httpd_target) ? 1 : 0;

            return TRUE;
        }
    }

    /* The file manager has no WebSocket half, but it is still an application
       address rather than a file in the DAV namespace. */
    if (httpd_files_page[0] != '\0')
    {
        ULONG n = 0;

        while (httpd_target[n] != '\0' && httpd_target[n] != '?')
            n++;

        if (n == hs_len(HTTPD_FILES_URL) &&
            hs_nicmp(httpd_target, HTTPD_FILES_URL, n) == 0)
        {
            c->is_files = 1;
            hs_copy(c->path.url, sizeof(c->path.url), HTTPD_FILES_URL);
            c->path.path[0] = '\0';
            c->path.name[0] = '\0';
            return TRUE;
        }
    }

    /* /iperf is an application address like the three above, not a file:
       resolved against the volume list (the default, no ROOT) its first
       segment named no volume and every measurement was refused with 403
       before httpd_iperf_hook() saw it.  It carried the same bytes the hook
       parses, so they go through as they are, up to any query. */
    if (hs_nicmp(httpd_target, "/iperf", 6) == 0 &&
        (httpd_target[6] == '\0' || httpd_target[6] == '/' ||
         httpd_target[6] == '?'))
    {
        ULONG n = 0;

        while (httpd_target[n] != '\0' && httpd_target[n] != '?' &&
               n < sizeof(c->path.url) - 1)
        {
            c->path.url[n] = httpd_target[n];
            n++;
        }
        c->path.url[n]  = '\0';
        c->path.path[0] = '\0';
        c->path.name[0] = '\0';
        return TRUE;
    }

    /* The endpoints /api lists, each only when its switch is on: off, the
       name is a file or a drawer like any other. */
    {
        ULONG id = 0;
        int   route = http_agent_route(httpd_target, &id);

        if (route != HTTP_AGENT_NONE &&
            httpd_agent_on((route == HTTP_AGENT_BAD_JOB) ? HTTP_AGENT_JOB
                                                         : route))
        {
            const char *q = http_agent_query(httpd_target);
            ULONG       n = 0;

            if (hs_len(q) >= (ULONG)HTTPD_AGENT_Q_MAX)
            {
                httpd_error(c, 414, "the query is too long");
                return FALSE;
            }

            c->areq = (HttpAgentReq *)ami_alloc(sizeof(*c->areq));
            if (c->areq == NULL)
            {
                httpd_error(c, 503, "no memory for the request");
                return FALSE;
            }
            hs_copy(c->areq->query, sizeof(c->areq->query), q);

            c->agent    = (UBYTE)route;
            c->agent_id = id;
            while (httpd_target[n] != '\0' && httpd_target[n] != '?' &&
                   n < sizeof(c->path.url) - 1)
            {
                c->path.url[n] = httpd_target[n];
                n++;
            }
            c->path.url[n]  = '\0';
            c->path.path[0] = '\0';
            c->path.name[0] = '\0';
            return TRUE;
        }
    }

    why = httpd_resolve_path(httpd_target, &c->path);
    if (why != HTTP_PATH_OK)
    {
        if (httpd_verbose || httpd_trace)
            httpd_log(c, "refused \"%s\": %s", (LONG)httpd_target,
                      (LONG)http_path_error(why));

        /* A name that is not UTF-8 is a bad request, and one the codeset
           cannot hold names no file here: nothing to probe in either. */
        if (why == HTTP_PATH_BAD_UTF8)
        {
            httpd_error(c, 400, "the path is not UTF-8");
            return FALSE;
        }
        if (why == HTTP_PATH_UNMAPPABLE)
        {
            BOOL makes = (c->method != NULL &&
                          (c->method->id == HTTPD_M_PUT ||
                           c->method->id == HTTPD_M_MKCOL ||
                           c->method->id == HTTPD_M_LOCK)) ? TRUE : FALSE;

            httpd_error(c, makes ? 409 : 404,
                        "the name has a character this machine cannot store");
            return FALSE;
        }

        /* 403 rather than 404 for every other one: whether the path exists is
           exactly what a caller probing for an escape wants told. */
        httpd_error(c, 403, "path refused");
        return FALSE;
    }

    if (httpd_volumes)
        c->is_volumes_root = (c->path.segments == 0) ? 1 : 0;

    return TRUE;
}

/* --------------------------------------------------------------- driving --- */

/* What was answered, whatever answered it.  Refusals go through here too. */
static VOID httpd_log_status(HttpConn *c)
{
    if (httpd_verbose || httpd_trace)
        httpd_log(c, "> %lu %s", (LONG)c->status,
                  (LONG)http_status_reason(c->status));
}

/* The state a condition in an If: is asking about.  `tag` is a Resource-Tag out
   of the header, or "" for the request target.  A tag outside this document
   root leaves both fields empty, which is a list that cannot hold. */
static VOID httpd_if_lookup(void *ctx, const char *tag, HttpIfState *out)
{
    HttpConn       *c = (HttpConn *)ctx;
    const char     *path = c->path.path;
    const HttpLock *l;

    if (tag[0] != '\0')
    {
        if (httpd_resolve_path(tag, &httpd_ifpath) != HTTP_PATH_OK)
            return;

        path = httpd_ifpath.path;
    }

    if (path[0] == '\0')
        return;                            /* the virtual volume collection */

    l = httpd_lock_on(path);
    if (l != NULL)
        hs_copy(out->token, sizeof(out->token), l->token);

    httpd_etag_of(path, out->etag, sizeof(out->etag));
}

/* If-Match and If-None-Match, RFC 7232 3.1 and 3.2.  Writes only, deliberately:
   on a read the same headers ask for a 304, and answering a GET 412 because a
   validator matched would break every browser.  FALSE when it has answered. */
static BOOL httpd_preconditions(HttpConn *c)
{
    char  etag[HTTPD_ETAG_MAX];
    BOOL  exists;

    if (c->is_volumes_root)
        return TRUE;                       /* a virtual collection has no tag */

    if (c->head.ifmatch[0] == '\0' && c->head.ifnone[0] == '\0')
        return TRUE;

    if ((c->method->flags & HTTPD_F_WRITE) == 0)
        return TRUE;

    exists = (httpd_kind(c->path.path) >= 0) ? TRUE : FALSE;

    if (c->head.ifnone[0] != '\0')
    {
        if (c->head.ifnone[0] == '*' && exists)
        {
            httpd_error(c, 412, "something of that name is there already");
            return FALSE;
        }

        if (c->head.ifnone[0] != '*' && exists)
        {
            httpd_etag_of(c->path.path, etag, sizeof(etag));

            if (http_frame_etag_listed(c->head.ifnone, etag, TRUE))
            {
                httpd_error(c, 412, "that is the version already there");
                return FALSE;
            }
        }
    }

    if (c->head.ifmatch[0] != '\0')
    {
        if (!exists)
        {
            httpd_error(c, 412, "there is nothing of that name here");
            return FALSE;
        }

        if (c->head.ifmatch[0] != '*')
        {
            httpd_etag_of(c->path.path, etag, sizeof(etag));

            if (!http_frame_etag_listed(c->head.ifmatch, etag, FALSE))
            {
                httpd_error(c, 412, "that is not the version that is there");
                return FALSE;
            }
        }
    }

    return TRUE;
}

/* ----------------------------------------------------------------- iperf --- */

/* One at a time, in a file-scope run: the machine has one network path and two
   measurements would be measuring each other.  A slice per pass of the loop and
   never a blocking call, for the reason CONN_WALK exists. */

/* The two sizes httpd_iperf_start() plans with, and the buffer that holds the
   larger.  NOT IPERF_BUF_MAX: that is what the iperf COMMAND accepts from -l,
   and sizing a resident daemon's buffer off a command's ceiling would cost
   httpd every byte that ceiling ever gains. */
#define HTTPD_IPERF_TCP_LEN 4096UL
#define HTTPD_IPERF_BUFLEN  HTTPD_IPERF_TCP_LEN

static IperfRun  httpd_iperf;
static UBYTE     httpd_iperf_buf[HTTPD_IPERF_BUFLEN];
static HttpConn *httpd_iperf_owner;      /* NULL when nothing is running    */

/* Compiled in, and small enough for httpd_body_text()'s 2 KB of out[].  No CDN,
   no font, no remote script: the Amiga serves every byte of it. */
static const char httpd_iperf_page[] =
"<!doctype html><title>AmiNetXDuo throughput</title><meta name=viewport "
"content=\"width=device-width,initial-scale=1\"><style>"
"body{font:15px/1.5 sans-serif;margin:2em auto;max-width:34em;padding:0 1em}"
"button{font:inherit;padding:.4em .7em;margin:.15em}"
"input{font:inherit;width:5em}"
"pre{background:#eee;padding:.8em;white-space:pre-wrap;word-break:break-all}"
"</style><h1>Throughput</h1>"
"<p>iperf 2, port 5001. The other end needs <b>iperf 2.x</b>, not iperf3."
"<p><label>seconds <input id=t value=10></label> "
"<label>peer <input id=h placeholder=optional></label>"
"<p><button onclick=\"r('tcp-rx')\">TCP in</button>"
"<button onclick=\"r('udp-rx')\">UDP in</button>"
"<button onclick=\"r('tcp-tx')\">TCP out</button>"
"<button onclick=\"r('udp-tx')\">UDP out</button>"
"<pre id=o>Pick a direction. \"in\" waits for a sender. \"out\" needs a peer.</pre>"
"<script>function r(d){var u='/iperf/'+d+'/'+t.value;"
"if(d.slice(-2)=='tx'){if(!h.value){o.textContent='\"out\" needs a peer address.';return}"
"u+='/'+h.value}o.textContent='running '+d+'...';"
"fetch(u).then(function(x){return x.text()}).then(function(s){o.textContent=s},"
"function(e){o.textContent='failed: '+e})}</script>";

/* The path segments, a whole number of seconds and a dotted peer, are read by
   httprequest.c.  The peer is deliberately not tool_sock_resolve(): a resolver
   call inside this loop stops the server answering anybody. */

static VOID httpd_iperf_release(HttpConn *c)
{
    if (httpd_iperf_owner == c)
    {
        iperf_end(&httpd_iperf, NULL);
        httpd_iperf_owner = NULL;
    }
}

/* The answer, as JSON, built with the same hs_append as every other body. */
static VOID httpd_iperf_answer(HttpConn *c, const IperfResult *res)
{
    char  addr[TOOL_ADDR_STRLEN];
    ULONG used = 0;
    BOOL  ok   = TRUE;

    tool_addr_text(httpd_sb, &res->peer, addr, sizeof(addr));

    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, "{\"protocol\":\"iperf2\",\"dir\":\"");
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, iperf_dir_name(res->dir));
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, "\",\"bytes\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, res->bytes_lo);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, ",\"bytes_high\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, res->bytes_hi);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, ",\"ms\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, res->ms);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, ",\"bits_per_sec\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, res->bits);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, ",\"packets\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, res->packets);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, ",\"lost\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, res->lost);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, ",\"outoforder\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, res->outoforder);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, ",\"peer_report\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, (ULONG)res->got_report);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, ",\"peer\":\"");
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, addr);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, "\",\"port\":");
    ok = ok && hs_append_num(httpd_page, sizeof(httpd_page), &used, (ULONG)res->peer_port);
    ok = ok && hs_append(httpd_page, sizeof(httpd_page), &used, "}");

    if (!ok)
    {
        httpd_error(c, 500, "the result did not fit");
        return;
    }

    httpd_begin(c, 200);
    httpd_header(c, "Cache-Control", "no-store");
    httpd_body_text(c, "application/json", httpd_page);
}

/* /iperf, or /iperf/<dir>/<seconds>[/<host>].  TRUE when this answered or took
   the connection over. */
static BOOL httpd_iperf_hook(HttpConn *c)
{
    const char     *u = c->path.url;
    HttpiperfParsed ip;
    IperfPlan       plan;
    const char     *why;

    httpiperf_parse(u, &ip);
    if (ip.kind == HTTPIPERF_NONE)
        return FALSE;

    /* GET and HEAD only.  Anything else is a client that found the name by
       walking the tree, and the answer is that it is not a file. */
    if (c->method->id != HTTPD_M_GET && c->method->id != HTTPD_M_HEAD)
    {
        httpd_error(c, 405, "/iperf is a measurement, not a file");
        return TRUE;
    }

    if (ip.kind == HTTPIPERF_PAGE)
    {
        httpd_begin(c, 200);
        httpd_body_text(c, "text/html; charset=utf-8", httpd_iperf_page);
        return TRUE;
    }

    if (ip.kind == HTTPIPERF_ERR)
    {
        httpd_error(c, ip.status, ip.reason);
        return TRUE;
    }

    iperf_plan_init(&plan);
    plan.dir     = (UBYTE)ip.dir;
    plan.seconds = ip.seconds;

    plan.buflen = (plan.dir == IPERF_UDP_TX || plan.dir == IPERF_UDP_RX)
                      ? (ULONG)IPERF_UDP_DEFAULT : HTTPD_IPERF_TCP_LEN;

    if (plan.dir == IPERF_UDP_TX)
        plan.rate_kbit = 1000UL;

    /* Checked before anything is opened, and it is the same check the command
       makes: a run that is not bounded is refused here too. */
    why = iperf_plan_check(&plan);
    if (why != NULL)
    {
        httpd_error(c, 400, why);
        return TRUE;
    }

    if (plan.dir == IPERF_TCP_TX || plan.dir == IPERF_UDP_TX)
    {
        ULONG v4;
        ULONG st = httpiperf_peer(ip.peer, &v4, &why);

        if (st != 200)
        {
            httpd_error(c, st, why);
            return TRUE;
        }

        tool_addr_v4(&plan.peer, v4);
    }
    else
    {
        tool_addr_v4(&plan.peer, 0);
    }

    if (httpd_iperf_owner != NULL)
    {
        /* One network path, so one measurement.  409 rather than a queue,
           because a second run would be measuring the first. */
        httpd_error(c, 409, "a measurement is already running");
        return TRUE;
    }

    if (iperf_begin(&httpd_iperf, httpd_sb, &plan, httpd_iperf_buf) != 0)
    {
        IperfResult res;

        iperf_end(&httpd_iperf, &res);
        httpd_error(c, 503, (res.stage != NULL) ? res.stage : "it did not start");
        return TRUE;
    }

    httpd_iperf_owner = c;
    c->state = CONN_IPERF;
    return TRUE;
}

/* One slice, once per pass of the loop, for the connection that owns the run. */
static VOID httpd_iperf_slice(HttpConn *c)
{
    IperfResult res;
    LONG        state = iperf_slice(&httpd_iperf);

    if (state == IPERF_RUNNING)
        return;

    iperf_end(&httpd_iperf, &res);
    httpd_iperf_owner = NULL;

    if (state == IPERF_FAILED)
        httpd_error(c, 502, (res.stage != NULL) ? res.stage : "it failed");
    else
        httpd_iperf_answer(c, &res);

    httpd_log_status(c);
}

/* ----------------------------------------------------------------- agent --- */

/* The plain-HTTP control endpoints: /api lists them, httpagent.c decides what
   a request to one of them means, httpjob.c runs commands and httpfb.c reads
   and drives the screen.  Every answer here is key=value text unless the
   endpoint's row in the table says otherwise, and so is every refusal. */

#define HTTPD_RUN_TIMEOUT_DEF   60UL
#define HTTPD_RUN_TIMEOUT_MAX   3600UL
#define HTTPD_TASKS_MAX         96UL

/* Which switches are on, as http_agent_enabled() reads them. */
static unsigned int httpd_agent_have(VOID)
{
    unsigned int have = 0;

    if (httpd_term_page[0] != '\0')
        have |= HTTP_AGENT_T;
    if (httpd_console_page[0] != '\0')
        have |= HTTP_AGENT_C;
    if (httpd_files_page[0] != '\0')
        have |= HTTP_AGENT_F;

    return have;
}

static BOOL httpd_agent_on(int route)
{
    const HttpAgentEndpoint *e;
    ULONG                    i;

    for (i = 0; (e = http_agent_endpoint(i)) != NULL; i++)
        if (e->route == route)
            return (BOOL)http_agent_enabled(e, httpd_agent_have());

    return FALSE;
}

/* The buffer a long answer is built in: the connection's file buffer, which a
   connection that serves files has already. */
static char *httpd_agent_buf(HttpConn *c)
{
    if (c->fbuf == NULL)
        c->fbuf = (UBYTE *)ami_alloc(HTTPD_FILE_BUF);

    return (char *)c->fbuf;
}

static VOID httpd_header_long(HttpConn *c, const char *name, LONG value)
{
    httpd_out(c, name);
    httpd_out(c, ": ");
    if (value < 0L)
    {
        httpd_out(c, "-");
        value = -value;
    }
    httpd_out_num(c, (ULONG)value);
    httpd_out(c, "\r\n");
}

/* A small key=value answer, from httpd_page. */
static VOID httpd_agent_text(HttpConn *c, ULONG status, const char *body)
{
    httpd_header(c, "Cache-Control", "no-store");
    httpd_body_text(c, "text/plain; charset=utf-8", body);
    (VOID)status;
}

static VOID httpd_agent_fail(HttpConn *c, ULONG status, const char *why)
{
    ULONG used = 0;

    httpd_page[0] = '\0';
    (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "error", why);
    if (status == 404 || status == 405)
        (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "api",
                            "/api");

    httpd_begin(c, status);
    /* Every 503 here is a moment: a job slot, a picture, memory. */
    if (status == 503)
        httpd_header(c, "Retry-After", "2");
    if (status == 405)
    {
        char allow[96];

        if (http_agent_allow_list(c->agent, allow, sizeof(allow)))
            httpd_header(c, "Allow", allow);
    }
    httpd_agent_text(c, status, httpd_page);
}

/* A long answer already in fbuf[0..len). */
static VOID httpd_agent_mem(HttpConn *c, ULONG status, const char *type,
                            ULONG len)
{
    httpd_begin(c, status);
    httpd_header(c, "Cache-Control", "no-store");
    httpd_header(c, "Content-Type", type);
    httpd_header_num(c, "Content-Length", len);
    httpd_finish_head(c);
    c->producer  = PROD_MEM;
    c->file_left = len;
}

/* A parameter from the query, or from a form body when the query lacks it. */
static int httpd_agent_param(HttpConn *c, const char *name, char *out,
                             ULONG cap)
{
    int got = http_agent_param(c->areq->query, name, out, cap);

    if (got == 0 && c->areq->len > 0)
        got = http_agent_param(c->areq->body, name, out, cap);

    return got;
}

/* POST: the endpoints only.  The body is held, at most HTTPD_AGENT_BODY_MAX
   bytes; longer is a 413 at dispatch, not a cut command line. */
static BOOL httpd_begin_post(HttpConn *c)
{
    if (c->agent == 0 || c->areq == NULL)
    {
        httpd_error(c, 405, "POST is for the endpoints listed at /api");
        return FALSE;
    }

    /* /run?cmd=<line>: the body is the command's input, written to a file as
       it arrives exactly as a PUT's is, and abandoned the same way. */
    if (c->agent == HTTP_AGENT_RUN &&
        http_agent_param(c->areq->query, "cmd", httpd_value,
                         sizeof(httpd_value)) > 0)
    {
        static ULONG serial;
        ULONG        k = 0;

        c->put_temp[0] = '\0';
        (VOID)hs_append(c->put_temp, sizeof(c->put_temp), &k, "T:httpd-in-");
        (VOID)hs_append_num(c->put_temp, sizeof(c->put_temp), &k,
                            (ULONG)FindTask(NULL));
        (VOID)hs_append(c->put_temp, sizeof(c->put_temp), &k, "-");
        (VOID)hs_append_num(c->put_temp, sizeof(c->put_temp), &k, ++serial);

        c->put = Open((CONST_STRPTR)c->put_temp, MODE_NEWFILE);
        if (c->put == (BPTR)0)
        {
            c->put_temp[0] = '\0';
            httpd_agent_fail(c, 503, "cannot open an input file in T:");
            return FALSE;
        }
    }

    return TRUE;
}

static VOID httpd_sink_agent(HttpConn *c, const UBYTE *data, LONG len)
{
    HttpAgentReq *r = c->areq;

    if (r == NULL || len <= 0)
        return;

    if (c->put != (BPTR)0)
    {
        if (c->put_err == 0 && Write(c->put, (APTR)data, len) != len)
            c->put_err = IoErr();
        return;
    }

    if ((ULONG)r->len + (ULONG)len > (ULONG)HTTPD_AGENT_BODY_MAX)
    {
        r->over = 1;
        return;
    }

    CopyMem((APTR)data, (APTR)&r->body[r->len], (ULONG)len);
    r->len = (UWORD)(r->len + (UWORD)len);
    r->body[r->len] = '\0';
}

/* ------------------------------------------------------------- /api, /info */

static VOID httpd_agent_api(HttpConn *c, BOOL json)
{
    char  *buf = httpd_agent_buf(c);
    ULONG  len;

    if (buf == NULL)
    {
        httpd_agent_fail(c, 503, "no memory");
        return;
    }

    len = http_agent_api(buf, HTTPD_FILE_BUF, json ? 1 : 0,
                         httpd_agent_have(),
                         AMINETXDUO_VERSION " " AMINETXDUO_VERSION_HASH,
                         c->head.host);
    if (len == 0UL)
    {
        httpd_agent_fail(c, 500, "the list did not fit");
        return;
    }

    httpd_agent_mem(c, 200, json ? "application/json"
                                 : "text/plain; charset=utf-8", len);
}

#define HTTPD_AFB_68060     7

static const char *httpd_cpu(UWORD attn)
{
    if (attn & (1U << HTTPD_AFB_68060)) return "68060";
    if (attn & AFF_68040) return "68040";
    if (attn & AFF_68030) return "68030";
    if (attn & AFF_68020) return "68020";
    if (attn & AFF_68010) return "68010";
    return "68000";
}

static const char *httpd_fpu(UWORD attn)
{
    if (attn & AFF_FPU40)
        return (attn & (1U << HTTPD_AFB_68060)) ? "68060" : "68040";
    if (attn & AFF_68882) return "68882";
    if (attn & AFF_68881) return "68881";
    return "none";
}

/* "v.r" */
static BOOL httpd_kv_ver(char *b, ULONG cap, ULONG *u, const char *key,
                         ULONG v, ULONG r)
{
    char  text[24];
    ULONG n = 0;

    text[0] = '\0';
    (VOID)hs_append_num(text, sizeof(text), &n, v);
    (VOID)hs_append(text, sizeof(text), &n, ".");
    (VOID)hs_append_num(text, sizeof(text), &n, r);

    return (BOOL)http_agent_kv(b, cap, u, key, text);
}

/* A library's lib_IdString, without its line end, copied under Forbid(). */
static VOID httpd_idstring(struct Library *lib, char *out, ULONG cap)
{
    const char *id = (lib != NULL) ? (const char *)lib->lib_IdString : NULL;
    ULONG       i = 0;

    if (id != NULL)
        for (; i + 1UL < cap && id[i] != '\0' && id[i] != '\r' &&
               id[i] != '\n'; i++)
            out[i] = id[i];
    out[i] = '\0';
}

static ULONG httpd_uptime(VOID)
{
    struct EClockVal ev;
    ULONG            hz, q, r, hr;

    (VOID)ami_millis();                 /* opens timer.device */
    if (TimerBase == NULL)
        return 0;

    hz = ReadEClock(&ev);
    if (hz == 0UL)
        return 0;

    /* hi * 2^32 + lo over hz, in 32 bits: good for a year of uptime. */
    q  = 0xffffffffUL / hz;
    r  = 0xffffffffUL % hz + 1UL;
    hr = ev.ev_hi * r;

    return ev.ev_hi * q + hr / hz + ev.ev_lo / hz +
           (hr % hz + ev.ev_lo % hz) / hz;
}

static const char *httpd_screen_kind(UBYTE format, UWORD depth)
{
    switch (format)
    {
        case RFB_FMT_HAM6:  return "ham6";
        case RFB_FMT_HAM8:  return "ham8";
        case RFB_FMT_EHB:   return "ehb";
        case RFB_FMT_CLUT8: return "rtg-clut";
        case RFB_FMT_RGB565:return "rtg-truecolour";
        default:            return (depth > 0) ? "planar" : "none";
    }
}

static HttpConn *httpd_png_owner;

static VOID httpd_agent_info(HttpConn *c)
{
    typedef struct { NetStatusHeader h;
                     NetStatusInterface e[NX_MAX_PHYSICAL_INTERFACES]; } Ifs;
    char          *b = httpd_agent_buf(c);
    ULONG          cap = HTTPD_FILE_BUF;
    ULONG          u = 0;
    char           text[96];
    char           key[NETSTATUS_NAME_LEN + 24];
    struct Library *lib;
    ULONG          wv = 0, wr = 0;
    BOOL           wb = FALSE;
    UWORD          attn = SysBase->AttnFlags;
    Ifs           *ifs;
    LONG           n, i;

    if (b == NULL)
    {
        httpd_agent_fail(c, 503, "no memory");
        return;
    }
    b[0] = '\0';

    (VOID)http_agent_kv(b, cap, &u, "api", "/api");
    (VOID)http_agent_kv(b, cap, &u, "server", "httpd");
    (VOID)http_agent_kv(b, cap, &u, "version", AMINETXDUO_VERSION);
    (VOID)http_agent_kv(b, cap, &u, "build", AMINETXDUO_VERSION_HASH);

    Forbid();
    httpd_idstring(httpd_sb, text, sizeof(text));
    Permit();
    (VOID)http_agent_kv(b, cap, &u, "bsdsocket", text);
    (VOID)httpd_kv_ver(b, cap, &u, "bsdsocket.version", httpd_sb->lib_Version,
                       httpd_sb->lib_Revision);
    (VOID)httpd_kv_ver(b, cap, &u, "kickstart", SysBase->LibNode.lib_Version,
                       SysBase->SoftVer);
    (VOID)httpd_kv_ver(b, cap, &u, "exec", SysBase->LibNode.lib_Version,
                       SysBase->LibNode.lib_Revision);

    /* Only when something has loaded it already: opening it reads LIBS:. */
    Forbid();
    lib = (struct Library *)FindName(&SysBase->LibList,
                                     (CONST_STRPTR)"version.library");
    if (lib != NULL)
    {
        wv = lib->lib_Version;
        wr = lib->lib_Revision;
        wb = TRUE;
    }
    Permit();
    if (wb)
        (VOID)httpd_kv_ver(b, cap, &u, "workbench", wv, wr);
    else
        (VOID)http_agent_kv(b, cap, &u, "workbench", "unknown");

    (VOID)http_agent_kv(b, cap, &u, "cpu", httpd_cpu(attn));
    (VOID)http_agent_kv(b, cap, &u, "fpu", httpd_fpu(attn));
    (VOID)http_agent_kv_num(b, cap, &u, "chip_free", AvailMem(MEMF_CHIP));
    (VOID)http_agent_kv_num(b, cap, &u, "chip_largest",
                            AvailMem(MEMF_CHIP | MEMF_LARGEST));
    (VOID)http_agent_kv_num(b, cap, &u, "fast_free", AvailMem(MEMF_FAST));
    (VOID)http_agent_kv_num(b, cap, &u, "fast_largest",
                            AvailMem(MEMF_FAST | MEMF_LARGEST));
    (VOID)http_agent_kv_num(b, cap, &u, "uptime_s", httpd_uptime());

    /* Emu68 publishes its device tree as a resource; nothing else does. */
    Forbid();
    lib = (struct Library *)OpenResource((CONST_STRPTR)"devicetree.resource");
    httpd_idstring(lib, text, sizeof(text));
    Permit();
    (VOID)http_agent_kv(b, cap, &u, "emu68", (lib != NULL) ? "yes" : "no");
    if (lib != NULL)
    {
        (VOID)http_agent_kv(b, cap, &u, "emu68.devicetree", text);
        (VOID)httpd_kv_ver(b, cap, &u, "emu68.devicetree.version",
                           lib->lib_Version, lib->lib_Revision);
    }

    /* Not while a picture is being taken: that holds the same state. */
    if (httpd_png_owner == NULL)
    {
        HttpFbShot s;

        if (http_fb_shot_begin(&s))
        {
            (VOID)http_agent_kv_num(b, cap, &u, "screen.width", s.width);
            (VOID)http_agent_kv_num(b, cap, &u, "screen.height", s.height);
            (VOID)http_agent_kv_num(b, cap, &u, "screen.depth", s.depth);
            (VOID)http_agent_kv(b, cap, &u, "screen.format",
                                httpd_screen_kind(s.format, s.depth));
        }
        else
        {
            (VOID)http_agent_kv(b, cap, &u, "screen", http_fb_fault());
        }
        http_fb_shot_end();
    }

    {
        ULONG live = 0;
        HttpJob *j;

        for (i = 0; (j = http_job_at((ULONG)i)) != NULL; i++)
            if (j->clock.state == HTTP_JOB_RUNNING)
                live++;
        (VOID)http_agent_kv_num(b, cap, &u, "jobs.running", live);
    }

    ifs = (Ifs *)ami_alloc(sizeof(*ifs));
    n = (ifs != NULL) ? tool_netstatus_query(httpd_sb, NETSTATUS_INTERFACES,
                                              ifs, sizeof(*ifs),
                                              sizeof(NetStatusInterface))
                      : -1L;
    if (n < 0)
        (VOID)http_agent_kv(b, cap, &u, "interfaces", "unknown");
    else
        (VOID)http_agent_kv_num(b, cap, &u, "interfaces", (ULONG)n);

    for (i = 0; i < n && i < (LONG)NX_MAX_PHYSICAL_INTERFACES; i++)
    {
        const NetStatusInterface *e = &ifs->e[i];
        ToolAddr a;
        ULONG    k = 0;

        key[0] = '\0';
        (VOID)hs_append(key, sizeof(key), &k, "if.");
        if (e->nsi_Name[0] != '\0')
        {
            char name[NETSTATUS_NAME_LEN + 1];

            tool_copy_string(name, sizeof(name), e->nsi_Name);
            (VOID)hs_append(key, sizeof(key), &k, name);
        }
        else
        {
            (VOID)hs_append(key, sizeof(key), &k, "if");
            (VOID)hs_append_num(key, sizeof(key), &k, e->nsi_Index);
        }

        tool_addr_v4(&a, e->nsi_Address);
        tool_addr_text(httpd_sb, &a, text, sizeof(text));
        (VOID)hs_append(key, sizeof(key), &k, ".address");
        (VOID)http_agent_kv(b, cap, &u, key, text);
        key[k - 8] = '\0';
        k -= 8;
        (VOID)hs_append(key, sizeof(key), &k, ".link");
        (VOID)http_agent_kv(b, cap, &u, key,
                            (e->nsi_Flags & NETSTATUS_IF_LINKUP) ? "up" : "down");
        key[k - 5] = '\0';
        k -= 5;
        (VOID)hs_append(key, sizeof(key), &k, ".online");
        (VOID)http_agent_kv(b, cap, &u, key,
                            (e->nsi_Flags & NETSTATUS_IF_ONLINE) ? "yes" : "no");
    }
    ami_free(ifs);

    httpd_agent_mem(c, 200, "text/plain; charset=utf-8", u);
}

/* ---------------------------------------------------------------- /screen */

static HttpPng     httpd_png;
static HttpFbShot  httpd_shot;
static UBYTE      *httpd_png_rows;
static ULONG       httpd_png_row_bytes;
static UWORD       httpd_png_band;
static UWORD       httpd_png_y;
static UBYTE       httpd_png_bits;
static UBYTE       httpd_png_stage;

static VOID httpd_png_release(HttpConn *c)
{
    if (httpd_png_owner != c)
        return;

    http_fb_shot_end();
    ami_free(httpd_png_rows);
    httpd_png_rows  = NULL;
    httpd_png_owner = NULL;
}

static VOID httpd_agent_screen(HttpConn *c)
{
    ULONG size;
    ULONG row_max;
    char  shape[40];
    ULONG k = 0;

    if (httpd_png_owner != NULL)
    {
        httpd_agent_fail(c, 503, "another picture is being taken");
        return;
    }

    if (httpd_agent_buf(c) == NULL)
    {
        httpd_agent_fail(c, 503, "no memory");
        return;
    }

    if (!http_fb_shot_begin(&httpd_shot))
    {
        http_fb_shot_end();
        httpd_agent_fail(c, 503, http_fb_fault());
        return;
    }

    httpd_png_bits = (httpd_shot.type == HTTP_FB_SHOT_RGB)
                         ? 8 : http_png_bits_for(httpd_shot.colours);
    size = http_png_size(httpd_shot.width, httpd_shot.height, httpd_shot.type,
                         httpd_png_bits, httpd_shot.colours);
    httpd_png_row_bytes = (httpd_shot.type == HTTP_FB_SHOT_RGB)
        ? (ULONG)httpd_shot.width * 3UL
        : ((ULONG)httpd_shot.width * httpd_png_bits + 7UL) / 8UL;

    /* As many rows a pass as their PNG fits in the file buffer beside the
       head and the tail, which a pass can also carry. */
    row_max = httpd_png_row_bytes + 1UL +
              5UL * ((httpd_png_row_bytes + 1UL) / 65535UL + 2UL);
    httpd_png_band = (UWORD)((HTTPD_FILE_BUF - HTTP_PNG_HEAD_MAX -
                              HTTP_PNG_TAIL) / row_max);
    if (httpd_png_band > httpd_shot.height)
        httpd_png_band = httpd_shot.height;

    httpd_png_rows = (httpd_png_band > 0)
        ? (UBYTE *)ami_alloc(httpd_png_row_bytes * httpd_png_band) : NULL;
    if (size == 0UL || httpd_png_rows == NULL)
    {
        http_fb_shot_end();
        ami_free(httpd_png_rows);
        httpd_png_rows = NULL;
        httpd_agent_fail(c, 503, (size == 0UL) ? "this screen has no PNG shape"
                                               : "no memory for the rows");
        return;
    }

    httpd_png_owner = c;
    httpd_png_y     = 0;
    httpd_png_stage = 0;

    (VOID)hs_append_num(shape, sizeof(shape), &k, httpd_shot.width);
    (VOID)hs_append(shape, sizeof(shape), &k, "x");
    (VOID)hs_append_num(shape, sizeof(shape), &k, httpd_shot.height);
    (VOID)hs_append(shape, sizeof(shape), &k, "x");
    (VOID)hs_append_num(shape, sizeof(shape), &k, httpd_shot.depth);

    httpd_begin(c, 200);
    httpd_header(c, "Cache-Control", "no-store");
    httpd_header(c, "Content-Type", "image/png");
    httpd_header(c, "X-Amiga-Screen", shape);
    httpd_header_num(c, "Content-Length", size);
    httpd_finish_head(c);

    if (c->head_only)
    {
        httpd_png_release(c);
        c->producer = PROD_NONE;
        return;
    }

    c->producer = PROD_PNG;
}

/* The next piece of the picture into fbuf.  FALSE when it is all sent, or
   when the screen changed under it: the length is promised, so the only
   honest end then is to close. */
static BOOL httpd_produce_png(HttpConn *c)
{
    UBYTE *o = c->fbuf;
    ULONG  n = 0;

    if (httpd_png_owner != c || o == NULL)
        return FALSE;

    if (httpd_png_stage == 0)
    {
        n = http_png_begin(&httpd_png, httpd_shot.width, httpd_shot.height,
                           httpd_shot.type, httpd_png_bits, httpd_shot.pal,
                           httpd_shot.colours, o);
        httpd_png_stage = 1;
    }

    if (httpd_png_stage == 1)
    {
        UWORD rows = httpd_png_band;
        UWORD i;

        if (rows > (UWORD)(httpd_shot.height - httpd_png_y))
            rows = (UWORD)(httpd_shot.height - httpd_png_y);

        if (!http_fb_shot_rows(httpd_png_y, rows, httpd_png_rows,
                               httpd_png_row_bytes, httpd_png_bits))
        {
            httpd_log(c, "screen.png stopped: %s", (LONG)http_fb_fault(), 0);
            httpd_png_release(c);
            c->head.keepalive = 0;
            return FALSE;
        }

        for (i = 0; i < rows; i++)
            n += http_png_row(&httpd_png,
                              httpd_png_rows + (ULONG)i * httpd_png_row_bytes,
                              o + n);
        httpd_png_y = (UWORD)(httpd_png_y + rows);
        if (httpd_png_y >= httpd_shot.height)
            httpd_png_stage = 2;
    }

    if (httpd_png_stage == 2)
    {
        n += http_png_end(&httpd_png, o + n);
        httpd_png_release(c);
    }

    if (n == 0UL)
        return FALSE;

    c->out_in_fbuf = 1;
    c->out_len     = n;
    return TRUE;
}

/* ----------------------------------------------------------------- /input */

static VOID httpd_agent_input(HttpConn *c)
{
    /* The escape scratch, free inside one dispatch, and 2 KB or more. */
    char        *v = httpd_escape;
    ULONG        events = 0;
    BOOL         any = FALSE;
    int          got;
    ULONG        used = 0;

    if (!http_fb_input_ready())
    {
        httpd_agent_fail(c, 503, "input.device is not open");
        return;
    }

    got = httpd_agent_param(c, "click", v, HTTPD_AGENT_BODY_MAX + 1);
    if (got != 0)
    {
        long x = 0, y = 0;
        char b[8];
        BOOL right = FALSE;

        if (got < 0 || !http_agent_click(v, &x, &y))
        {
            httpd_agent_fail(c, 400, "click= takes x,y in screen pixels");
            return;
        }
        if (httpd_agent_param(c, "button", b, sizeof(b)) > 0)
        {
            if (hs_equal(b, "right"))
                right = TRUE;
            else if (!hs_equal(b, "left"))
            {
                httpd_agent_fail(c, 400, "button= is left or right");
                return;
            }
        }
        if (!http_fb_input_click((LONG)x, (LONG)y, right))
        {
            httpd_agent_fail(c, 503, "there is no screen");
            return;
        }
        events += 2;
        any = TRUE;
    }

    got = httpd_agent_param(c, "type", v, HTTPD_AGENT_BODY_MAX + 1);
    if (got != 0)
    {
        size_t len = 0;
        LONG   k;

        if (got < 0 ||
            txt_utf8_to_local_exact(http_path_get_codeset(), (const uint8_t *)v,
                                    hs_len(v), (uint8_t *)v,
                                    HTTPD_AGENT_BODY_MAX + 1, &len) != TXT_OK)
        {
            httpd_agent_fail(c, 400, "type= is not text this machine has");
            return;
        }
        k = http_fb_input_text(v, (ULONG)len, 0);
        if (k < 0)
        {
            httpd_agent_fail(c, 400, "a character of type= has no key");
            return;
        }
        events += (ULONG)k;
        any = TRUE;
    }

    got = httpd_agent_param(c, "key", v, HTTPD_AGENT_BODY_MAX + 1);
    if (got != 0)
    {
        HttpAgentKey k;

        if (got < 0 || !http_agent_key(v, &k))
        {
            httpd_agent_fail(c, 400, "key= is not a key name (see /api)");
            return;
        }
        if (k.ch != 0)
        {
            if (http_fb_input_text(&k.ch, 1, k.qual) < 0)
            {
                httpd_agent_fail(c, 400, "that key is not on this keymap");
                return;
            }
        }
        else
        {
            http_fb_input_key(k.raw, k.qual);
        }
        events++;
        any = TRUE;
    }

    if (!any)
    {
        httpd_agent_fail(c, 400, "give click=, type= or key=");
        return;
    }

    httpd_page[0] = '\0';
    (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "input", "ok");
    (VOID)http_agent_kv_num(httpd_page, sizeof(httpd_page), &used, "events",
                            events);
    httpd_begin(c, 200);
    httpd_agent_text(c, 200, httpd_page);
}

/* ------------------------------------------------------------- /run, /jobs */

static VOID httpd_job_headers(HttpConn *c, const HttpJob *j)
{
    httpd_header_num(c, "X-Amiga-Job", j->id);
    httpd_header(c, "X-Amiga-State", http_agent_state_name(j->clock.state));
    if (j->fin)
        httpd_header_long(c, "X-Amiga-RC", j->rc);
    httpd_header_num(c, "X-Amiga-Seconds", http_job_seconds(j));
}

/* The job's output so far, as UTF-8, as the body. */
static VOID httpd_job_answer(HttpConn *c, HttpJob *j)
{
    httpd_begin(c, 200);
    httpd_header(c, "Cache-Control", "no-store");
    httpd_job_headers(c, j);
    httpd_header(c, "Content-Type", "text/plain; charset=utf-8");

    if (!c->job_held)
    {
        http_job_hold(j);
        c->job_held = 1;
        c->job_id   = j->id;
    }

    if (httpd_agent_buf(c) != NULL && !c->head_only)
        c->file = Open((CONST_STRPTR)j->file, MODE_OLDFILE);

    if (c->file == (BPTR)0)
    {
        httpd_header_num(c, "Content-Length", 0);
        httpd_finish_head(c);
        c->producer = PROD_NONE;
        return;
    }

    c->producer = PROD_JOB;
    httpd_begin_stream(c);
}

/* Where in fbuf the raw output is read, and how much.  The UTF-8 written in
   front of it grows at most three bytes a byte, which stays behind the read
   cursor for any read of this size. */
#define HTTPD_JOB_RAW_AT    24576UL
#define HTTPD_JOB_RAW_MAX   8000L

static BOOL httpd_produce_job(HttpConn *c)
{
    static const char hex[] = "0123456789abcdef";
    UBYTE  *o = c->fbuf;
    LONG    got;
    size_t  n;
    ULONG   at;
    ULONG   v;
    BOOL    settled;
    char    last[48];

    if (o == NULL)
        return FALSE;

    if (c->file == (BPTR)0)
        return FALSE;                   /* the end has been sent           */

    /* Settled BEFORE the read: a job is settled only after its runner has
       closed the output, so an empty read after that is the true end. */
    {
        HttpJob *j = http_job_find(c->job_id);

        settled = (BOOL)(j == NULL || j->clock.state != HTTP_JOB_RUNNING);
        if (c->job_follow && j != NULL && settled)
        {
            ULONG k = 0;
            LONG  rc = j->fin ? j->rc : -1L;

            /* The last line of a stream: RS, then key=value.  A client
               strips it and exits with the RC. */
            last[0] = '\0';
            (VOID)hs_append(last, sizeof(last), &k, "\036rc=");
            if (rc < 0L)
            {
                (VOID)hs_append(last, sizeof(last), &k, "-");
                rc = -rc;
            }
            (VOID)hs_append_num(last, sizeof(last), &k, (ULONG)rc);
            (VOID)hs_append(last, sizeof(last), &k, " state=");
            (VOID)hs_append(last, sizeof(last), &k,
                            http_agent_state_name(j->clock.state));
            (VOID)hs_append(last, sizeof(last), &k, "\n");
        }
    }

    got = Read(c->file, (APTR)(o + HTTPD_JOB_RAW_AT), HTTPD_JOB_RAW_MAX);
    if (got <= 0)
    {
        if (c->job_follow && !settled)
        {
            c->job_wait = 1;
            return FALSE;
        }

        Close(c->file);
        c->file = (BPTR)0;

        n = 0;
        if (c->job_follow && last[0] != '\0')
        {
            n = hs_len(last);
            CopyMem((APTR)last, (APTR)(o + 8), n);
        }

        if (!c->chunked)
        {
            if (n == 0)
                return FALSE;
            c->out_in_fbuf = 1;
            c->out_sent    = 8;
            c->out_len     = 8UL + (ULONG)n;
            return TRUE;
        }

        /* The status line as a chunk of its own, then the last chunk. */
        at = 8;
        v  = 8UL + (ULONG)n;
        if (n > 0)
        {
            ULONG z = (ULONG)n;

            o[--at] = '\n';
            o[--at] = '\r';
            do
            {
                o[--at] = (UBYTE)hex[z & 15UL];
                z >>= 4;
            } while (z != 0UL);
            o[v++] = '\r';
            o[v++] = '\n';
        }
        CopyMem((APTR)"0\r\n\r\n", (APTR)(o + v), 5);
        c->out_in_fbuf = 1;
        c->out_sent    = at;
        c->out_len     = v + 5UL;
        return TRUE;
    }

    n = txt_local_to_utf8_str(http_path_get_codeset(), o + HTTPD_JOB_RAW_AT,
                              (size_t)got, o + 8, HTTPD_JOB_RAW_AT - 16UL,
                              NULL);

    if (!c->chunked)
    {
        c->out_in_fbuf = 1;
        c->out_sent    = 8;
        c->out_len     = 8UL + (ULONG)n;
        return TRUE;
    }

    /* The chunk size written backwards in front of the data. */
    at = 8;
    o[--at] = '\n';
    o[--at] = '\r';
    v = (ULONG)n;
    do
    {
        o[--at] = (UBYTE)hex[v & 15UL];
        v >>= 4;
    } while (v != 0UL);

    o[8 + n]     = '\r';
    o[8 + n + 1] = '\n';
    c->out_in_fbuf = 1;
    c->out_sent    = at;
    c->out_len     = 8UL + (ULONG)n + 2UL;
    return TRUE;
}

static VOID httpd_agent_run(HttpConn *c)
{
    char        *cmd = c->areq->body;
    const char  *why = NULL;
    ULONG        status = 503;
    ULONG        timeout = HTTPD_RUN_TIMEOUT_DEF;
    ULONG        detach = 0;
    ULONG        stream = 0;
    const char  *infile = NULL;
    size_t       len = 0;
    BPTR         dir = (BPTR)0;
    HttpJob     *j;
    int          got;

    if (http_agent_number(c->areq->query, "timeout", HTTPD_RUN_TIMEOUT_MAX,
                          &timeout) < 0)
    {
        httpd_agent_fail(c, 400, "timeout= is whole seconds, 0 to 3600");
        return;
    }
    if (http_agent_number(c->areq->query, "detach", 1, &detach) < 0 ||
        http_agent_number(c->areq->query, "stream", 1, &stream) < 0)
    {
        httpd_agent_fail(c, 400, "detach= and stream= are 0 or 1");
        return;
    }

    /* ?cmd= carries the line and the body was the input: see begin. */
    if (c->put_temp[0] != '\0')
    {
        if (c->put != (BPTR)0)
        {
            Close(c->put);
            c->put = (BPTR)0;
        }
        if (c->put_err != 0)
        {
            httpd_agent_fail(c, 507, "the input did not fit in T:");
            return;
        }
        if (http_agent_param(c->areq->query, "cmd", cmd,
                             HTTPD_AGENT_BODY_MAX + 1) <= 0)
        {
            httpd_agent_fail(c, 400, "cmd= is not a command line");
            return;
        }
        c->areq->len = (UWORD)hs_len(cmd);
        infile = c->put_temp;
    }

    /* One line: a trailing line end from `echo` or a file is not part of it,
       and one inside it would be a second command. */
    while (c->areq->len > 0 && (cmd[c->areq->len - 1] == '\n' ||
                                cmd[c->areq->len - 1] == '\r'))
        cmd[--c->areq->len] = '\0';

    if (txt_utf8_to_local_exact(http_path_get_codeset(), (const uint8_t *)cmd,
                                c->areq->len, (uint8_t *)cmd,
                                HTTPD_AGENT_BODY_MAX + 1, &len) != TXT_OK)
    {
        httpd_agent_fail(c, 400, "the command is not text this machine has");
        return;
    }
    cmd[len] = '\0';
    for (got = 0; (size_t)got < len; got++)
        if (cmd[got] == '\n' || cmd[got] == '\r')
        {
            httpd_agent_fail(c, 400, "one command line, no line breaks");
            return;
        }

    got = http_agent_param(c->areq->query, "dir", httpd_value,
                           sizeof(httpd_value));
    if (got < 0)
    {
        httpd_agent_fail(c, 400, "dir= is not a path");
        return;
    }
    if (got > 0)
    {
        size_t dl = 0;

        if (txt_utf8_to_local_exact(http_path_get_codeset(),
                                    (const uint8_t *)httpd_value,
                                    hs_len(httpd_value),
                                    (uint8_t *)httpd_value,
                                    sizeof(httpd_value), &dl) != TXT_OK)
        {
            httpd_agent_fail(c, 400, "dir= is not a path");
            return;
        }
        httpd_value[dl] = '\0';
        dir = Lock((CONST_STRPTR)httpd_value, ACCESS_READ);
        if (dir == (BPTR)0)
        {
            httpd_agent_fail(c, 404, "dir= names no drawer");
            return;
        }
    }

    j = http_job_start(cmd, infile, dir, timeout * 1000UL, &why, &status);
    if (j == NULL)
    {
        httpd_agent_fail(c, status, why);
        return;
    }
    c->put_temp[0] = '\0';             /* the job deletes it now          */

    if (httpd_verbose || httpd_trace)
        httpd_log(c, "job %lu: %s", (LONG)j->id, (LONG)j->cmd);

    if (detach)
    {
        ULONG used = 0;
        char  where[24];
        ULONG k = 0;

        (VOID)hs_append(where, sizeof(where), &k, "/jobs/");
        (VOID)hs_append_num(where, sizeof(where), &k, j->id);

        httpd_page[0] = '\0';
        (VOID)http_agent_kv_num(httpd_page, sizeof(httpd_page), &used, "job",
                                j->id);
        (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "state",
                            "running");
        httpd_begin(c, 202);
        httpd_header_num(c, "X-Amiga-Job", j->id);
        httpd_header(c, "X-Amiga-State", "running");
        httpd_header(c, "Location", where);
        httpd_agent_text(c, 202, httpd_page);
        return;
    }

    http_job_hold(j);
    c->job_held = 1;
    c->job_id   = j->id;

    /* ?stream=1: the answer starts now and the output follows as the job
       writes it, a chunk at a time, ending with a status line. */
    if (stream)
    {
        httpd_begin(c, 200);
        httpd_header(c, "Cache-Control", "no-store");
        httpd_header_num(c, "X-Amiga-Job", j->id);
        httpd_header(c, "X-Amiga-State", "running");
        httpd_header(c, "Content-Type", "text/plain; charset=utf-8");
        if (httpd_agent_buf(c) != NULL)
            c->file = Open((CONST_STRPTR)j->file, MODE_OLDFILE);
        c->job_follow = 1;
        c->producer   = (c->file != (BPTR)0) ? PROD_JOB : PROD_NONE;
        httpd_begin_stream(c);
        return;
    }

    /* Waited for a pass at a time in the serve loop, as an iperf run is. */
    c->state    = CONN_JOB;
}

/* A connection waiting on its /run: answered once the job has settled. */
static VOID httpd_job_wait(HttpConn *c)
{
    HttpJob *j = http_job_find(c->job_id);

    /* A stream that had nothing new: look again, through the write path,
       once a tick.  Its clock is the job's, not the idle timeout's. */
    if (c->job_follow)
    {
        c->progress = httpd_now();
        c->state    = CONN_SEND;
        return;
    }

    if (j == NULL)
    {
        c->job_held = 0;
        httpd_agent_fail(c, 500, "the job went away");
        httpd_log_status(c);
        return;
    }

    if (j->clock.state == HTTP_JOB_RUNNING)
        return;

    httpd_job_answer(c, j);
    httpd_log_status(c);
}

static VOID httpd_agent_jobs(HttpConn *c)
{
    char    *b = httpd_agent_buf(c);
    ULONG    u = 0;
    ULONG    i;
    HttpJob *j;
    char    *cmd8 = httpd_escape;   /* a command, as UTF-8: 3 x 512    */

    if (b == NULL)
    {
        httpd_agent_fail(c, 503, "no memory");
        return;
    }
    b[0] = '\0';

    http_job_poll();
    for (i = 0; http_job_at(i) != NULL; i++)
        ;
    (VOID)http_agent_kv_num(b, HTTPD_FILE_BUF, &u, "jobs", i);

    for (i = 0; (j = http_job_at(i)) != NULL; i++)
    {
        char  key[32];
        ULONG k = 0;
        ULONG base;
        size_t n;

        (VOID)hs_append(key, sizeof(key), &k, "job.");
        (VOID)hs_append_num(key, sizeof(key), &k, j->id);
        base = k;

        (VOID)hs_append(key, sizeof(key), &k, ".state");
        (VOID)http_agent_kv(b, HTTPD_FILE_BUF, &u, key,
                            http_agent_state_name(j->clock.state));
        if (j->fin)
        {
            key[base] = '\0'; k = base;
            (VOID)hs_append(key, sizeof(key), &k, ".rc");
            httpd_value[0] = '\0';
            {
                ULONG vk = 0;
                LONG  rc = j->rc;

                if (rc < 0L)
                {
                    (VOID)hs_append(httpd_value, sizeof(httpd_value), &vk, "-");
                    rc = -rc;
                }
                (VOID)hs_append_num(httpd_value, sizeof(httpd_value), &vk,
                                    (ULONG)rc);
            }
            (VOID)http_agent_kv(b, HTTPD_FILE_BUF, &u, key, httpd_value);
        }
        key[base] = '\0'; k = base;
        (VOID)hs_append(key, sizeof(key), &k, ".seconds");
        (VOID)http_agent_kv_num(b, HTTPD_FILE_BUF, &u, key, http_job_seconds(j));
        key[base] = '\0'; k = base;
        (VOID)hs_append(key, sizeof(key), &k, ".command");
        n = txt_local_to_utf8_str(http_path_get_codeset(),
                                  (const uint8_t *)j->cmd, hs_len(j->cmd),
                                  (uint8_t *)cmd8, sizeof(httpd_escape) - 1, NULL);
        cmd8[n] = '\0';
        (VOID)http_agent_kv(b, HTTPD_FILE_BUF, &u, key, cmd8);
    }

    httpd_agent_mem(c, 200, "text/plain; charset=utf-8", u);
}

static VOID httpd_agent_job(HttpConn *c)
{
    HttpJob *j;

    http_job_poll();
    j = http_job_find(c->agent_id);
    if (j == NULL || j->forget)
    {
        httpd_agent_fail(c, 404, "no such job");
        return;
    }

    if (c->method->id == HTTPD_M_DELETE)
    {
        ULONG used = 0;
        BOOL  running = (BOOL)(j->clock.state == HTTP_JOB_RUNNING);

        if (running)
            (VOID)http_job_break(j);
        else
            http_job_forget(j);

        httpd_page[0] = '\0';
        (VOID)http_agent_kv_num(httpd_page, sizeof(httpd_page), &used, "job",
                                j->id);
        (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "action",
                            running ? "break" : "removed");
        httpd_begin(c, 200);
        httpd_agent_text(c, 200, httpd_page);
        return;
    }

    httpd_job_answer(c, j);
}

/* ---------------------------------------------------------- /tasks, /signal */

typedef struct HttpdTaskRow
{
    struct Task *task;
    char         name[40];
    char         cmd[40];
    ULONG        stack;
    ULONG        used;
    LONG         cli;
    BYTE         pri;
    UBYTE        process;
    UBYTE        state;             /* 0 run, 1 ready, 2 wait           */
} HttpdTaskRow;

/* Everything copied, nothing allocated: the caller is in Forbid(). */
static VOID httpd_task_row(HttpdTaskRow *r, struct Task *t, UBYTE state)
{
    const char *nm = t->tc_Node.ln_Name;
    ULONG       i = 0;

    r->task  = t;
    r->state = state;
    r->pri   = t->tc_Node.ln_Pri;
    r->process = (UBYTE)(t->tc_Node.ln_Type == NT_PROCESS);
    r->stack = (ULONG)t->tc_SPUpper - (ULONG)t->tc_SPLower;
    r->used  = (state != 0 && t->tc_SPReg >= t->tc_SPLower &&
                t->tc_SPReg <= t->tc_SPUpper)
                   ? (ULONG)t->tc_SPUpper - (ULONG)t->tc_SPReg : 0UL;
    r->cli   = 0;
    r->cmd[0] = '\0';

    if (nm != NULL)
        for (; i + 1UL < sizeof(r->name) && nm[i] != '\0'; i++)
            r->name[i] = nm[i];
    r->name[i] = '\0';

    if (r->process && ((struct Process *)t)->pr_CLI != (BPTR)0)
    {
        struct CommandLineInterface *cli = (struct CommandLineInterface *)
            BADDR(((struct Process *)t)->pr_CLI);
        const UBYTE *b = (const UBYTE *)BADDR(cli->cli_CommandName);

        r->cli = ((struct Process *)t)->pr_TaskNum;
        if (cli->cli_Module != (BPTR)0 && b != NULL)
        {
            ULONG n = b[0];

            for (i = 0; i < n && i + 1UL < sizeof(r->cmd); i++)
                r->cmd[i] = (char)b[1 + i];
            r->cmd[i] = '\0';
        }
    }
}

static ULONG httpd_task_snap(HttpdTaskRow *rows, ULONG max)
{
    struct Node *n;
    ULONG        got = 0;
    UWORD        list;

    Forbid();
    httpd_task_row(&rows[got++], SysBase->ThisTask, 0);
    for (list = 0; list < 2; list++)
    {
        struct List *l = (list == 0) ? &SysBase->TaskReady : &SysBase->TaskWait;

        for (n = l->lh_Head; n->ln_Succ != NULL && got < max; n = n->ln_Succ)
            httpd_task_row(&rows[got++], (struct Task *)n, (UBYTE)(list + 1));
    }
    Permit();

    return got;
}

static VOID httpd_agent_tasks(HttpConn *c)
{
    static const char *const state[3] = { "run", "ready", "wait" };
    HttpdTaskRow *rows = (HttpdTaskRow *)ami_alloc(sizeof(*rows) * HTTPD_TASKS_MAX);
    char         *b = httpd_agent_buf(c);
    ULONG         u = 0;
    ULONG         n, i;

    if (rows == NULL || b == NULL)
    {
        ami_free(rows);
        httpd_agent_fail(c, 503, "no memory");
        return;
    }

    n = httpd_task_snap(rows, HTTPD_TASKS_MAX);
    b[0] = '\0';

    /* One line a task, its fields apart by tabs: a name can hold a space. */
    for (i = 0; i < n; i++)
    {
        HttpdTaskRow *r = &rows[i];
        char          line[200];
        ULONG         k = 0;
        ULONG         m;

        /* A tab or a line end inside a name would be a field or a task of
           its own. */
        for (m = 0; r->name[m] != '\0'; m++)
            if ((UBYTE)r->name[m] < 0x20)
                r->name[m] = '?';
        for (m = 0; r->cmd[m] != '\0'; m++)
            if ((UBYTE)r->cmd[m] < 0x20)
                r->cmd[m] = '?';

        line[0] = '\0';
        (VOID)hs_append(line, sizeof(line), &k, "task=");
        (VOID)hs_append_num(line, sizeof(line), &k, i + 1UL);
        (VOID)hs_append(line, sizeof(line), &k, "\tstate=");
        (VOID)hs_append(line, sizeof(line), &k, state[r->state]);
        (VOID)hs_append(line, sizeof(line), &k, "\ttype=");
        (VOID)hs_append(line, sizeof(line), &k, r->process ? "process" : "task");
        (VOID)hs_append(line, sizeof(line), &k, "\tpri=");
        if (r->pri < 0)
            (VOID)hs_append(line, sizeof(line), &k, "-");
        (VOID)hs_append_num(line, sizeof(line), &k,
                            (ULONG)((r->pri < 0) ? -r->pri : r->pri));
        (VOID)hs_append(line, sizeof(line), &k, "\tstack=");
        (VOID)hs_append_num(line, sizeof(line), &k, r->stack);
        (VOID)hs_append(line, sizeof(line), &k, "\tstack_used=");
        (VOID)hs_append_num(line, sizeof(line), &k, r->used);
        (VOID)hs_append(line, sizeof(line), &k, "\tcli=");
        (VOID)hs_append_num(line, sizeof(line), &k, (ULONG)r->cli);
        (VOID)hs_append(line, sizeof(line), &k, "\tcommand=");
        (VOID)hs_append(line, sizeof(line), &k, r->cmd);
        (VOID)hs_append(line, sizeof(line), &k, "\tname=");
        (VOID)hs_append(line, sizeof(line), &k, r->name);

        if (!hs_append(b, HTTPD_FILE_BUF, &u, line) ||
            !hs_append(b, HTTPD_FILE_BUF, &u, "\n"))
            break;
    }

    ami_free(rows);
    httpd_agent_mem(c, 200, "text/plain; charset=utf-8", u);
}

/* The part of a command name after its last ':' or '/'. */
static const char *httpd_base_name(const char *p)
{
    const char *b = p;

    for (; *p != '\0'; p++)
        if (*p == ':' || *p == '/')
            b = p + 1;

    return b;
}

#define HTTPD_SIGNAL_SHOW   8UL

static HttpdTaskRow httpd_match[HTTPD_SIGNAL_SHOW];
#define match httpd_match

/* Under Forbid(): whether `t` is the process asked for, by CLI number when
   `num` is one and otherwise by task name or command name, case ignored. */
static VOID httpd_signal_consider(struct Task *t, const char *want, LONG num,
                                  ULONG *hits)
{
    static HttpdTaskRow r;
    BOOL                hit;

    httpd_task_row(&r, t, 0);
    hit = (num >= 0) ? (BOOL)(r.cli == num && r.cli != 0)
                     : (BOOL)(hs_nicmp(r.name, want, sizeof(r.name)) == 0 ||
                              (r.cmd[0] != '\0' &&
                               hs_nicmp(httpd_base_name(r.cmd), want,
                                        sizeof(r.cmd)) == 0));
    if (!hit)
        return;
    if (*hits < HTTPD_SIGNAL_SHOW)
        httpd_match[*hits] = r;
    (*hits)++;
}

static VOID httpd_agent_signal(HttpConn *c)
{
    char         want[48];
    char         sig[12];
    struct Node *n;
    ULONG        hits = 0;
    ULONG        used = 0;
    LONG         num = -1;
    int          bit = 12;
    UWORD        list;
    ULONG        i;

    if (httpd_agent_param(c, "task", want, sizeof(want)) <= 0 || want[0] == '\0')
    {
        httpd_agent_fail(c, 400, "task= names a process or a CLI number");
        return;
    }

    sig[0] = '\0';
    if (httpd_agent_param(c, "sig", sig, sizeof(sig)) < 0 ||
        (bit = http_agent_signal_bit(sig)) < 0)
    {
        httpd_agent_fail(c, 400, "sig= is c, d, e or f");
        return;
    }

    for (i = 0; want[i] >= '0' && want[i] <= '9'; i++)
        num = ((num < 0) ? 0 : num) * 10 + (want[i] - '0');
    if (want[i] != '\0')
        num = -1;

    Forbid();
    httpd_signal_consider(SysBase->ThisTask, want, num, &hits);
    for (list = 0; list < 2; list++)
    {
        struct List *l = (list == 0) ? &SysBase->TaskReady
                                     : &SysBase->TaskWait;

        for (n = l->lh_Head; n->ln_Succ != NULL; n = n->ln_Succ)
            httpd_signal_consider((struct Task *)n, want, num, &hits);
    }

    /* Inside the same Forbid() as the search: the task cannot end between
       being found and being signalled. */
    if (hits == 1UL)
        Signal(match[0].task, 1UL << (ULONG)bit);
    Permit();

    httpd_page[0] = '\0';
    if (hits == 0UL)
    {
        httpd_agent_fail(c, 404, "no process has that name or CLI number");
        return;
    }

    if (hits > 1UL)
    {
        (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "error",
                            "more than one process has that name");
        for (i = 0; i < hits && i < HTTPD_SIGNAL_SHOW; i++)
        {
            char  line[96];
            ULONG k = 0;

            line[0] = '\0';
            (VOID)hs_append_num(line, sizeof(line), &k, (ULONG)match[i].cli);
            (VOID)hs_append(line, sizeof(line), &k, " ");
            (VOID)hs_append(line, sizeof(line), &k, match[i].name);
            if (match[i].cmd[0] != '\0')
            {
                (VOID)hs_append(line, sizeof(line), &k, " ");
                (VOID)hs_append(line, sizeof(line), &k, match[i].cmd);
            }
            (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "match",
                                line);
        }
        httpd_begin(c, 409);
        httpd_agent_text(c, 409, httpd_page);
        return;
    }

    sig[0] = (char)('c' + (bit - 12));
    sig[1] = '\0';
    (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "signal", sig);
    (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "task",
                        match[0].name);
    (VOID)http_agent_kv_num(httpd_page, sizeof(httpd_page), &used, "cli",
                            (ULONG)match[0].cli);
    if (match[0].cmd[0] != '\0')
        (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "command",
                            match[0].cmd);
    httpd_begin(c, 200);
    httpd_agent_text(c, 200, httpd_page);
}

/* ---------------------------------------------------------------- /reboot */

static VOID httpd_agent_reboot(HttpConn *c)
{
    char  failed[40];
    LONG  n = tool_reboot_flush(failed, sizeof(failed));
    ULONG used = 0;

    httpd_page[0] = '\0';
    if (n < 0L)
    {
        (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "error",
                            "a volume did not write its buffers out");
        (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "volume",
                            failed);
        httpd_begin(c, 409);
        httpd_agent_text(c, 409, httpd_page);
        return;
    }

    (VOID)http_agent_kv(httpd_page, sizeof(httpd_page), &used, "reboot",
                        "flushing");
    (VOID)http_agent_kv_num(httpd_page, sizeof(httpd_page), &used, "volumes",
                            (ULONG)n);
    httpd_log(c, "rebooting, as POST /reboot asked", 0, 0);

    /* The machine goes once this answer has left: see httpd_writable(). */
    c->head.keepalive = 0;
    c->agent_reboot   = 1;
    httpd_begin(c, 202);
    httpd_agent_text(c, 202, httpd_page);
}

/* ---------------------------------------------------------------- dispatch */

static VOID httpd_do_agent(HttpConn *c)
{
    int route = (c->agent == HTTP_AGENT_BAD_JOB) ? HTTP_AGENT_JOB : c->agent;

    if (c->method->id == HTTPD_M_OPTIONS)
    {
        char allow[96];

        httpd_begin(c, 200);
        if (http_agent_allow_list(route, allow, sizeof(allow)))
            httpd_header(c, "Allow", allow);
        httpd_header_num(c, "Content-Length", 0);
        httpd_finish_head(c);
        c->producer = PROD_NONE;
        return;
    }

    if (!http_agent_allows(route, c->method->name))
    {
        httpd_agent_fail(c, 405, "this endpoint does not take that method");
        return;
    }

    if (c->agent == HTTP_AGENT_BAD_JOB)
    {
        httpd_agent_fail(c, 404, "no such job");
        return;
    }

    if (c->areq->over)
    {
        httpd_agent_fail(c, 413, "the request body is longer than 1024 bytes");
        return;
    }

    switch (c->agent)
    {
        case HTTP_AGENT_API:      httpd_agent_api(c, FALSE);  break;
        case HTTP_AGENT_API_JSON: httpd_agent_api(c, TRUE);   break;
        case HTTP_AGENT_INFO:     httpd_agent_info(c);        break;
        case HTTP_AGENT_SCREEN:   httpd_agent_screen(c);      break;
        case HTTP_AGENT_INPUT:    httpd_agent_input(c);       break;
        case HTTP_AGENT_RUN:      httpd_agent_run(c);         break;
        case HTTP_AGENT_JOBS:     httpd_agent_jobs(c);        break;
        case HTTP_AGENT_JOB:      httpd_agent_job(c);         break;
        case HTTP_AGENT_TASKS:    httpd_agent_tasks(c);       break;
        case HTTP_AGENT_SIGNAL:   httpd_agent_signal(c);      break;
        case HTTP_AGENT_REBOOT:   httpd_agent_reboot(c);      break;
        default:
            httpd_agent_fail(c, 404, "no such endpoint");
            break;
    }
}

/* What httpd_close() and httpd_reset() undo. */
static VOID httpd_agent_release(HttpConn *c)
{
    httpd_png_release(c);

    if (c->job_held)
    {
        /* The output file is closed by the caller first: a held job is not
           forgotten, so its file is not deleted under an open handle. */
        http_job_release(c->job_id);
        c->job_held = 0;
    }

    ami_free(c->areq);
    c->areq       = NULL;
    c->agent      = 0;
    c->job_follow = 0;
    c->job_wait   = 0;
}

#undef match

static VOID httpd_dispatch(HttpConn *c)
{
    if (httpd_verbose && !httpd_trace)
        httpd_log(c, "%s %s", (LONG)c->method->name, (LONG)c->path.url);

    /* The endpoints at /api, on the rule the terminal below follows: no
       file, so no If: and no lock to evaluate.  A /run that waits logs its
       status when the job ends. */
    if (c->agent != 0)
    {
        httpd_do_agent(c);
        if (c->state != CONN_JOB)
            httpd_log_status(c);
        return;
    }

    /* The terminal, before anything WebDAV.  It is not a resource: no entity
       tag to compare and nothing to lock, so evaluating an If: first would
       answer 412 about a file this address does not have. */
    if (c->is_term)
    {
        httpd_do_terminal(c);
        httpd_log_status(c);
        return;
    }

    /* And the console, for the same reason: it names no file, so there is no
       entity tag to compare and nothing to lock. */
    if (c->is_console)
    {
        httpd_do_console(c);
        httpd_log_status(c);
        return;
    }

    if (c->is_files)
    {
        httpd_do_files(c);
        httpd_log_status(c);
        return;
    }

    /* RFC 4918 10.4.  The header is evaluated and not merely skimmed for
       tokens. */
    if (c->head.ifhdr[0] != '\0' && !http_if_eval(c->head.ifhdr, httpd_if_lookup, c))
    {
        httpd_error(c, 412, "the If header's condition did not hold");
        httpd_log_status(c);
        return;
    }

    if (!httpd_preconditions(c))
    {
        httpd_log_status(c);
        return;
    }

    /* /iperf is answered here rather than from the filesystem.  It either
       answers outright or takes the connection over as CONN_IPERF, which
       logs its own status when the measurement ends, as a walk does. */
    if (httpd_iperf_hook(c))
    {
        if (c->state != CONN_IPERF)
            httpd_log_status(c);
        return;
    }

    c->method->handle(c);

    /* A walk answers some passes of the loop later, and logs its own status
       when it does. */
    if (c->state != CONN_WALK)
        httpd_log_status(c);
}

/* http_chunk_feed() hands the decoded bytes here, and here is where they meet
   the method that asked for them. */
static VOID httpd_chunk_sink(void *ctx, const UBYTE *data, LONG len)
{
    HttpConn *c = (HttpConn *)ctx;

    if (c->method != NULL && c->method->sink != NULL)
        c->method->sink(c, data, len);
}

/* A chunked request body, decoded as it arrives.  Returns how much of `data`
   belonged to the body; anything after that is the next request.  A failed body
   has answered already and says so through HTTP_CHUNK_ERROR: stop reading. */
static LONG httpd_feed_chunked(HttpConn *c, const UBYTE *data, LONG len)
{
    LONG took = http_chunk_feed(&c->head.chunk, data, len, httpd_chunk_sink, c);

    if (c->head.chunk.state == HTTP_CHUNK_ERROR)
    {
        /* Nothing after a framing failure is known to be a request, so this
           answers and closes rather than resynchronising on the body's own
           bytes. */
        httpd_error(c, 400, "bad chunked body");
        c->head.keepalive = 0;
        return len;
    }

    if (c->method != NULL && (c->method->flags & HTTPD_F_UPLOAD) == 0 &&
        c->head.chunk.total > HTTPD_BODY_MAX)
    {
        httpd_error(c, 413, "request body too large");
        c->head.keepalive     = 0;
        c->head.chunk.state   = HTTP_CHUNK_ERROR;
        return len;
    }

    return took;
}

/* Feed the body to the method's sink.  A method with no sink throws the bytes
   away, but they are still read: a body left in the socket is the next request
   as far as the parser is concerned.  Returns how much was taken. */
static LONG httpd_consume_body(HttpConn *c, const UBYTE *data, LONG len)
{
    LONG take;

    if (len <= 0)
        return 0;

    if (c->head.chunk.state != HTTP_CHUNK_OFF)
        return httpd_feed_chunked(c, data, len);

    take = ((ULONG)len > c->head.body_left) ? (LONG)c->head.body_left : len;

    if (take <= 0)
        return 0;

    if (c->method != NULL && c->method->sink != NULL)
    {
        c->method->sink(c, data, take);
    }
    else if (httpd_trace && httpd_may_log())
    {
        char  text[200];
        ULONG n = 0;

        while (n + 1UL < sizeof(text) && (LONG)n < take)
        {
            UBYTE ch = data[n];

            text[n] = (ch >= 0x20 && ch < 0x7f) ? (char)ch : '.';
            n++;
        }
        text[n] = '\0';

        tool_printf("[%ld] body %s\n", (LONG)(c - httpd_conn), (LONG)text);
        (VOID)Flush(Output());
    }

    c->head.body_left -= (ULONG)take;

    return take;
}

static BOOL httpd_body_done(const HttpConn *c)
{
    if (c->head.chunk.state != HTTP_CHUNK_OFF)
        return (c->head.chunk.state == HTTP_CHUNK_DONE) ? TRUE : FALSE;

    return (c->head.body_left == 0UL) ? TRUE : FALSE;
}

/* A body that will never finish, because its framing did not hold.  It has been
   answered already, so what is left is to stop reading. */
static BOOL httpd_body_failed(const HttpConn *c)
{
    return (c->head.chunk.state == HTTP_CHUNK_ERROR) ? TRUE : FALSE;
}

/* A body still arriving, and whether it is arriving at all.  The no-progress
   timeout is answered by one byte, so this asks the other question, at what
   rate.  The grace period covers a client that pauses to think. */
#define HTTPD_BODY_RATE     32UL    /* bytes a second, averaged             */
#define HTTPD_BODY_GRACE    60UL    /* seconds before the average is asked  */

static BOOL httpd_body_rate_ok(const HttpConn *c, ULONG now)
{
    ULONG elapsed;

    if (c->state != CONN_BODY || c->body_start == 0UL || now < c->body_start)
        return TRUE;

    elapsed = now - c->body_start;

    if (elapsed <= HTTPD_BODY_GRACE)
        return TRUE;

    return (c->body_got >= (elapsed - HTTPD_BODY_GRACE) * HTTPD_BODY_RATE)
               ? TRUE : FALSE;
}

/* The head, out of the buffer, leaving whatever the client pipelined behind
   it, the start of the body, or of the next request. */
static VOID httpd_drop_head(HttpConn *c, ULONG headlen)
{
    ULONG left = c->in_len - headlen;
    ULONG i;

    for (i = 0; i < left; i++)
        c->in[i] = c->in[headlen + i];

    c->in_len = left;
}

/* A request refused before its body was read.  A body left in the socket is the
   next request as far as the parser is concerned, so one this server can bound
   is read away and the connection survives; one it cannot bound closes. */
static VOID httpd_refuse_drain(HttpConn *c)
{
    ULONG i;

    if (!c->head.keepalive || !c->framed || c->head.expect ||
        c->head.chunk.state != HTTP_CHUNK_OFF || c->head.body_left > HTTPD_BODY_MAX)
    {
        c->head.keepalive = 0;
        c->in_len    = 0;
        c->state     = CONN_SEND;
        return;
    }

    /* Whatever of the body already arrived is drained here rather than in the
       loop, so a body that fitted the head's buffer needs no drain at all. */
    if (c->head.body_left > 0UL)
    {
        ULONG take = (c->in_len < c->head.body_left) ? c->in_len : c->head.body_left;

        c->head.body_left -= take;

        for (i = 0; i + take < c->in_len; i++)
            c->in[i] = c->in[i + take];

        c->in_len -= take;
    }

    c->drain = (c->head.body_left > 0UL) ? 1 : 0;
    c->state = CONN_SEND;
}

/* The same, for a refusal made while the head is still in the buffer. */
static VOID httpd_refuse_body(HttpConn *c, ULONG headlen)
{
    httpd_drop_head(c, headlen);
    httpd_refuse_drain(c);
}

/* Anything the client pipelined after the head is the start of the body, or
   of the next request.  Either way it is already here and must not be lost. */
static VOID httpd_after_head(HttpConn *c, ULONG headlen)
{
    ULONG i;
    ULONG left;

    httpd_drop_head(c, headlen);
    left = c->in_len;

    /* An endpoint takes the methods its rows name.  Anything else is
       answered now, the way the applications' write verbs are below. */
    if (c->agent != 0 && c->method->id != HTTPD_M_OPTIONS &&
        !http_agent_allows((c->agent == HTTP_AGENT_BAD_JOB) ? HTTP_AGENT_JOB
                                                            : c->agent,
                           c->method->name))
    {
        httpd_dispatch(c);
        httpd_refuse_drain(c);
        return;
    }

    /* Application addresses are not DAV files. Refuse their write verbs
       before a method's begin() tries to open the empty filesystem path. */
    if ((c->is_term || c->is_console || c->is_files) &&
        c->method->id != HTTPD_M_GET && c->method->id != HTTPD_M_HEAD)
    {
        httpd_dispatch(c);
        httpd_refuse_drain(c);
        return;
    }

    /* Nothing reaches the sink until the method has said it can take it, so
       a PUT that cannot be started is refused before the client sends the
       file. */
    if (c->method->begin != NULL && !c->method->begin(c))
    {
        /* What the client is about to send belongs to a request that will
           not be read.  A small body is read away instead and the client
           keeps its socket. */
        httpd_refuse_drain(c);
        httpd_log_status(c);
        return;
    }

    if (left > 0UL && !httpd_body_done(c))
    {
        LONG took = httpd_consume_body(c, c->in, (LONG)left);

        if (took > 0)
        {
            for (i = 0; i + (ULONG)took < c->in_len; i++)
                c->in[i] = c->in[i + (ULONG)took];

            c->in_len -= (ULONG)took;
        }
    }

    /* The framing failed inside what had already arrived.  It is answered, and
       what is in the buffer behind it is not a request. */
    if (httpd_body_failed(c))
    {
        c->in_len = 0;
        c->state  = CONN_SEND;
        httpd_log_status(c);
        return;
    }

    if (!httpd_body_done(c))
    {
        /* The clock the arrival rate is measured against starts here and not
           when the connection opened, because what came before was the head. */
        c->body_start = httpd_now();
        c->body_got   = 0;

        if (c->head.expect)
        {
            /* The client is waiting for this before it sends anything.
               It goes out through the ordinary write path, because a
               blocking write is the one thing this loop must not do. */
            static const char go[] = "HTTP/1.1 100 Continue\r\n\r\n";

            hs_copy((char *)c->out, sizeof(c->out), go);
            c->out_len  = hs_len(go);
            c->out_sent = 0;
            c->head.expect   = 0;
            c->state    = CONN_CONTINUE;
        }
        else
        {
            c->state = CONN_BODY;
        }

        return;
    }

    c->state = CONN_SEND;
    httpd_dispatch(c);
}

/* One readable connection.  FALSE when it is finished with. */
static BOOL httpd_readable(HttpConn *c)
{
    LONG got;

    /* The body of a request that was refused, on its way to nowhere.  The read
       is clamped to what is left of it, so nothing past the body is taken out
       of the socket and the next request is parsed normally. */
    if (c->state == CONN_DRAIN)
    {
        UBYTE scratch[512];
        LONG  want = (LONG)sizeof(scratch);

        if ((ULONG)want > c->head.body_left)
            want = (LONG)c->head.body_left;

        got = tool_sock_recv(httpd_sb, c->sock, scratch, want);

        if (got == 0)
            return FALSE;

        if (got < 0)
        {
            LONG err = tool_sock_errno(httpd_sb);

            return (err == TOOL_EWOULDBLOCK || err == TOOL_EINTR) ? TRUE : FALSE;
        }

        c->head.body_left -= (ULONG)got;
        c->progress   = httpd_now();

        if (c->head.body_left == 0UL)
            httpd_reset(c);

        return TRUE;
    }

    if (c->state == CONN_BODY)
    {
        LONG  want = (LONG)sizeof(httpd_body_buf);
        LONG  took;

        /* A counted body reads at most what is left of it, so recv() never
           crosses into the next request and there is no leftover to keep.
           A chunked body has no count -- the framing says where it ends --
           so it may read past the terminating chunk; bound that read to what
           c->in can still hold, because the tail past the body is the next
           request and it is stashed there. */
        if (c->head.chunk.state == HTTP_CHUNK_OFF)
        {
            if ((ULONG)want > c->head.body_left)
                want = (LONG)c->head.body_left;
        }
        else
        {
            LONG room = (LONG)sizeof(c->in) - (LONG)c->in_len;

            if (want > room)
                want = room;
        }

        got = tool_sock_recv(httpd_sb, c->sock, httpd_body_buf, want);

        if (got == 0)
            return FALSE;

        if (got < 0)
        {
            LONG err = tool_sock_errno(httpd_sb);

            return (err == TOOL_EWOULDBLOCK || err == TOOL_EINTR) ? TRUE : FALSE;
        }

        took = httpd_consume_body(c, httpd_body_buf, got);
        c->progress  = httpd_now();
        c->body_got += (ULONG)got;

        if (httpd_body_failed(c))
        {
            c->in_len = 0;
            c->state  = CONN_SEND;
            httpd_log_status(c);
            return TRUE;
        }

        /* Anything past the end of the body is the next request, and it has
           already been taken out of the socket. */
        while (took < got && c->in_len < sizeof(c->in))
            c->in[c->in_len++] = httpd_body_buf[took++];

        if (httpd_body_done(c))
        {
            c->state = CONN_SEND;
            httpd_dispatch(c);
        }

        return TRUE;
    }

    if (c->in_len >= sizeof(c->in))
    {
        httpd_error(c, 431, "request head too large");
        return TRUE;
    }

    got = tool_sock_recv(httpd_sb, c->sock, &c->in[c->in_len],
                         (LONG)(sizeof(c->in) - c->in_len));

    if (got == 0)
        return FALSE;                   /* the client hung up: normal      */

    if (got < 0)
    {
        LONG err = tool_sock_errno(httpd_sb);

        return (err == TOOL_EWOULDBLOCK || err == TOOL_EINTR) ? TRUE : FALSE;
    }

    c->in_len   += (ULONG)got;
    c->progress  = httpd_now();

    /* The end of the head, found from the bytes in the buffer.  Bare LF is
       accepted as well as CRLF: something always sends it. */
    {
        ULONG i;

        for (i = 0; i + 1UL < c->in_len; i++)
        {
            ULONG headlen = 0;

            if (c->in[i] == '\n' && c->in[i + 1] == '\n')
                headlen = i + 2UL;
            else if (i + 3UL < c->in_len &&
                     c->in[i] == '\r' && c->in[i + 1] == '\n' &&
                     c->in[i + 2] == '\r' && c->in[i + 3] == '\n')
                headlen = i + 4UL;

            if (headlen == 0UL)
                continue;

            c->requests++;

            if (httpd_trace)
                httpd_trace_head(c, c->in, headlen);

            if (!httpd_parse(c, headlen))
            {
                /* Answered already.  What the client sent as this request's
                   body must not be left in the socket for the parser to read as
                   the next one. */
                httpd_log_status(c);
                httpd_refuse_body(c, headlen);
                return TRUE;
            }

            httpd_after_head(c, headlen);
            return TRUE;
        }
    }

    if (c->in_len >= sizeof(c->in))
    {
        httpd_error(c, 431, "request head too large");
        c->in_len = 0;
    }

    return TRUE;
}

/* One writable connection.  FALSE when it is finished with. */
static BOOL httpd_writable(HttpConn *c)
{
    for (;;)
    {
        LONG sent;

        if (c->out_sent < c->out_len)
        {
            LONG   want = (LONG)(c->out_len - c->out_sent);
            UBYTE *from = c->out_in_fbuf ? c->fbuf : c->out;

            sent = tool_sock_send(httpd_sb, c->sock, &from[c->out_sent],
                                  want);

            /* What send() says it took, totalled per answer.  One line
               under TRACE, and the only way to tell this program's
               mistakes from the library's. */
            if (sent > 0)
                c->wrote += (ULONG)sent;

            if (sent < 0)
            {
                LONG err = tool_sock_errno(httpd_sb);

                return (err == TOOL_EWOULDBLOCK || err == TOOL_EINTR)
                           ? TRUE : FALSE;
            }

            c->out_sent += (ULONG)sent;
            c->progress  = httpd_now();

            if (c->out_sent < c->out_len)
                return TRUE;            /* the socket is full for now      */
        }

        /* The interim 100 has gone out, so the client will send the body now
           and this connection goes back to reading. */
        if (c->state == CONN_CONTINUE)
        {
            c->state    = CONN_BODY;
            c->out_len  = 0;
            c->out_sent = 0;
            return TRUE;
        }

        if (c->producer != PROD_NONE && !c->head_only)
        {
            if (httpd_produce(c))
                continue;

            /* A streamed job with nothing new: wait for it, not the socket. */
            if (c->job_wait)
            {
                c->job_wait = 0;
                c->state    = CONN_JOB;
                c->out_len  = 0;
                c->out_sent = 0;
                return TRUE;
            }
        }

        /* Nothing left to say.  The counter is reported here, before the
           two paths part. */
        if (httpd_trace)
            httpd_log(c, "sent %lu bytes",
                      (LONG)c->wrote, 0);

        /* POST /reboot: the answer has gone, so the connection is closed
           for its FIN to follow it and the machine restarts, after the same
           flush the answer reported. */
        if (c->agent_reboot)
        {
            httpd_close(c);
            tool_reboot();
            return FALSE;
        }

        /* The console's 101 has gone.  The session starts here because
           what is in out[] until this moment is the handshake, and the
           first thing the session does is queue a word. */
        if (c->fb_owner && c->state == CONN_SEND)
        {
            ULONG first = c->in_len;

            c->in_len   = 0;
            c->out_len  = 0;
            c->out_sent = 0;

            if (!http_fb_start(httpd_sb, c->sock, c->in, first, httpd_now()))
            {
                /* The refusal, to the browser and to the log.  The 101 has
                   gone, so a bare FIN reads to a browser as the server
                   closing with no reason.  Best effort: out[] is empty. */
                unsigned long n =
                    http_ws_close_frame(c->out, sizeof(c->out),
                                        HTTP_WS_CLOSE_GOING, http_fb_fault());

                if (n > 0UL)
                    (VOID)tool_sock_send(httpd_sb, c->sock, c->out, (LONG)n);

                httpd_log(c, "console did not start: %s",
                          (LONG)http_fb_fault(), 0);
                return FALSE;
            }

            {
                UWORD width, height, depth;

                if (http_fb_session_geometry(&width, &height, &depth))
                    httpd_log_console_start(c, width, height, depth);
            }

            c->state = CONN_FB;
            return TRUE;
        }

        /* The terminal's 101 has gone.  From here the socket carries
           frames, and the bytes the client pipelined behind the head are
           the first of them. */
        if (c->ws_owner && c->state == CONN_SEND)
        {
            c->state = CONN_WS;
            (VOID)http_term_select(c->ws_slot);

            /* out[] is handed over: from here httpterm.c frames into it,
               and nothing in this file writes to it again until the
               connection is reset. */
            http_term_sock_begin(&c->ws, httpd_sb, c->sock,
                                 c->out, sizeof(c->out),
                                 c->in, c->in_len, httpd_now());
            c->in_len   = 0;
            c->out_len  = 0;
            c->out_sent = 0;

            return TRUE;
        }

        if (!c->head.keepalive)
            return FALSE;

        /* The answer has gone and the refused body has not.  Reading it away is
           what keeps this connection usable, so it happens before the reset
           that would forget how much of it there is. */
        if (c->drain)
        {
            c->state    = CONN_DRAIN;
            c->out_len  = 0;
            c->out_sent = 0;
            return TRUE;
        }

        {
            ULONG pipelined = c->in_len;

            httpd_reset(c);

            /* A request that was already in the buffer behind the last one is
               parsed on the next pass rather than here, so one client cannot
               hold the loop by pipelining. */
            c->in_len = pipelined;
        }

        return TRUE;
    }
}

/* ------------------------------------------------------------------ main --- */

/* `v4_next`: the caller tries the IPv4 wildcard after a refused family, so
   that refusal is not reported. */
static LONG httpd_listen(const ToolAddr *bindaddr, UWORD port, BOOL v4_next)
{
    ToolSockAddrAny sa;
    LONG            lsock;
    LONG            one = 1;
    LONG            err;

    lsock = tool_sock_socket(httpd_sb, (LONG)bindaddr->ta_Family,
                             TOOL_SOCK_STREAM, 0);
    if (lsock < 0)
    {
        err = tool_sock_errno(httpd_sb);
        if (!v4_next || err != TOOL_EAFNOSUPPORT)
            tool_error("no socket: %s", (LONG)tool_sock_errstr(err));
        return -1;
    }

    /* Without it, a server restarted after serving anything meets its own last
       connection's TIME-WAIT and cannot bind for two minutes, which on a
       machine being tested is every run. */
    (VOID)tool_sock_setsockopt(httpd_sb, lsock, TOOL_SOL_SOCKET,
                               TOOL_SO_REUSEADDR, &one, (LONG)sizeof(one));

    (VOID)tool_sock_addr(&sa, bindaddr, port);

    if (tool_sock_bind(httpd_sb, lsock, &sa) != 0 ||
        tool_sock_listen(httpd_sb, lsock, HTTPD_BACKLOG) != 0)
    {
        err = tool_sock_errno(httpd_sb);
        if (!v4_next || err != TOOL_EAFNOSUPPORT)
            tool_error("cannot listen on port %ld: %s", (LONG)port,
                       (LONG)tool_sock_errstr(err));
        (VOID)tool_sock_close(httpd_sb, lsock);
        return -1;
    }

    return lsock;
}

static VOID httpd_accept(LONG lsock)
{
    ToolSockAddrAny from;
    ULONG i;
    LONG  sock;
    LONG  nonblock = 1;

    for (i = 0; i < httpd_conns; i++)
    {
        if (httpd_conn[i].state == CONN_FREE)
            break;
    }

    if (i >= httpd_conns)
        return;                         /* the caller does not offer then  */

    sock = tool_sock_accept(httpd_sb, lsock, &from);
    if (sock < 0)
        return;

    /* Every socket here is non-blocking.  A blocking send() to a client that
       has stopped reading would stop the whole server. */
    if (tool_sock_ioctl(httpd_sb, sock, TOOL_FIONBIO, &nonblock) != 0)
    {
        /* Every send and receive below relies on this.  Keeping a socket when
           the conversion failed lets one client block the single event-loop
           task and therefore every other connection. */
        if (httpd_verbose || httpd_trace)
            tool_error("cannot make an accepted connection non-blocking: %s",
                       (LONG)tool_sock_errstr(tool_sock_errno(httpd_sb)));
        (VOID)tool_sock_close(httpd_sb, sock);
        return;
    }

    httpd_conn[i].sock      = sock;
    httpd_conn[i].file      = (BPTR)0;
    httpd_conn[i].dirlock   = (BPTR)0;
    httpd_conn[i].put       = (BPTR)0;
    httpd_conn[i].put_temp[0] = '\0';
    httpd_conn[i].walk      = WALK_NONE;
    httpd_conn[i].walk_lock = (BPTR)0;
    httpd_conn[i].head.keepalive = 0;
    httpd_conn[i].progress  = httpd_now();
    httpd_conn[i].requests  = 0;

    /* The same reset a kept-alive connection gets between requests, so there
       is one place where a per-request field's starting value is decided. */
    httpd_reset(&httpd_conn[i]);
    httpd_conn[i].in_len = 0;

    tool_sock_addr_text(httpd_sb, &from, httpd_conn[i].peer,
                        sizeof(httpd_conn[i].peer));

    if (httpd_verbose || httpd_trace)
        httpd_log(&httpd_conn[i], "connected from %s", (LONG)httpd_conn[i].peer,
                  0);
}

/*
 * Why the server stopped, written where it can be read afterwards.  The server
 * is started from S:User-Startup with its output on NIL:, so a tool_error()
 * on the way out went nowhere, and "httpd was gone in the morning" had no
 * cause to look at.  One line per exit, appended to AmiNetXDuo:httpd.log (the
 * drawer the installer assigns wherever the user put it), with the Amiga
 * clock.  A manual launch without that assign falls back to the traditional
 * SYS:AmiNetXDuo drawer.  A machine without either gets no note and no
 * requester.  Read it with Type.
 */
#define HTTPD_EXIT_DRAWER          "AmiNetXDuo:"
#define HTTPD_EXIT_LOG             "AmiNetXDuo:httpd.log"
#define HTTPD_EXIT_FALLBACK_DRAWER "SYS:AmiNetXDuo"
#define HTTPD_EXIT_FALLBACK_LOG    "SYS:AmiNetXDuo/httpd.log"

static BPTR httpd_open_exit_log(VOID)
{
    struct Process *me = (struct Process *)FindTask(NULL);
    APTR            saved = NULL;
    BPTR            drawer;
    BPTR            fh = 0;

    /* Looking up an absent assign must not put a volume requester on an
       unattended server's screen. */
    if (me != NULL && me->pr_Task.tc_Node.ln_Type == NT_PROCESS)
    {
        saved = me->pr_WindowPtr;
        me->pr_WindowPtr = (APTR)-1L;
    }

    drawer = Lock((CONST_STRPTR)HTTPD_EXIT_DRAWER, ACCESS_READ);
    if (drawer != 0)
    {
        UnLock(drawer);
        fh = Open((CONST_STRPTR)HTTPD_EXIT_LOG, MODE_READWRITE);
    }
    else
    {
        drawer = Lock((CONST_STRPTR)HTTPD_EXIT_FALLBACK_DRAWER, ACCESS_READ);
        if (drawer != 0)
        {
            UnLock(drawer);
            fh = Open((CONST_STRPTR)HTTPD_EXIT_FALLBACK_LOG, MODE_READWRITE);
        }
    }

    if (me != NULL && me->pr_Task.tc_Node.ln_Type == NT_PROCESS)
        me->pr_WindowPtr = saved;

    return fh;
}

static VOID httpd_note_exit(const char *why, const char *detail)
{
    struct DateStamp ds;
    BPTR             fh;
    char             line[160];
    ULONG            n = 0;
    ULONG            v;
    const char      *p;

    fh = httpd_open_exit_log();
    if (fh == 0)
        return;
    (VOID)Seek(fh, 0, OFFSET_END);

    (VOID)DateStamp(&ds);
    /* day minute:second since the Amiga epoch, digits only: no printf here */
    for (v = 1000000UL; v != 0; v /= 10)
        if ((ULONG)ds.ds_Days >= v || v == 1)
            line[n++] = (char)('0' + ((ULONG)ds.ds_Days / v) % 10);
    line[n++] = ' ';
    v = (ULONG)ds.ds_Minute / 60;
    line[n++] = (char)('0' + v / 10); line[n++] = (char)('0' + v % 10);
    line[n++] = ':';
    v = (ULONG)ds.ds_Minute % 60;
    line[n++] = (char)('0' + v / 10); line[n++] = (char)('0' + v % 10);
    line[n++] = ':';
    v = (ULONG)ds.ds_Tick / 50;
    line[n++] = (char)('0' + v / 10); line[n++] = (char)('0' + v % 10);
    line[n++] = ' ';
    for (p = "httpd stopped: "; *p != '\0' && n < sizeof(line) - 2; p++)
        line[n++] = *p;
    for (p = why; *p != '\0' && n < sizeof(line) - 2; p++)
        line[n++] = *p;
    if (detail != NULL && detail[0] != '\0')
    {
        for (p = " ("; *p != '\0' && n < sizeof(line) - 2; p++)
            line[n++] = *p;
        for (p = detail; *p != '\0' && n < sizeof(line) - 2; p++)
            line[n++] = *p;
        if (n < sizeof(line) - 2)
            line[n++] = ')';
    }
    line[n++] = '\n';
    (VOID)Write(fh, line, (LONG)n);
    (VOID)Close(fh);
}

static VOID httpd_serve(LONG lsock)
{
    ULONG select_failures = 0;

    for (;;)
    {
        ToolFdSet   readfds;
        ToolFdSet   writefds;
        ToolTimeval tv;
        LONG        nfds = lsock + 1;
        LONG        ready;
        ULONG       i;
        ULONG       live = 0;
        ULONG       walking = 0;
        ULONG       fb_now = 0;     /* the console can produce right away */
        ULONG       fb_micros = (ULONG)HTTPD_TICK_MICROS;   /* the console's ask */
        ULONG       now;
        ULONG       sigs;

        if (tool_break())
        {
            tool_fault(ERROR_BREAK);
            httpd_note_exit("Ctrl-C or Break", NULL);
            return;
        }

        /* Answer whatever the Shell asked for since the last pass, so the
           frames built below carry what it printed rather than what it had
           printed a pass ago. */
        http_term_service_all();
        httpd_term_expire(httpd_now());
        http_job_poll();

        tool_fd_zero(&readfds);
        tool_fd_zero(&writefds);

        for (i = 0; i < httpd_conns; i++)
        {
            HttpConn *c = &httpd_conn[i];

            if (c->state == CONN_FREE)
                continue;

            live++;

            /* A walking connection wants neither half of the socket: it is busy
               with the filesystem, and the answer is not built until the walk
               ends. */
            if (c->state == CONN_WALK || c->state == CONN_IPERF)
            {
                walking++;
            }
            else if (c->state == CONN_JOB)
            {
                /* Neither half: it waits for its command, which signals
                   CTRL_E when it ends, and the tick covers its timeout. */
            }
            else if (c->state == CONN_FB)
            {
                /* Both halves.  The wait is the console's own: the short one
                   while it has a frame or a pass in hand (a 250 ms tick would
                   cap it at four frames a second), otherwise until its next
                   pass or pointer look is due -- a still screen's passes are
                   half a second apart and ticking every 2 ms between them
                   was 8.6% of an A1200 + PiStorm32 (Emu68) for nothing. */
                ULONG fbwait = http_fb_wait_micros();

                /* A band or a word it can produce now is polled for, not
                   slept for.  The 2 ms of a walk is a whole 20 ms tick by the
                   time WaitSelect() has rounded it, and a screen pass is up
                   to ten bands: measured on an A1200 + PiStorm32 (Emu68), 86%
                   of a full-screen change's wall time was those waits.  The
                   share of the machine is still the console's to keep, and it
                   does, by the idle it owes after every pass. */
                if (fbwait == 0UL && http_fb_ready())
                    fb_now++;
                else if (fbwait == 0UL)
                    walking++;
                else if (fbwait < fb_micros)
                    fb_micros = fbwait;

                tool_fd_add(&readfds, c->sock);

                if (http_fb_wants_write())
                    tool_fd_add(&writefds, c->sock);
            }
            else if (c->state == CONN_WS)
            {
                /* The one state that wants both halves: a terminal reads
                   and writes at once. */
                (VOID)http_term_select(c->ws_slot);
                if (http_term_sock_wants_read(&c->ws))
                    tool_fd_add(&readfds, c->sock);

                if (http_term_sock_wants_write(&c->ws))
                    tool_fd_add(&writefds, c->sock);
            }
            else if (c->state == CONN_REQUEST || c->state == CONN_BODY ||
                     c->state == CONN_DRAIN)
            {
                tool_fd_add(&readfds, c->sock);
            }
            else
            {
                tool_fd_add(&writefds, c->sock);
            }

            if (c->sock + 1 > nfds)
                nfds = c->sock + 1;
        }

        /* The listener is offered only when there is somewhere to put the
           caller.  Leaving it in the set with every slot busy would make
           WaitSelect() return immediately and for ever. */
        if (live < httpd_conns)
            tool_fd_add(&readfds, lsock);

        tv.tv_secs  = 0;
        /* A pending walk shortens the wait rather than removing it.  A
           zero timeout is a poll, which WaitSelect() answers without ever
           reaching Wait(), so the loop would never yield. */
        tv.tv_micro = (walking > 0UL) ? HTTPD_WALK_MICROS
                    : (fb_now > 0UL) ? 0UL
                    : (fb_micros < (ULONG)HTTPD_TICK_MICROS) ? fb_micros
                    : HTTPD_TICK_MICROS;

        /* The terminal's pipe is a MsgPort and WaitSelect() knows nothing
           about DOS handles, so its signal goes into the same wait.
           CTRL_C is not here: WaitSelect() would consume tool_break()'s. */
        sigs = http_term_sigmask() | http_fb_sigmask() | SIGBREAKF_CTRL_E;

        ready = tool_sock_select_sigs(httpd_sb, nfds, &readfds, &writefds, &tv,
                                      &sigs);

        if (ready < 0)
        {
            LONG err = tool_sock_errno(httpd_sb);

            if (err == TOOL_EINTR)
                continue;

            /*
             * Not an exit on the first refusal.  A wait can fail for a
             * socket the stack has taken back under a connection (a link
             * that went away, a shutdown and restart of the interface);
             * the connections are dropped so the next wait is over the
             * listener alone, and only a wait that keeps failing with
             * nothing left to drop ends the server -- with the reason in
             * the log, which the old immediate return never left.
             */
            select_failures++;
            if (select_failures <= 8)
            {
                for (i = 0; i < httpd_conns; i++)
                {
                    if (httpd_conn[i].state != CONN_FREE)
                        httpd_close(&httpd_conn[i]);
                }
                Delay(25);
                continue;
            }

            tool_error("cannot wait for a connection: %s",
                       (LONG)tool_sock_errstr(err));
            httpd_note_exit("connection wait failed",
                            tool_sock_errstr(err));
            return;
        }
        select_failures = 0;

        now = httpd_now();

        /* Again after the wait: the signal above is what woke the loop, and it
           says a packet is on the port now. */
        http_term_service_all();

        /* And a job that ended: its runner's CTRL_E may be what woke the
           loop, and the connection waiting on it is answered this pass,
           not a tick later. */
        http_job_poll();

        /* And whatever the log could not say while a button was down. */
        httpd_log_resume();

        if (ready > 0 && live < httpd_conns && tool_fd_isset(&readfds, lsock))
            httpd_accept(lsock);

        for (i = 0; i < httpd_conns; i++)
        {
            HttpConn *c = &httpd_conn[i];
            BOOL      keep = TRUE;

            if (c->state == CONN_FREE)
                continue;

            if (c->state == CONN_WALK)
            {
                httpd_walk_slice(c);
                continue;
            }

            if (c->state == CONN_IPERF)
            {
                httpd_iperf_slice(c);
                continue;
            }

            if (c->state == CONN_JOB)
            {
                httpd_job_wait(c);
                continue;
            }

            if (c->state == CONN_FB)
            {
                /* Read, then produce, then write.  Reading first is what
                   lets a `refresh` get through while a frame is going out. */
                if (ready > 0 && tool_fd_isset(&readfds, c->sock))
                    keep = http_fb_read(now);

                if (keep)
                    keep = http_fb_slice(now);

                if (keep)
                    keep = http_fb_write(now);

                if (keep)
                    keep = http_fb_idle(now, httpd_ws_idle);

                if (!keep)
                {
                    /* Whatever the log level, when this end is the one
                       that ended it: fb_close_code is set by nothing but a
                       close this server sent, so fb_fault() is the record. */
                    if (http_fb_why() != 0)
                        httpd_log(c, "console ended: %s",
                                  (LONG)http_fb_fault(), 0);

                    if (httpd_verbose || httpd_trace)
                    {
                        ULONG frames = 0, bytes = 0, gt = 0, et = 0;

                        http_fb_stats(&frames, &bytes, &gt, &et);
                        if (http_fb_why() == 0)
                            httpd_log(c, "console ended: %s",
                                      (LONG)http_ws_close_reason(
                                          http_fb_why()), 0);
                        httpd_log(c, "console sent %lu frames, %lu bytes",
                                  (LONG)frames, (LONG)bytes);
                        httpd_log(c, "console spent %lu ticks grabbing and "
                                     "%lu encoding", (LONG)gt, (LONG)et);
                    }
                    httpd_close(c);
                }

                continue;
            }

            if (c->state == CONN_WS)
            {
                /* Both halves, in that order.  Reading first is what lets
                   a Ctrl-C typed while a command is printing get through. */
                (VOID)http_term_select(c->ws_slot);
                if (ready > 0 && tool_fd_isset(&readfds, c->sock))
                    keep = http_term_sock_read(&c->ws, now);

                if (keep)
                    keep = http_term_sock_write(&c->ws, now);

                if (keep)
                    keep = http_term_sock_idle(&c->ws, now, httpd_ws_idle);

                if (!keep)
                {
                    if (httpd_verbose || httpd_trace)
                        httpd_log(c, "terminal ended: %s, Shell rc %ld",
                                  (LONG)http_ws_close_reason(c->ws.why),
                                  http_term_rc());
                    if ((httpd_verbose || httpd_trace) &&
                        http_term_err() != 0)
                        httpd_log(c, "terminal: IoErr was %ld",
                                  http_term_err(), 0);
                    httpd_close(c);
                }


                continue;
            }

            if (ready > 0 && tool_fd_isset(&readfds, c->sock))
                keep = httpd_readable(c);

            if (keep && (c->state == CONN_SEND || c->state == CONN_CONTINUE) &&
                ready > 0 && tool_fd_isset(&writefds, c->sock))
                keep = httpd_writable(c);

            if (!keep)
            {
                if (httpd_verbose || httpd_trace)
                    httpd_log(c, "closed after %lu request(s)",
                              (LONG)c->requests, 0);
                httpd_close(c);
                continue;
            }

            /* A connection that has made no progress for TIMEOUT seconds
               is dropped.  `now` going backwards is midnight, not an
               expiry. */
            if (httpd_timeout > 0UL && now >= c->progress &&
                now - c->progress >= httpd_timeout)
            {
                if (httpd_verbose || httpd_trace)
                    httpd_log(c, "closed: idle %lu s",
                              (LONG)httpd_timeout, 0);
                httpd_close(c);
            }
            else if (now < c->progress)
            {
                c->progress = now;
            }
            else if (!httpd_body_rate_ok(c, now))
            {
                if (httpd_verbose || httpd_trace)
                    httpd_log(c, "closed: body slower than %lu bytes/s",
                              (LONG)HTTPD_BODY_RATE, 0);
                httpd_close(c);
            }
        }
    }
}

/* Resolve one optional browser application's page before the listener opens.
   The page is deliberately not held open: serving it uses the ordinary file
   producer and notices replacement between requests. */
static BOOL httpd_find_app_page(const char *named,
                                const char *const *places, ULONG place_count,
                                const char *option,
                                const char *what,
                                char *plain, ULONG plain_len,
                                char *gz, ULONG gz_len)
{
    BPTR  page = (BPTR)0;
    ULONG i;

    if (named != NULL)
    {
        page = Open((CONST_STRPTR)named, MODE_OLDFILE);
        if (page == (BPTR)0)
        {
            tool_error("no \"%s\" for the %s page",
                       (LONG)named, (LONG)what);
            tool_fault(IoErr());
            return FALSE;
        }
    }
    else
    {
        /* The built-in places start with an assign that need not exist:
           no "Please insert volume AmiNetXDuo" on an unattended server. */
        struct Process *me = (struct Process *)FindTask(NULL);
        APTR            saved = me->pr_WindowPtr;

        me->pr_WindowPtr = (APTR)-1L;
        for (i = 0; i < place_count; i++)
        {
            page = Open((CONST_STRPTR)places[i], MODE_OLDFILE);
            if (page != (BPTR)0)
            {
                named = places[i];
                break;
            }
        }
        me->pr_WindowPtr = saved;

        if (named == NULL)
        {
            static char where[320];
            ULONG       used = 0;
            BOOL        ok = TRUE;

            where[0] = '\0';
            for (i = 0; i < place_count; i++)
            {
                ok = ok && hs_append(where, sizeof(where), &used, "\n    ");
                ok = ok && hs_append(where, sizeof(where), &used, places[i]);
            }
            if (!ok)
                where[0] = '\0';

            tool_error("%s: no %s page in:%s",
                       (LONG)option, (LONG)what, (LONG)where);
            return FALSE;
        }
    }

    (VOID)Close(page);
    hs_copy(plain, plain_len, named);

    {
        ULONG used = 0;
        BOOL  fits;

        gz[0] = '\0';
        fits = hs_append(gz, gz_len, &used, plain);
        fits = fits && hs_append(gz, gz_len, &used, ".gz");
        if (!fits)
            gz[0] = '\0';
    }

    return TRUE;
}

int main(int argc, char **argv)
{
    LONG            args[ARG_COUNT];
    struct RDArgs  *rda;
    ToolAddr        address;
    UWORD           port = 80;
    LONG            lsock;
    ULONG           i;
    BOOL            wildcard6;
    char            dotted[TOOL_ADDR_STRLEN];

    (VOID)argv;

    if (tool_from_workbench(argc))
        return RETURN_FAIL;

    tool_break_arm();

    tool_addr_v4(&address, 0);           /* every address, as `nc -l` does */

    for (i = 0; i < (ULONG)ARG_COUNT; i++)
        args[i] = 0;

    rda = ReadArgs((CONST_STRPTR)TEMPLATE, args, NULL);
    if (rda == NULL)
    {
        tool_fault(IoErr());
        httpd_note_exit("bad arguments", NULL);
        tool_usage("[<drawer>] [PORT <port>] [-v] [TRACE] [-T [PAGE <file>]] "
                   "[-C [CONSOLEPAGE <file>]] [-F [FILEPAGE <file>]]",
                   "Serve volumes or a drawer over HTTP/WebDAV. -T /shell, "
                   "-C /console, -F /files. /api lists every endpoint. "
                   "No authentication.");
        return RETURN_ERROR;
    }

    /* Omitting ROOT makes / a virtual list of live volumes.  An explicit root
       retains the useful restricted-share form and the old command line. */
    httpd_volumes = (args[ARG_ROOT] == 0) ? TRUE : FALSE;
    if (!httpd_volumes &&
        !http_path_root((const char *)args[ARG_ROOT], httpd_root_buf,
                        sizeof(httpd_root_buf)))
    {
        tool_error("drawer path too long");
        httpd_note_exit("drawer path too long", NULL);
        FreeArgs(rda);
        return RETURN_ERROR;
    }
    httpd_root    = httpd_volumes ? "" : httpd_root_buf;
    httpd_verbose = (args[ARG_VERBOSE] != 0) ? TRUE : FALSE;
    httpd_trace   = (args[ARG_TRACE]   != 0) ? TRUE : FALSE;

    if (httpd_trace)
        httpd_verbose = TRUE;

    /* Whether the log can be the thing that stops the server.  See
       httpd_may_log().  Asked once, because Output() does not change under a
       running program and IsInteractive() is a packet to the handler. */
    httpd_log_console = (BOOL)(IsInteractive(Output()) ? TRUE : FALSE);

    if (args[ARG_PORT] != 0)
    {
        LONG value = *(LONG *)args[ARG_PORT];

        if (value <= 0 || value > 65535)
        {
            tool_error("PORT %ld out of range 1 to 65535", value);
            httpd_note_exit("PORT out of range", NULL);
            FreeArgs(rda);
            return RETURN_ERROR;
        }
        port = (UWORD)value;
    }

    if (args[ARG_CONNECTIONS] != 0)
    {
        LONG value = *(LONG *)args[ARG_CONNECTIONS];

        if (value < 1 || value > HTTPD_CONN_MAX)
        {
            tool_error("CONNECTIONS must be between 1 and %ld",
                       (LONG)HTTPD_CONN_MAX);
            httpd_note_exit("CONNECTIONS out of range", NULL);
            FreeArgs(rda);
            return RETURN_ERROR;
        }
        httpd_conns = (ULONG)value;
    }

    if (args[ARG_TIMEOUT] != 0)
    {
        LONG value = *(LONG *)args[ARG_TIMEOUT];

        if (value < 0)
        {
            tool_error("TIMEOUT cannot be negative");
            httpd_note_exit("TIMEOUT cannot be negative", NULL);
            FreeArgs(rda);
            return RETURN_ERROR;
        }
        httpd_timeout = (ULONG)value;
    }

    /* An explicit document root has to be there before anything is served.  A
       server that starts on a misspelled drawer answers 404 to everything and
       looks like a network fault. */
    if (!httpd_volumes)
    {
        BPTR lock = Lock((CONST_STRPTR)httpd_root, ACCESS_READ);

        if (lock == (BPTR)0)
        {
            tool_error("there is no \"%s\" to serve", (LONG)httpd_root);
            tool_fault(IoErr());
            httpd_note_exit("no drawer to serve", httpd_root);
            FreeArgs(rda);
            return RETURN_ERROR;
        }
        UnLock(lock);
    }

    /* PAGE without -T is a request for a terminal that will not exist, and
       ignoring it would look like the terminal is on. */
    if (args[ARG_PAGE] != 0 && args[ARG_TERMINAL] == 0)
    {
        tool_error("PAGE requires -T");
        httpd_note_exit("PAGE requires -T", NULL);
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    if (args[ARG_CONSOLEPAGE] != 0 && args[ARG_CONSOLE] == 0)
    {
        tool_error("CONSOLEPAGE requires -C");
        httpd_note_exit("CONSOLEPAGE requires -C", NULL);
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    if (args[ARG_FILEPAGE] != 0 && args[ARG_FILES] == 0)
    {
        tool_error("FILEPAGE requires -F");
        httpd_note_exit("FILEPAGE requires -F", NULL);
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    /* Each optional page is resolved before the listener opens.  A requested
       application with no page refuses to start and says every place tried;
       silently serving a dead address looks like a network fault. */
    if (args[ARG_TERMINAL] != 0)
    {
        const char *named = (args[ARG_PAGE] != 0)
                                ? (const char *)args[ARG_PAGE] : NULL;

        if (!httpd_find_app_page(named, httpd_term_places,
                                 HTTPD_TERM_PLACES, "-T", "terminal",
                                 httpd_term_page, sizeof(httpd_term_page),
                                 httpd_term_gz, sizeof(httpd_term_gz)))
        {
            httpd_note_exit("no -T page", NULL);
            FreeArgs(rda);
            return RETURN_ERROR;
        }

        tool_printf("Terminal page: %s\n", (LONG)httpd_term_page);
    }

    if (args[ARG_CONSOLE] != 0)
    {
        const char *named = (args[ARG_CONSOLEPAGE] != 0)
                                ? (const char *)args[ARG_CONSOLEPAGE] : NULL;

        if (!httpd_find_app_page(named, httpd_console_places,
                                 HTTPD_CONSOLE_PLACES, "-C",
                                 "console", httpd_console_page,
                                 sizeof(httpd_console_page), httpd_console_gz,
                                 sizeof(httpd_console_gz)))
        {
            httpd_note_exit("no -C page", NULL);
            FreeArgs(rda);
            return RETURN_ERROR;
        }

        tool_printf("Console page: %s\n", (LONG)httpd_console_page);
    }

    if (args[ARG_FILES] != 0)
    {
        const char *named = (args[ARG_FILEPAGE] != 0)
                                ? (const char *)args[ARG_FILEPAGE] : NULL;

        if (!httpd_find_app_page(named, httpd_files_places,
                                 HTTPD_FILES_PLACES, "-F",
                                 "file manager", httpd_files_page,
                                 sizeof(httpd_files_page), httpd_files_gz,
                                 sizeof(httpd_files_gz)))
        {
            httpd_note_exit("no -F page", NULL);
            FreeArgs(rda);
            return RETURN_ERROR;
        }

        tool_printf("File manager page: %s\n", (LONG)httpd_files_page);
    }

    httpd_read_gmt_offset();

    httpd_sb = tool_socket_open();
    if (httpd_sb == NULL)
    {
        httpd_note_exit("no bsdsocket.library", NULL);
        FreeArgs(rda);
        return RETURN_FAIL;
    }

    if (args[ARG_ADDRESS] != 0 &&
        !tool_sock_resolve_af(httpd_sb, (const char *)args[ARG_ADDRESS],
                              TOOL_AF_UNSPEC, &address))
    {
        httpd_note_exit("ADDRESS did not resolve",
                        (const char *)args[ARG_ADDRESS]);
        CloseLibrary(httpd_sb);
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    /* No ADDRESS means every address, which on this stack is ONE listener on
       the IPv6 wildcard: a [::] listener is dual-stack and NetX keys its
       listen table by port alone, so a second socket is EADDRINUSE. */
    if (args[ARG_ADDRESS] == 0 && tool_sock_have_ipv6(httpd_sb))
    {
        UWORD b;

        address.ta_Family  = (UWORD)TOOL_AF_INET6;
        address.ta_Pad     = 0;
        address.ta_V4      = 0;
        for (b = 0; b < 16; b++)
            address.ta_V6[b] = 0;
        address.ta_ScopeId = 0;
    }

    httpd_conn = (HttpConn *)ami_alloc(httpd_conns * (ULONG)sizeof(HttpConn));
    if (httpd_conn == NULL)
    {
        tool_error("not enough memory for %lu connections", httpd_conns);
        httpd_note_exit("not enough memory", NULL);
        CloseLibrary(httpd_sb);
        FreeArgs(rda);
        return RETURN_FAIL;
    }

    for (i = 0; i < httpd_conns; i++)
    {
        httpd_conn[i].sock        = -1;
        httpd_conn[i].state       = CONN_FREE;
        httpd_conn[i].fib         = NULL;
        httpd_conn[i].fbuf        = NULL;
        httpd_conn[i].out_in_fbuf = 0;
        httpd_conn[i].put         = (BPTR)0;
        httpd_conn[i].put_temp[0] = '\0';
        httpd_conn[i].walk        = WALK_NONE;
        httpd_conn[i].walk_lock   = (BPTR)0;
    }

    /* One FileInfoBlock per slot, taken once.  260 bytes each, and a stack
       one does not fit: a Shell command has 4 KB of stack. */
    for (i = 0; i < httpd_conns; i++)
    {
        httpd_conn[i].fib = (struct FileInfoBlock *)
            ami_alloc((ULONG)sizeof(struct FileInfoBlock));

        if (httpd_conn[i].fib == NULL)
        {
            tool_error("not enough memory for %lu connections", httpd_conns);
            httpd_note_exit("not enough memory", NULL);
            while (i-- > 0UL)
                ami_free(httpd_conn[i].fib);
            ami_free(httpd_conn);
            CloseLibrary(httpd_sb);
            FreeArgs(rda);
            return RETURN_FAIL;
        }
    }

    /* The two the write methods share.  A walk asks about one path while a
       handler holds what it learned about another, so there is one of each
       here rather than one borrowed from the connection. */
    httpd_fib2 = (struct FileInfoBlock *)
        ami_alloc((ULONG)sizeof(struct FileInfoBlock));
    httpd_info = (struct InfoData *)ami_alloc((ULONG)sizeof(struct InfoData));

    if (httpd_fib2 == NULL || httpd_info == NULL)
    {
        tool_error("not enough memory to start");
        httpd_note_exit("not enough memory", NULL);
        ami_free(httpd_info);
        ami_free(httpd_fib2);
        for (i = 0; i < httpd_conns; i++)
            ami_free(httpd_conn[i].fib);
        ami_free(httpd_conn);
        CloseLibrary(httpd_sb);
        FreeArgs(rda);
        return RETURN_FAIL;
    }

    /* The lock tokens have to differ between runs of the server, or a token a
       client kept from the last one unlocks a file in this one. */
    httpd_token_seed  = httpd_now();
    httpd_token_start = httpd_token_seed;

    wildcard6 = (BOOL)(args[ARG_ADDRESS] == 0 && TOOL_ADDR_IS6(&address));

    lsock = httpd_listen(&address, port, wildcard6);

    /* No ADDRESS means every address, and the IPv4 wildcard is every address
       a library without IPv6 has.  The probe above can say yes and the
       listener still be refused for its family: #338, "cannot listen (error
       47)" out of S:User-Startup.  That is the same machine as one without
       IPv6, so it is served the same way rather than not at all. */
    if (lsock < 0 && wildcard6 &&
        tool_sock_errno(httpd_sb) == TOOL_EAFNOSUPPORT)
    {
        tool_addr_v4(&address, 0);
        lsock = httpd_listen(&address, port, FALSE);
    }

    if (lsock < 0)
    {
        /* httpd_listen() closed the socket, and a close that succeeds
           leaves errno as the bind or listen set it. */
        httpd_note_exit("cannot listen",
                        tool_sock_errstr(tool_sock_errno(httpd_sb)));
        ami_free(httpd_info);
        ami_free(httpd_fib2);
        for (i = 0; i < httpd_conns; i++)
            ami_free(httpd_conn[i].fib);
        ami_free(httpd_conn);
        CloseLibrary(httpd_sb);
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    if (TOOL_ADDR_IS6(&address) && args[ARG_ADDRESS] == 0)
    {
        ULONG    self = 0;
        ToolAddr v4;

        if (httpd_volumes)
            tool_printf("Serving all volumes read-write, port %ld, "
                        "IPv4 and IPv6\n", (LONG)port);
        else
            tool_printf("Serving %s read-write, port %ld, IPv4 and IPv6\n",
                        (LONG)httpd_root, (LONG)port);

        /* The dual-stack wildcard names no address, and the -T and -C lines
           below print one: the host's own, as gethostid() gives it, which is
           the address a browser on the LAN would type.  Left unset, those
           lines printed whatever the stack held. */
        (VOID)tool_stack_query(&self, NULL, 0);
        tool_addr_v4(&v4, self);
        tool_addr_text(httpd_sb, &v4, dotted, sizeof(dotted));
    }
    else
    {
        tool_addr_text(httpd_sb, &address, dotted, sizeof(dotted));
        if (httpd_volumes)
            tool_printf("Serving all volumes read-write on "
                        "http://%s:%ld/\n",
                        (LONG)dotted, (LONG)port);
        else
            tool_printf("Serving %s read-write on http://%s:%ld/\n",
                        (LONG)httpd_root, (LONG)dotted, (LONG)port);
    }

    if (httpd_term_page[0] != '\0')
    {
        http_term_trace(httpd_trace);

        if (!http_term_init())
        {
            httpd_note_exit("-T cannot start a terminal", NULL);
            (VOID)tool_sock_close(httpd_sb, lsock);
            ami_free(httpd_info);
            ami_free(httpd_fib2);
            for (i = 0; i < httpd_conns; i++)
                ami_free(httpd_conn[i].fib);
            ami_free(httpd_conn);
            CloseLibrary(httpd_sb);
            FreeArgs(rda);
            return RETURN_FAIL;
        }

        http_term_announce(httpd_root, dotted, port, HTTPD_TERM_URL);
    }

    /* The screen, and the only cost -C has until somebody connects.  Here
       rather than beside the page search, for the reason http_term_init() is:
       the libraries must not be left open across the failure paths. */
    if (httpd_console_page[0] != '\0')
    {
        UWORD sw = 0, sh = 0, sd = 0;

        if (!http_fb_open())
        {
            tool_error("-C cannot serve a screen: %s", (LONG)http_fb_fault());
            httpd_note_exit("-C cannot serve a screen", http_fb_fault());
            http_term_shutdown();
            (VOID)tool_sock_close(httpd_sb, lsock);
            ami_free(httpd_info);
            ami_free(httpd_fib2);
            for (i = 0; i < httpd_conns; i++)
                ami_free(httpd_conn[i].fib);
            ami_free(httpd_conn);
            CloseLibrary(httpd_sb);
            FreeArgs(rda);
            return RETURN_ERROR;
        }

        http_fb_geometry(&sw, &sh, &sd);

        /* Said once, and not an error.  Out of S:User-Startup there is no
           screen open yet, and the console picks up whichever screen is in
           front when a browser first asks. */
        if (http_fb_screenless())
            tool_printf("Console: http://%s:%ld%s (frontmost screen, "
                        "NO PASSWORD)\n",
                        (LONG)dotted, (LONG)port, (LONG)HTTPD_CONSOLE_URL);
        else
            tool_printf("Console: http://%s:%ld%s (%ldx%ldx%ld, "
                        "NO PASSWORD)\n",
                        (LONG)dotted, (LONG)port, (LONG)HTTPD_CONSOLE_URL,
                        (LONG)sw, (LONG)sh, (LONG)sd);
    }

    tool_printf("Endpoints for scripts: http://%s:%ld/api\n", (LONG)dotted,
                (LONG)port);

    /* Names on the wire are UTF-8; the disk has the machine's codeset.
       Opened here, after the last failure path, and closed below. */
    {
        int flags;

        http_path_codeset(txt_codeset_open(NULL, &flags));
    }

    (VOID)Flush(Output());

    httpd_serve(lsock);

    http_term_shutdown();

    for (i = 0; i < httpd_conns; i++)
    {
        if (httpd_conn[i].state != CONN_FREE)
            httpd_close(&httpd_conn[i]);
        ami_free(httpd_conn[i].fib);
    }

    /* After the connections, which hold job output files open, and before
       the code the runners run in goes away. */
    http_job_shutdown();
    http_fb_input_close();

    /* After the connections, so a session still running has already given its
       buffers back.  AmigaOS reclaims nothing at process exit. */
    http_fb_close();
    ami_free(httpd_conn);
    ami_free(httpd_info);
    ami_free(httpd_fib2);

    http_path_codeset(NULL);
    txt_codeset_close();

    (VOID)tool_sock_close(httpd_sb, lsock);
    CloseLibrary(httpd_sb);
    FreeArgs(rda);

    /* The fat flavour's profile (pgo/README.md): the counts of this run, in
       a build that makes them.  Here, after http_term_shutdown() and
       http_job_shutdown() have waited for the Shell and job processes, which
       run this image's code and count into the same counters.  The training
       stops httpd with Ctrl-C, which ends at this line. */
    AMI_PGO_DUMP();

    return RETURN_OK;
}
