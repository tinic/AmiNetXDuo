/*
 * The frontmost screen, served live down a WebSocket.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AMINETXDUO_HTTPFB_H
#define AMINETXDUO_HTTPFB_H

#define HTTP_FB_TILE_W      16
#define HTTP_FB_TILE_H      16

/* A control frame to send back: ten bytes of header and 125 of payload, the
   same ceiling httpterm.c gives its own. */
#define HTTP_FB_CTL         136

BOOL http_fb_open(VOID);
VOID http_fb_close(VOID);

BOOL http_fb_enabled(VOID);

/*
 * Whether a viewer is holding a mouse button down on the guest right now.
 * Must be checked before logging: Intuition holds the screen's layer lock for
 * the whole of a drag, so a `-v` line written meanwhile deadlocks this task.
 */
BOOL http_fb_buttons_held(VOID);

/* Why the last thing that failed did.  Never NULL, and "" when nothing has. */
const char *http_fb_fault(VOID);

/* What the screen was when http_fb_open() looked at it, for the banner.  All
   three are 0 when there was no screen to look at; ask http_fb_screenless()
   rather than reading a zero as a size. */
VOID http_fb_geometry(UWORD *w, UWORD *h, UWORD *depth);

BOOL http_fb_screenless(VOID);

/* Nobody is holding it. */
BOOL http_fb_available(VOID);

/*
 * Take it.  `first` is whatever the client pipelined behind the request head,
 * which is already the first frames.  FALSE having filled http_fb_fault() and
 * having freed whatever it had taken.
 */
BOOL http_fb_start(struct Library *sb, LONG sock,
                   const UBYTE *first, ULONG first_len, ULONG now);

/* The geometry selected by the current session, which may differ from the
   startup banner after a screen-mode or front-screen change. */
BOOL http_fb_session_geometry(UWORD *w, UWORD *h, UWORD *depth);

/* Give it back.  Safe to call when there is no session. */
VOID http_fb_stop(VOID);

BOOL http_fb_wants_write(VOID);
/* Microseconds the server may sleep before the console has work of its own;
   0 = now.  The socket wakes it earlier. */
ULONG http_fb_wait_micros(VOID);
/* The next http_fb_slice() has something to produce right away: a word, a
   band of a pass in flight or a pass that is due, with nothing waiting for
   the socket.  The server polls rather than sleeps while this holds. */
BOOL http_fb_ready(VOID);
/* The signal a clipboard change wakes the server with; 0 when none. */
ULONG http_fb_sigmask(VOID);

/* One pass each.  Each returns FALSE when the session is finished with. */
BOOL http_fb_read(ULONG now);
BOOL http_fb_slice(ULONG now);
BOOL http_fb_write(ULONG now);
BOOL http_fb_idle(ULONG now, ULONG timeout);

/* The same rule http_fb_idle() ends a session on, with no side effect, so a
   second viewer can find out whether the one holding it still answers. */
BOOL http_fb_stale(ULONG now, ULONG timeout);

/* Take the session off its client: a close frame with a reason first, best
   effort, then the caller closes the connection. */
VOID http_fb_evict(UWORD code);

/* The close code the session ended with, for the log. */
UWORD http_fb_why(VOID);

/*
 * What the session cost, for the log when it ends.  Ticks are fiftieths and
 * are what the guest can measure: `grab` is the locked copy out of chip RAM
 * and `encode` is the delta over it, and the two together are the slice.
 */
VOID http_fb_stats(ULONG *frames, ULONG *bytes, ULONG *grab_ticks,
                   ULONG *encode_ticks);

/* ------------------------------------------------------------ /screen.png */

#define HTTP_FB_SHOT_INDEXED    3U      /* HTTP_PNG_INDEXED                 */
#define HTTP_FB_SHOT_RGB        2U      /* HTTP_PNG_RGB                     */

/* What the front screen is, for a picture of it.  `pal` is 3 * colours bytes
   for an indexed one and valid until http_fb_shot_end(). */
typedef struct HttpFbShot
{
    UWORD        width;
    UWORD        height;
    UWORD        depth;
    UBYTE        format;        /* RFB_FMT_                                 */
    UBYTE        type;          /* HTTP_FB_SHOT_                            */
    UWORD        colours;       /* PLTE entries; 0 for RGB                  */
    const UBYTE *pal;
} HttpFbShot;

/* Looks at the front screen and lets it go again.  FALSE with
   http_fb_fault() saying why.  Works without -C (for /info), opening the
   libraries until http_fb_shot_end(). */
BOOL http_fb_shot_begin(HttpFbShot *s);

/* `rows` rows from `y0` into dst, `stride` apart, in PNG's packing: `bits`
   a pixel for an indexed picture, 3 bytes for RGB.  The screen is held only
   inside this call.  FALSE when it changed or went away since begin. */
BOOL http_fb_shot_rows(UWORD y0, UWORD rows, UBYTE *dst, ULONG stride,
                       UBYTE bits);

VOID http_fb_shot_end(VOID);

/* ----------------------------------------------------------------- /input */

/* input.device is open: -C was given and it opened. */
BOOL http_fb_input_ready(VOID);
/* A key pressed and released, a rawkey code and IEQUALIFIER_ bits. */
VOID http_fb_input_key(UWORD raw, UWORD qual);
/* Text through the current keymap, `qual` added to every stroke: the
   keystrokes, -1 when a character has no key. */
LONG http_fb_input_text(const char *text, ULONG len, UWORD qual);
/* A left or right click at screen pixel (x, y).  FALSE with no screen. */
BOOL http_fb_input_click(LONG x, LONG y, BOOL right);
/* keymap.library, if /input opened it. */
VOID http_fb_input_close(VOID);

#endif /* AMINETXDUO_HTTPFB_H */
