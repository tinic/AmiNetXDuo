/*
 * traceroute, report the routers between here and a host. Names and short forms
 * are Roadshow's.
 *
 * Probes are ICMP echo rather than UDP datagrams: a raw socket sees the
 * TIME_EXCEEDED for its own probes without a second socket and without the
 * port-unreachable convention. Probes are matched by identifier and sequence.
 *
 * SPDX-License-Identifier: MIT
 */

#include "toolsock.h"

#include <devices/timer.h>
#include <proto/timer.h>
#include "aminetxduo/version.h"

const char *const tool_name = "traceroute";

static const char version_tag[] __attribute__((used)) =
    TOOL_VERSTAG("traceroute");

/*
 * The AmigaDOS Command Reference's template; test_refcompat holds TEMPLATE to
 * it.  Of its options, -d DEBUG does nothing (SO_DEBUG shows nothing here),
 * -p PORT is ignored with a warning (the probes are ICMP echo, not UDP),
 * -s SOURCE likewise (the route chooses a raw datagram's source address), and
 * -r DONTROUTE refuses a host no interface reaches directly, since
 * bsdsocket.library has no SO_DONTROUTE.
 */
#define REFERENCE_TEMPLATE                                                 \
    "-d=DEBUG/S,-m=MAXTTL/K/N,-n=NUMERIC/S,-p=PORT/K/N,-q=QUERIES/K/N,"    \
    "-r=DONTROUTE/S,-s=SOURCE/K,-t=TOS/K/N,-v=VERBOSE/S,-w=WAIT/K/N,"      \
    "HOST/A,PACKETSIZE/N"

#define TEMPLATE                                                        \
    "MAXTTL=-m/N/K,NUMERIC=-n/S,QUERIES=-q/N/K,TOS=-t/N/K,WAIT=-w/N/K," \
    "VERBOSE=-v/S,HOST/A,PACKETSIZE/N,DEBUG=-d/S,PORT=-p/N/K,"          \
    "DONTROUTE=-r/S,SOURCE=-s/K,IPV4=-4/S,IPV6=-6/S"

enum
{
    ARG_MAXTTL = 0,
    ARG_NUMERIC,
    ARG_QUERIES,
    ARG_TOS,
    ARG_WAIT,
    ARG_VERBOSE,
    ARG_HOST,
    ARG_PACKETSIZE,
    ARG_DEBUG,
    ARG_PORT,
    ARG_DONTROUTE,
    ARG_SOURCE,
    ARG_IPV4,
    ARG_IPV6,
    ARG_COUNT
};

#define TR_DEFAULT_MAXTTL   30UL
#define TR_DEFAULT_QUERIES  3UL
#define TR_DEFAULT_WAIT     5UL         /* seconds                          */

/* PACKETSIZE is the whole IP datagram. The floor is an IP header plus an echo
   header with no payload. */
#define TR_DEFAULT_PACKET   60UL
#define TR_MIN_PACKET       28UL        /* 20 IP + 8 ICMP                   */
#define TR_MAX_PACKET       1400UL
#define TR_HEADERS          28UL        /* 20 IP + 8 ICMP                   */
#define TR_HEADERS6         48UL        /* 40 IPv6 + 8 ICMPv6               */
#define TR_MAX_SIZE         (TR_MAX_PACKET - TR_HEADERS)
#define TR_CEILING_HOPS     255UL

/*
 * The per-probe wait is compared with a signed 32-bit difference (see the
 * probe loop), so `wait * 10000UL` tenths of a millisecond must stay within
 * the signed half-range 2^31: WAIT is capped at 214748 seconds.
 */
#define TR_CEILING_WAIT     ((0x7FFFFFFFUL) / 10000UL)

/* ICMP, the four types this command reads. ICMPv6 renumbered all four. */
#define ICMP_ECHOREPLY      0
#define ICMP_UNREACH        3
#define ICMP_ECHO           8
#define ICMP_TIMXCEED       11

#define ICMP6_UNREACH       1
#define ICMP6_TIMXCEED      3
#define ICMP6_ECHO          128
#define ICMP6_ECHOREPLY     129

/* The fixed IPv6 header a router quotes back inside an error message. */
#define TR_IPV6_HDR         40UL

/*
 * The hop limit is option 4 in both numberings this library speaks, IPv4's
 * IP_TTL and IPv6's IPV6_UNICAST_HOPS (toolsock.h).  The probe loop therefore
 * sets it through the one number instead of a ternary whose arms are equal;
 * asserted, because the two macros live in different families and a change to
 * one of them would otherwise be silent here.
 */
_Static_assert(TOOL_IP_TTL == TOOL_IPV6_UNICAST_HOPS,
               "the IPv4 and IPv6 hop-limit option numbers must agree");

/* Static rather than automatic: a Shell command gets whatever stack the Shell
   has, 4 KB on a stock 3.1. */
static UBYTE tr_probe[TR_MAX_SIZE + 8];
static UBYTE tr_reply[2048];

/* ------------------------------------------------------------- the clock, */

/*
 * Tenths of a millisecond since the first call. ami_millis()'s whole
 * milliseconds are too coarse for a local first hop, so the EClock is read
 * directly through the timer.device ami_millis() has already opened.
 */
extern struct Device *TimerBase;        /* compat.c, for ReadEClock()        */

static ULONG            tr_rate;        /* full EClock rate, ticks/second    */
static struct EClockVal tr_epoch;
static struct EClockVal tr_last;        /* the latest reading, tr_now()      */

static BOOL tr_clock_open(VOID)
{
    ULONG rate;

    (VOID)ami_millis();                 /* opens timer.device, sets TimerBase */

    if (TimerBase == NULL)
        return FALSE;

    rate = ReadEClock(&tr_epoch);
    tr_rate = (rate != 0UL) ? rate : 709379UL;  /* PAL fallback, as compat.c */
    tr_last = tr_epoch;

    return TRUE;
}

static ULONG tr_now(VOID)
{
    struct EClockVal   ev;
    ULONG              hi, lo;
    unsigned long long delta;

    if (TimerBase == NULL)
        return 0;

    ReadEClock(&ev);

    /* ReadEClock() can answer behind the reading before it (see
       ami_eclock_behind(), compat.h).  The latest reading stands in, or a
       reply that straddles the step prints a negative round trip. */
    if (ev.ev_hi < tr_last.ev_hi ||
        (ev.ev_hi == tr_last.ev_hi && ev.ev_lo < tr_last.ev_lo))
        ev = tr_last;
    tr_last = ev;

    /* The full 64-bit EClock delta, not the low word alone: ev_lo wraps every
       ~100 minutes at ~710 kHz, so a subtraction from the epoch captured at
       open is right once and wrong afterwards.  Dividing by the full measured
       rate, not rate/10000, keeps a tenth of a millisecond exact (the
       truncated divisor ran the clock ~1.3% fast).  The 32-bit result wraps
       every ~4.97 days; the probe loop's signed modular difference survives a
       wait that straddles that wrap. */
    lo = ev.ev_lo - tr_epoch.ev_lo;
    hi = ev.ev_hi - tr_epoch.ev_hi;
    if (ev.ev_lo < tr_epoch.ev_lo)
        hi -= 1UL;                      /* borrow from the low subtraction */

    delta = ((unsigned long long)hi << 32) | (unsigned long long)lo;

    /* ticks * 10000 / rate, in 64 bits: the product fits any run a command
       can live. */
    return (ULONG)((delta * 10000ULL) / (unsigned long long)tr_rate);
}

/* --------------------------------------------------------------- checksum, */

/* The 16-bit one's-complement sum every IP protocol uses. */
static UWORD tr_checksum(const UBYTE *data, ULONG len)
{
    ULONG sum = 0;
    ULONG i;

    for (i = 0; i + 1 < len; i += 2)
        sum += ((ULONG)data[i] << 8) | (ULONG)data[i + 1];

    if ((len & 1) != 0)
        sum += (ULONG)data[len - 1] << 8;

    while ((sum >> 16) != 0)
        sum = (sum & 0xffffUL) + (sum >> 16);

    return (UWORD)(~sum & 0xffffUL);
}

/* ---------------------------------------------------------------- probes --- */

static VOID tr_put16(UBYTE *p, UWORD v)
{
    p[0] = (UBYTE)(v >> 8);
    p[1] = (UBYTE)(v & 0xff);
}

static UWORD tr_get16(const UBYTE *p)
{
    return (UWORD)(((UWORD)p[0] << 8) | (UWORD)p[1]);
}

/*
 * An ICMP echo request ready for the raw socket. IPv4 is checksummed here;
 * ICMPv6's checksum covers the IPv6 pseudo-header, so only the stack can.
 */
static ULONG tr_build_echo(BOOL v6, UWORD ident, UWORD seq, ULONG payload)
{
    ULONG total = 8UL + payload;
    ULONG i;

    tr_probe[0] = v6 ? ICMP6_ECHO : ICMP_ECHO;
    tr_probe[1] = 0;
    tr_put16(&tr_probe[2], 0);              /* checksum */
    tr_put16(&tr_probe[4], ident);
    tr_put16(&tr_probe[6], seq);

    for (i = 0; i < payload; i++)
        tr_probe[8 + i] = (UBYTE)(i & 0xff);

    if (!v6)
        tr_put16(&tr_probe[2], tr_checksum(tr_probe, total));

    return total;
}

/* --------------------------------------------------------------- replies --- */

/*
 * What one received datagram means for the probe we are waiting on. TR_OTHER
 * covers somebody else's ICMP and a reply to a probe already given up on.
 */
enum
{
    TR_OTHER = 0,       /* not ours, keep waiting                         */
    TR_HOP,             /* TIME_EXCEEDED: a router on the way              */
    TR_ARRIVED,         /* ECHOREPLY: the destination itself               */
    TR_UNREACH          /* DEST_UNREACHABLE: the path ends here            */
};

static LONG tr_classify(BOOL v6, const UBYTE *buf, ULONG len, UWORD ident,
                        UWORD seq, UBYTE *code_out)
{
    ULONG icmp_len;
    const UBYTE *icmp;
    UBYTE reply_type   = v6 ? ICMP6_ECHOREPLY : ICMP_ECHOREPLY;
    UBYTE echo_type    = v6 ? ICMP6_ECHO      : ICMP_ECHO;
    UBYTE exceeded     = v6 ? ICMP6_TIMXCEED  : ICMP_TIMXCEED;
    UBYTE unreachable  = v6 ? ICMP6_UNREACH   : ICMP_UNREACH;

    *code_out = 0;

    if (v6)
    {
        /* No IP header: a raw IPv6 read starts at the ICMPv6 header. */
        icmp     = buf;
        icmp_len = len;
    }
    else
    {
        ULONG ip_hlen;

        if (len < 20 || (buf[0] >> 4) != 4)
            return TR_OTHER;

        ip_hlen = (ULONG)(buf[0] & 0x0f) * 4UL;
        if (ip_hlen < 20 || ip_hlen + 8 > len)
            return TR_OTHER;

        icmp     = buf + ip_hlen;
        icmp_len = len - ip_hlen;
    }

    if (icmp_len < 8)
        return TR_OTHER;

    if (icmp[0] == reply_type)
    {
        if (tr_get16(&icmp[4]) != ident || tr_get16(&icmp[6]) != seq)
            return TR_OTHER;

        return TR_ARRIVED;
    }

    if (icmp[0] == exceeded || icmp[0] == unreachable)
    {
        /*
         * RFC 792 quotes the offending IP header and the first 64 bits after
         * it; RFC 4443 quotes as much as fits 1280 bytes. Either way our echo
         * header is in there. Anything quoting less cannot be attributed.
         */
        const UBYTE *orig = icmp + 8;
        ULONG        orig_hlen;
        UBYTE        orig_proto;

        if (v6)
        {
            if (icmp_len < 8 + TR_IPV6_HDR)
                return TR_OTHER;

            orig_hlen  = TR_IPV6_HDR;
            orig_proto = orig[6];       /* next header */
        }
        else
        {
            if (icmp_len < 8 + 20)
                return TR_OTHER;

            orig_hlen = (ULONG)(orig[0] & 0x0f) * 4UL;
            if (orig_hlen < 20)
                return TR_OTHER;

            orig_proto = orig[9];
        }

        if (8 + orig_hlen + 8 > icmp_len)
            return TR_OTHER;

        if (orig_proto != (v6 ? TOOL_IPPROTO_ICMPV6 : TOOL_IPPROTO_ICMP))
            return TR_OTHER;

        if (orig[orig_hlen] != echo_type ||
            tr_get16(&orig[orig_hlen + 4]) != ident ||
            tr_get16(&orig[orig_hlen + 6]) != seq)
            return TR_OTHER;

        *code_out = icmp[1];

        return (icmp[0] == exceeded) ? TR_HOP : TR_UNREACH;
    }

    return TR_OTHER;
}

/* The one-letter annotations traceroute has printed since 1988 for an
   unreachable. Codes not in the list print as their number. */
static VOID tr_print_unreach(BOOL v6, UBYTE code)
{
    static char other[8];

    if (v6)
    {
        /* RFC 4443 codes, annotated as traceroute6 has since KAME. */
        switch (code)
        {
            case 0: tool_printf(" !N"); return;  /* no route to destination */
            case 1: tool_printf(" !P"); return;  /* administratively barred */
            case 2: tool_printf(" !S"); return;  /* beyond scope of source  */
            case 3: tool_printf(" !A"); return;  /* address unreachable     */
            case 4: tool_printf(" !");  return;  /* port: we have arrived   */
            default: break;
        }
    }
    else switch (code)
    {
        case 0:  tool_printf(" !N"); return;     /* network unreachable    */
        case 1:  tool_printf(" !H"); return;     /* host unreachable       */
        case 2:  tool_printf(" !P"); return;     /* protocol unreachable   */
        case 3:  tool_printf(" !");  return;     /* port: we have arrived  */
        case 4:  tool_printf(" !F"); return;     /* fragmentation needed   */
        case 5:  tool_printf(" !S"); return;     /* source route failed    */
        case 13: tool_printf(" !X"); return;     /* administratively barred */
        default: break;
    }

    other[0] = ' ';
    other[1] = '!';
    other[2] = '<';
    other[3] = (char)('0' + (code / 10) % 10);
    other[4] = (char)('0' + code % 10);
    other[5] = '>';
    other[6] = '\0';
    tool_printf("%s", (LONG)other);
}

/* ------------------------------------------------------------------ names, */

/* gethostbyaddr(), LVO -0x0d8. Open-coded here rather than added to toolsock:
   this is the only command that wants the reverse direction. */
static ToolHostEnt *tr_gethostbyaddr(struct Library *base, const UBYTE *addr,
                                     LONG len, LONG type)
{
    register struct Library *a6  __asm("a6") = base;
    register CONST_APTR      a0  __asm("a0") = (CONST_APTR)addr;
    register LONG            d0  __asm("d0") = len;
    register LONG            d1  __asm("d1") = type;
    register ToolHostEnt    *res __asm("d0");
    register LONG _clob_d1 __asm("d1");
    register LONG _clob_a0 __asm("a0");

    __asm __volatile ("jsr a6@(-216:W)"
                      : "=r" (res), "=r" (_clob_d1), "=r" (_clob_a0)
                      : "r" (a6), "r" (a0), "r" (d0), "r" (d1)
                      : "a1", "cc", "memory");
    return res;
}

/*
 * " name (1.2.3.4)", or just " 1.2.3.4" under NUMERIC. Runs once per distinct
 * hop rather than once per probe.
 */
static VOID tr_show_address(struct Library *sb, const ToolAddr *address,
                            BOOL numeric)
{
    char dotted[TOOL_ADDR_STRLEN];

    tool_addr_text(sb, address, dotted, sizeof(dotted));

    if (!numeric)
    {
        UBYTE        quad[4];
        ToolHostEnt *he;

        quad[0] = (UBYTE)((address->ta_V4 >> 24) & 0xff);
        quad[1] = (UBYTE)((address->ta_V4 >> 16) & 0xff);
        quad[2] = (UBYTE)((address->ta_V4 >>  8) & 0xff);
        quad[3] = (UBYTE)(address->ta_V4 & 0xff);

        he = TOOL_ADDR_IS6(address)
                 ? NULL
                 : tr_gethostbyaddr(sb, quad, 4L, (LONG)TOOL_AF_INET);
        if (he != NULL && he->h_name != NULL && he->h_name[0] != '\0')
        {
            tool_printf(" %s (%s)", (LONG)he->h_name, (LONG)dotted);
            return;
        }
    }

    tool_printf(" %s", (LONG)dotted);
}

/* ------------------------------------------------------------------- main, */

static LONG arg_or(const LONG *args, int index, LONG fallback)
{
    const LONG *p = (const LONG *)args[index];

    return (p != NULL) ? *p : fallback;
}

int main(int argc, char **argv)
{
    LONG            args[ARG_COUNT];
    struct RDArgs  *rda;
    struct Library *sb;
    ToolSockAddrAny dest;
    const char     *host;
    ToolAddr        address;
    ULONG           maxttl;
    ULONG           queries;
    ULONG           wait;
    ULONG           packetsize;
    ULONG           size;
    LONG            tos;
    BOOL            v6;
    BOOL            numeric;
    BOOL            verbose;
    LONG            sock = -1;
    LONG            family;
    UWORD           ident;
    UWORD           seq = 0;
    ULONG           ttl;
    LONG            rc = RETURN_OK;
    BOOL            done = FALSE;
    BOOL            interrupted = FALSE;
    ULONG           i;
    ULONG           source = 0;
    char            dotted[TOOL_ADDR_STRLEN];

    (VOID)argv;

    if (tool_from_workbench(argc))
        return RETURN_FAIL;

    tool_break_arm();

    for (i = 0; i < (ULONG)ARG_COUNT; i++)
        args[i] = 0;

    rda = ReadArgs((CONST_STRPTR)TEMPLATE, args, NULL);
    if (rda == NULL)
    {
        tool_fault(IoErr());
        tool_usage("<host> [<packet size>]",
                   "Reports every router between here and a host.");
        return RETURN_ERROR;
    }

    if ((args[ARG_MAXTTL]     != 0 && *(LONG *)args[ARG_MAXTTL]     < 0) ||
        (args[ARG_QUERIES]    != 0 && *(LONG *)args[ARG_QUERIES]    < 0) ||
        (args[ARG_WAIT]       != 0 && *(LONG *)args[ARG_WAIT]       < 0) ||
        (args[ARG_PACKETSIZE] != 0 && *(LONG *)args[ARG_PACKETSIZE] < 0))
    {
        tool_error("MAXTTL, QUERIES, WAIT and PACKETSIZE cannot be negative");
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    host       = (const char *)args[ARG_HOST];
    maxttl     = (ULONG)arg_or(args, ARG_MAXTTL,  (LONG)TR_DEFAULT_MAXTTL);
    queries    = (ULONG)arg_or(args, ARG_QUERIES, (LONG)TR_DEFAULT_QUERIES);
    wait       = (ULONG)arg_or(args, ARG_WAIT,    (LONG)TR_DEFAULT_WAIT);
    packetsize = (ULONG)arg_or(args, ARG_PACKETSIZE,
                               (LONG)TR_DEFAULT_PACKET);
    tos        = arg_or(args, ARG_TOS, 0L);
    numeric    = (args[ARG_NUMERIC] != 0) ? TRUE : FALSE;
    verbose    = (args[ARG_VERBOSE] != 0) ? TRUE : FALSE;

    if (maxttl == 0 || maxttl > TR_CEILING_HOPS)
        maxttl = TR_DEFAULT_MAXTTL;
    if (queries == 0)
        queries = TR_DEFAULT_QUERIES;
    if (wait == 0)
        wait = TR_DEFAULT_WAIT;
    if (wait > TR_CEILING_WAIT)
    {
        tool_error("WAIT is at most %lu seconds", TR_CEILING_WAIT);
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    if (packetsize < TR_MIN_PACKET || packetsize > TR_MAX_PACKET)
    {
        tool_error("PACKETSIZE must be between %lu and %lu bytes",
                   TR_MIN_PACKET, TR_MAX_PACKET);
        FreeArgs(rda);
        return RETURN_ERROR;
    }
    if (tos < 0 || tos > 255)
    {
        tool_error("TOS must be 0 to 255");
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    if (!tool_arg_family(args[ARG_IPV4], args[ARG_IPV6], &family))
    {
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    if (args[ARG_SOURCE] != 0 &&
        !ami_config_parse_ip((const char *)args[ARG_SOURCE], &source))
    {
        tool_error("\"%s\" is not an address", (LONG)args[ARG_SOURCE]);
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    if (args[ARG_PORT] != 0)
        tool_error("PORT ignored: the probes are ICMP echo");
    if (args[ARG_SOURCE] != 0)
        tool_error("SOURCE ignored: the route chooses the source address");

    sb = tool_socket_open();
    if (sb == NULL)
    {
        FreeArgs(rda);
        return RETURN_FAIL;
    }

    if (!tool_sock_resolve_af(sb, host, family, &address))
    {
        CloseLibrary(sb);
        FreeArgs(rda);
        return RETURN_ERROR;
    }

    v6 = TOOL_ADDR_IS6(&address);

    if (args[ARG_DONTROUTE] != 0)
    {
        if (v6)
            tool_error("DONTROUTE ignored for IPv6");
        else if (!tool_on_link(address.ta_V4))
        {
            tool_error("DONTROUTE: %s is not on a local network", (LONG)host);
            CloseLibrary(sb);
            FreeArgs(rda);
            return RETURN_ERROR;
        }
    }

    /* PACKETSIZE is the whole datagram, and an IPv6 header is twice an IPv4
       one, so what is left for the payload depends on the family. */
    {
        ULONG headers = v6 ? TR_HEADERS6 : TR_HEADERS;

        if (packetsize < headers)
        {
            tool_error("PACKETSIZE must be at least %lu bytes for this host",
                       headers);
            CloseLibrary(sb);
            FreeArgs(rda);
            return RETURN_ERROR;
        }

        size = packetsize - headers;
    }

    sock = tool_sock_socket(sb,
                            v6 ? TOOL_AF_INET6 : TOOL_AF_INET, TOOL_SOCK_RAW,
                            v6 ? TOOL_IPPROTO_ICMPV6 : TOOL_IPPROTO_ICMP);
    if (sock < 0)
    {
        LONG err = tool_sock_errno(sb);

        tool_error("cannot open a raw socket: %s",
                   (LONG)tool_sock_errstr(err));

        CloseLibrary(sb);
        FreeArgs(rda);
        return RETURN_FAIL;
    }

    /*
     * TOS is set once, and it does reach the wire: the raw send path hands it
     * to nxd_ip_raw_packet_send() with the TTL.
     */
    if (tos != 0 &&
        tool_sock_setsockopt(sb, sock,
                             v6 ? TOOL_IPPROTO_IPV6 : TOOL_IPPROTO_IP,
                             v6 ? TOOL_IPV6_TCLASS : TOOL_IP_TOS, &tos,
                             (LONG)sizeof(tos)) != 0)
    {
        tool_error("cannot set TOS: %s",
                   (LONG)tool_sock_errstr(tool_sock_errno(sb)));
        (VOID)tool_sock_close(sb, sock);
        CloseLibrary(sb);
        FreeArgs(rda);
        return RETURN_FAIL;
    }

    if (!tr_clock_open())
    {
        tool_error("cannot open the timer");
        (VOID)tool_sock_close(sb, sock);
        CloseLibrary(sb);
        FreeArgs(rda);
        return RETURN_FAIL;
    }

    /*
     * The identifier that makes a reply ours: every raw ICMP socket is handed a
     * copy of every ICMP packet that arrives. The Task address is unique for as
     * long as this command runs.
     */
    ident = (UWORD)(((ULONG)FindTask(NULL) >> 2) & 0xffffUL);
    if (ident == 0)
        ident = 1;

    (VOID)tool_sock_addr(&dest, &address, 0);
    tool_addr_text(sb, &address, dotted, sizeof(dotted));

    tool_printf("traceroute to %s (%s), %lu hops max, %lu byte packets\n",
                (LONG)host, (LONG)dotted, maxttl, packetsize);

    /* !interrupted as well as !done: the inner loops set it and tool_break()
       has already eaten the signal, so a ttl loop that only re-polls would see
       nothing and carry on -- one Ctrl-C ending one hop. */
    for (ttl = 1; ttl <= maxttl && !done && !interrupted; ttl++)
    {
        ToolAddr last_shown;            /* the address already printed      */
        BOOL  shown = FALSE;
        LONG  ttlval = (LONG)ttl;
        ULONG q;

        if (tool_break())
        {
            interrupted = TRUE;
            break;
        }

        tool_printf("%2ld ", (LONG)ttl);

        if (tool_sock_setsockopt(sb, sock,
                                 v6 ? TOOL_IPPROTO_IPV6 : TOOL_IPPROTO_IP,
                                 TOOL_IP_TTL,   /* == TOOL_IPV6_UNICAST_HOPS */
                                 &ttlval, (LONG)sizeof(ttlval)) != 0)
        {
            tool_printf("\n");
            tool_error("cannot set TTL: %s",
                       (LONG)tool_sock_errstr(tool_sock_errno(sb)));
            rc = RETURN_FAIL;
            break;
        }

        for (q = 0; q < queries; q++)
        {
            ULONG probe_len;
            ULONG t0;
            ULONG deadline;
            LONG  verdict = TR_OTHER;
            UBYTE code = 0;
            ToolAddr from_addr;
            ULONG elapsed = 0;
            BOOL  bailed = FALSE;

            if (tool_break())
            {
                interrupted = TRUE;
                break;
            }

            probe_len = tr_build_echo(v6, ident, ++seq, size);

            t0 = tr_now();

            if (tool_sock_sendto(sb, sock, tr_probe, (LONG)probe_len,
                                 &dest) != (LONG)probe_len)
            {
                tool_printf("\n");
                tool_error("cannot send: %s",
                           (LONG)tool_sock_errstr(tool_sock_errno(sb)));
                rc = RETURN_ERROR;
                done = TRUE;
                bailed = TRUE;
                break;
            }

            deadline = t0 + wait * 10000UL;         /* tenths of a ms */

            while (verdict == TR_OTHER)
            {
                ToolFdSet       readfds;
                ToolTimeval     tv;
                ToolSockAddrAny from;
                ULONG        now = tr_now();
                ULONG        left;
                LONG         ready;
                LONG         n;

                if (tool_break())
                {
                    interrupted = TRUE;
                    break;
                }

                /*
                 * Signed difference, not `now >= deadline`: tr_now() is a
                 * 32-bit tenths-of-a-millisecond counter (it wraps every
                 * ~4.97 days), and a WAIT at or under TR_CEILING_WAIT keeps
                 * this difference inside the signed half-range even when the
                 * probe straddles the wrap.
                 */
                if ((LONG)(now - deadline) >= 0)
                    break;

                left = deadline - now;
                if (left > 2000UL)
                    left = 2000UL;      /* 200 ms, so Ctrl-C is noticed */

                tool_fd_zero(&readfds);
                tool_fd_add(&readfds, sock);

                tv.tv_secs  = 0;
                tv.tv_micro = (LONG)(left * 100UL);

                ready = tool_sock_select(sb, sock + 1, &readfds, NULL, &tv);
                if (ready < 0)
                {
                    if (tool_sock_errno(sb) == TOOL_EINTR)
                        continue;
                    break;
                }
                if (ready == 0)
                    continue;

                n = tool_sock_recvfrom(sb, sock, tr_reply,
                                       (LONG)sizeof(tr_reply), &from);
                if (n <= 0)
                    continue;

                verdict = tr_classify(v6, tr_reply, (ULONG)n, ident, seq,
                                      &code);
                if (verdict != TR_OTHER)
                {
                    (VOID)tool_sock_addr_get(&from, &from_addr);
                    elapsed   = tr_now() - t0;
                }
                else if (verbose)
                {
                    /*
                     * ICMP that arrived and was not an answer to this probe.
                     * Under -v, because a router answering oddly and nothing
                     * coming back at all otherwise look identical.
                     */
                    ULONG hlen = v6 ? 0UL
                                    : (ULONG)(tr_reply[0] & 0x0f) * 4UL;
                    char  who[TOOL_ADDR_STRLEN];

                    tool_sock_addr_text(sb, &from, who, sizeof(who));
                    tool_printf(" (%s sent ICMP type %ld)", (LONG)who,
                                (hlen + 1 <= (ULONG)n)
                                    ? (LONG)tr_reply[hlen] : -1L);
                }
            }

            if (interrupted || bailed)
                break;

            if (verdict == TR_OTHER)
            {
                tool_printf(" *");
                continue;
            }

            if (!shown || !tool_addr_same(&from_addr, &last_shown))
            {
                tr_show_address(sb, &from_addr, numeric);
                last_shown = from_addr;
                shown = TRUE;
            }

            tool_printf("  %lu.%lu ms", elapsed / 10UL, elapsed % 10UL);

            /*
             * Either verdict ends the trace but not this hop: the remaining
             * queries still run.
             */
            if (verdict == TR_UNREACH)
                tr_print_unreach(v6, code);

            if (verdict == TR_UNREACH || verdict == TR_ARRIVED)
                done = TRUE;
        }

        tool_printf("\n");
    }

    if (!interrupted && rc == RETURN_OK && !done)
    {
        tool_error("%s did not answer within %lu hops", (LONG)host, maxttl);
        rc = RETURN_WARN;
    }

    if (sock >= 0)
        (VOID)tool_sock_close(sb, sock);

    CloseLibrary(sb);
    FreeArgs(rda);

    if (interrupted)
    {
        tool_fault(ERROR_BREAK);
        return RETURN_WARN;
    }

    return (int)rc;
}
