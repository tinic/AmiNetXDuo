/* The frontmost screen down a WebSocket.  See httpfb.h.
 * SPDX-License-Identifier: MIT
 */

#include "tools.h"
#include "tool_reboot.h"
#include "toolsock.h"
#include "httpws.h"
#include "httpfb.h"
#include "httprtg.h"
#include "httpzz.h"
#include "clipftxt.h"
#include "httppath.h"          /* the codeset names use, for the clipboard */

#include "aminetxduo/rfb_encode.h"
#include "aminetxduo/rfb_words.h"

#include <devices/clipboard.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <dos/dosextens.h>
#include <exec/io.h>
#include <exec/memory.h>
#include <graphics/displayinfo.h>
#include <graphics/gfx.h>
#include <graphics/gfxbase.h>
#include <graphics/layers.h>
#include <graphics/modeid.h>
#include <graphics/view.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <intuition/preferences.h>
#include <intuition/screens.h>
#include <prefs/pointer.h>
#include <utility/hooks.h>

#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/keymap.h>

#define FB_MAX_DEPTH        RFB_MAX_DEPTH
#define FB_MAX_COLOURS      (1U << FB_MAX_DEPTH)

/* The encoder's shipping configuration.  RFB_F_INTERLEAVED is added at run
   time, in fb_take_buffers(), because the encoder reads the bitplanes where
   they lie and the layout it is told about has to be the layout they are in. */
#define FB_FLAGS    (RFB_F_BASELINE | RFB_F_COPYRECT | RFB_F_SCROLL_ADAPTIVE)

/* The most a text frame from a viewer can be worth reading.  Every word in the
   vocabulary is a keyword and at most three small numbers. */
#define FB_WORD_MAX         48

/* How often the session says what it is costing, in frames. */
#define FB_STAT_EVERY       32

/* The floor between grabs, in fiftieths.  A floor rather than a frame rate: the
   point past which grabbing again cannot produce anything a viewer can see.
   Measured from where a pass BEGAN and not from where it ended, so a pass that
   already took a fiftieth has served it.  Charged after the pass it was a flat
   20 ms the pass could not work off, and a cheaper pass then bought idle
   instead of a sooner frame: 24% of a 75% cap, with the latency to match. */
#define FB_GRAB_FLOOR       1

/* The share of the machine this may take, as the divisor of the idle owed after
   a frame: a frame costing T ticks is followed by at least T/3 of nothing, so
   the console settles at 75%.  Enforced against measured cost, not a rate. */
#define FB_IDLE_DIVISOR     3

/* How much idle the duty accounting may bank, in fiftieths.  FB_GRAB_FLOOR can
   hand back more idle than the share owes, and that has to be credited or the
   console never notices it is already under its cap.  Bounded, because a
   session that sat still for a minute must not then run flat out. */
#define FB_IDLE_BANK        2

/* A screen nobody is drawing on is read back and compared all the same, and
   on a card that is the whole pass: 1280x720x16 on a 25 MHz 68030 is 0.2 s of
   readback and 0.25 s of compare to find nothing, which at the share above is
   72% of the machine spent looking at a still picture.  So a pass that found
   nothing is followed by more idle than the share asks: its own cost times
   the number of empty passes in a row, up to FB_QUIET_MULT passes' worth and
   never more than FB_QUIET_IDLE_MAX fiftieths, so that a program which starts
   drawing is seen within a couple of seconds.  Anything from the viewer --
   a key, a button, the pointer -- ends the backoff at once: what the viewer
   does is what the screen is about to answer. */
#define FB_QUIET_MULT       4
#define FB_QUIET_IDLE_MAX   100

/* ... and a floor on that idle in TIME, because the multiple above is of the
   pass's own cost and says nothing on a machine where a pass is cheap.  An
   A1200 + PiStorm32 (Emu68) reads and compares a 1024x768x8 VideoCore screen
   in 13 ms; four times that is 52 ms, so a still screen was looked at fifteen
   times a second for ever, at 14.6% of the machine (measured 2026-09-18 with
   the probe's fbstat: 286 passes in 26 s, 188 ticks of encode, nothing found
   in any of them).  So the idle after an empty pass is at least
   FB_QUIET_FLOOR fiftieths, doubling with every further empty pass up to
   FB_QUIET_FLOOR_MAX: 60, 120, 240, 480 ms, then half a second -- two looks
   a second at a still screen, 2.6% of that machine, and a program that starts
   drawing is still seen within half a second.  Input from the viewer resets
   the count (fb_write_event) as well as ending the wait, so the pass after a
   key and the ones after it come at the short end of the ladder: what a key
   draws lands within 60 ms of the pass that missed it, not 500. */
#define FB_QUIET_FLOOR      3
#define FB_QUIET_FLOOR_MAX  25
#define FB_QUIET_SMALL      2

/* How often a `refresh` can force a full frame, in fiftieths.  The first ask is
   answered at once; the floor applies to the second and later inside a second,
   so a viewer that asks every frame degrades to one re-sync a second. */
#define FB_RESYNC_FLOOR     50UL

/* How long a run with no screen at all is allowed to last, in fiftieths.  A
   resolution change closes one screen and opens another, and between the two
   Intuition's screen list is empty: a moment to wait through, not an error. */
#define FB_GONE_GRACE       500UL

struct GfxBase       *GfxBase;
struct IntuitionBase *IntuitionBase;

/* What the header says and what the copy loop needs.  row_stride and row_bytes
   differ only on an interleaved bitmap, where BytesPerRow spans every plane. */
typedef struct FbGeometry
{
    UWORD width;
    UWORD height;
    UWORD depth;
    UWORD row_bytes;
    ULONG row_stride;
    ULONG frame_bytes;
    UWORD interleaved;      /* BMF_INTERLEAVED, as the BitMap reported it */
    /* What a pixel is, as one of the RFB_FMT_ values.  PLANAR, HAM6, HAM8 and
       EHB are the same planes at the same stride and differ only in how long
       `pal` is; the chunky ones come through fb_stage, not the bitplanes. */
    UWORD format;
} FbGeometry;

/* ------------------------------------------------------------- the module -- */

static BOOL fb_on;
static char fb_why[200];

static FbGeometry fb_open_geom;

/* TRUE when -C started on a machine that had no screen open at all.  Not a
   failure: http_fb_start() reads the front screen again per session, so the
   console starts working by itself when Workbench arrives. */
static BOOL fb_open_screenless;

/* ------------------------------------------------------------ the session -- */

static BOOL            fb_live;
static struct Library *fb_sb;
static LONG            fb_sock = -1;

static HttpWsIn        fb_in;
static UBYTE           fb_ctl[HTTP_FB_CTL];
static UWORD           fb_ctl_n;
static UWORD           fb_ctl_at;
static UBYTE           fb_pinged;
static UBYTE           fb_closing;
static UWORD           fb_close_code;
static ULONG           fb_progress;

static char            fb_word[FB_WORD_MAX + 1];
static UWORD           fb_word_n;
static UBYTE           fb_word_over;    /* the message is longer than is read  */

/* Why the last geometry was refused, for the close frame.  It points either at
   a string literal or at fb_why, which is filled by the same call that sets
   this and read by the close frame in the same pass. */
static const char     *fb_refuse_why;

static FbGeometry      fb_geom;
static rfb_geom        fb_rg;
static rfb_encoder     fb_enc;
static rfb_scroll_cfg  fb_cfg;
static rfb_u32         fb_flags;        /* FB_FLAGS, plus the layout's own */

static UBYTE          *fb_shadow;
static UBYTE          *fb_scratch;
static UBYTE          *fb_tx;
/* Where a card's screen lands before it is encoded.  A card cannot be compared
   in place, because the compare would itself be the readback, so the screen is
   fetched whole once a frame into Fast RAM and the encoder reads that. */
static UBYTE          *fb_stage;
static ULONG           fb_stage_len;
/* Whether the pass in flight took the whole frame at its first band.  It does
   that only when the encoder is going to look for a scroll, because the probe
   samples rows the height of the screen; every other pass reads the band it is
   about to encode and nothing else.  See fb_grab_frame(). */
static UBYTE           fb_stage_whole;
static ULONG           fb_shadow_len;
static ULONG           fb_scratch_len;
static ULONG           fb_tx_cap;
static ULONG           fb_tx_len;
static ULONG           fb_tx_sent;

static UBYTE           fb_pal[3U * FB_MAX_COLOURS];
static UBYTE           fb_want_geom;
static UBYTE           fb_want_pal;
static UBYTE           fb_want_stat;

/* httprtg.c has measured this screen's readback routes and picked one.  Cleared
   with the buffers, so a screen change re-probes. */
static UBYTE           fb_rtg_ready;
static UBYTE           fb_want_rtg;

static ULONG           fb_next_tick;

/* The duty cycle, in ticks.  fb_frame_t0 is when the work for the frame in
   flight began, which is the grab and not the send, and is 0 when no frame is
   in flight: a tick of 0 is nudged to 1 by its writer, as fb_next_tick's is. */
static ULONG           fb_frame_t0;
static ULONG           fb_busy_ticks;

/* And how much idle has actually been handed back on account of it, so the
   share is enforced against the session's totals and not against whatever the
   last band happened to round to. */
static ULONG           fb_idle_given;

/* Which tile row the next band starts at; 0 means the next pass begins a fresh
   screen.  Producing a band at a time puts the server's read back on the path
   between them, at five bytes of message header per band. */
static UWORD           fb_band_ty0;

/* Whether the band just produced closed a screen pass.  Only that one counts
   a frame, so the frame counter keeps meaning screens and not messages. */
static UBYTE           fb_band_last;

/* What the last complete screen pass cost, in ticks, which is what decides
   whether the next one is worth banding.  Zero until one has finished, so the
   first pass of a session is whole. */
static ULONG           fb_pass_ticks;

/* And what the pass in progress has cost so far, since it is charged a band
   at a time. */
static ULONG           fb_pass_acc;

/* Whether the pass in progress has changed anything at the far end, and how
   many whole passes in a row have not.  See FB_QUIET_MULT. */
static UBYTE           fb_pass_found;
static ULONG           fb_pass_tiles;   /* dirty tiles + copies this pass found */
static UBYTE           fb_quiet;

/* When the pass in flight began, which is what FB_GRAB_FLOOR is measured from.
   Zero between passes; a tick of 0 is nudged to 1 by its writer. */
static ULONG           fb_pass_t0;

/* Tile rows in a band.  Four rows bounds one uninterrupted encode at an eighth
   of a 640x480 screen. */
#ifndef FB_BAND_ROWS
#define FB_BAND_ROWS        4
#endif

/* How expensive a screen pass has to have been for the next one to be banded,
   in fiftieths.  Banding a cheap pass is all cost: a change is only encoded
   when its own band comes round. */
#define FB_BAND_WHEN        2

/* The offload aims each wire message at this many DEFLATED bytes: a cheap
   Workbench frame fits whole and goes in one send (fast), a photo backdrop is
   split into chunks this size so the viewer never falls behind and the socket
   is not stale-closed.  Chosen from the last frame's bytes-per-tile-row. */
#define FB_OFFLOAD_BUDGET   6000UL
#define FB_OFFLOAD_DEFROWS  8UL

/* The fewest and the most bands an input event is chased for.  The event is
   handed to input.device and returns at once, so the character is not on the
   screen yet when the band after it is produced; the band the last change was
   in is read again until one of them carries a change, or until the chase runs
   out.  What it is really bounded by is a screen pass -- chase past that and
   the pass has covered the whole screen anyway -- so the count is the number
   of bands in one, which is what fb_chase_bands() works out.  At four attempts
   fixed, one sample in ten of a 800x600 truecolour screen ran out of chase and
   waited for the pass: 143 ms against 68 ms at the ninetieth percentile. */
#define FB_CHASE_MIN        4
#define FB_CHASE_MAX        32

/* Bands still owed to the input event that arrived, and the tile row the last
   change was seen at.  A Shell echoes a keystroke into the cell its cursor is
   in, which is where the change before it was, so the band that answers a key
   is the band that answered the last one.

   WHY THIS IS NOT A LUXURY.  Without it the answer to a keystroke waits for
   the pass to come round to the band the cursor is in, which is uniform over a
   whole screen pass: the mean is half a pass and the ninetieth percentile is
   nearly all of one.  A 800x600 truecolour pass is a megabyte of card readback
   and the same again of compare, and no amount of making that cheaper turns
   half of it into the 47 ms the requirement asks for. */
static UBYTE           fb_input_left;
static UWORD           fb_hot_ty0;
static UBYTE           fb_hot_have;

/* Bands in one screen pass, which is how many an input event is chased for. */
static UBYTE fb_chase_bands(VOID);

/* The band in flight is a chased one, produced beside the pass rather than as
   part of it.  Read in fb_grab_frame(), which must not answer it out of a
   staging copy taken before the key arrived. */
static UBYTE           fb_band_hot;

/* A resync is a sequence, and asking twice must not restart it: a second
   refresh inside one would re-queue geom and re-clear a shadow the viewer has
   not yet been given a frame from. */
static UBYTE           fb_resync;      /* the sequence is under way        */
static UBYTE           fb_resync_due;  /* asked under the floor, so owed one */
static UBYTE           fb_resync_ever; /* fb_resync_at means something     */
static ULONG           fb_resync_at;   /* when the last one was honoured   */

static ULONG           fb_frames;
static ULONG           fb_bytes;
static ULONG           fb_frame_bytes;      /* wire bytes of the frame in flight */
static ULONG           fb_last_frame_bytes; /* the last complete frame's, for adaptive sizing */
static ULONG           fb_grab_ticks;
static ULONG           fb_encode_ticks;
static ULONG           fb_since_stat;

/* Frames read without the layer lock, because somebody else had it.  Reported
   in `fbstat` so a session that looks torn can be told apart from one that is
   dropping frames. */
static ULONG           fb_torn;

/* Frames a card's screen was not read on because nothing could lock it.  See
   fb_grab_frame().  Reported in `fbstat` as nl=, so that a report of the
   picture stopping has a number behind it. */
static ULONG           fb_nolock;

/* The screen list was empty on the last pass, and when it first was.  See
   FB_GONE_GRACE.  `fb_gone_passes` is reported in `fbstat` as gn=. */
static UBYTE           fb_gone;
static ULONG           fb_gone_at;
static ULONG           fb_gone_passes;

/* A `reset` arrived and the machine goes as soon as the close frame telling
   the viewer so has been handed to the socket.  See tool_reboot(). */
static UBYTE           fb_reset;

/* Set once a session when the console screen is on a ZZ9000 with the encode
   offload available: the card reads its own framebuffer and runs the RFB
   encoder, so the host reads nothing back.  Cleared for the rest of a session
   if a band ever fails to offload.  See httpzz.h. */
static BOOL            fb_offload;

/* What the card's last band held beyond an empty frame (the four-byte header
   and END).  The host encoder's counters do not move while the card encodes,
   so this is what the still-screen backoff reads instead. */
#define FB_OFFLOAD_EMPTY    5L
#define FB_OFFLOAD_SMALL    64L
static LONG            fb_zz_extra;

/* Defined below fb_grab_frame(); forward-declared for the offload fallback,
   which drops the host encoder's shadow so its first frame after taking over
   is a full one. */
static VOID fb_forget_shadow(VOID);

/* ------------------------------------------------------------------ input -- */

/* input.device, opened with -C and held for the server's life.  One port, one
   request and one event, taken once.  The event is static because io_Data
   points at it while DoIO() runs and a Shell command has 4 KB of stack. */
static struct MsgPort   *fb_in_port;
static struct IOStdReq  *fb_in_req;
static BOOL              fb_in_open;
static struct InputEvent fb_event;

/* ie_X and ie_Y are not screen pixels: IECLASS_POINTERPOS carries mouse units,
   and the conversion is ticks-per-pixel over ticks-per-mouse-unit.  Both come
   from the display database; the mode bits cannot answer it. */
static UWORD             fb_res_x  = 22;    /* ticks per screen pixel        */
static UWORD             fb_res_y  = 44;
static UWORD             fb_tick_x = 22;    /* ticks per POINTERPOS unit     */
static UWORD             fb_tick_y = 22;
static UWORD             fb_spr_x  = 44;    /* ticks per sprite pixel        */
static UWORD             fb_spr_y  = 44;
static UWORD             fb_pixel_ns = 70;  /* what one screen pixel lasts   */
static ULONG             fb_mode_id  = INVALID_ID;

/* Where the front screen sits in the view, in its own pixels.  They change
   nothing about what is drawn: an injected IECLASS_POINTERPOS is a position in
   the view, so a dragged screen's row 0 is not the view's row 0. */
static WORD              fb_left;
static WORD              fb_top;

/* What the far end is holding down, as IEQUALIFIER_ bits.  Intuition reads the
   button state off the qualifier of every RAWMOUSE event, so a button not
   carried in the qualifier of what follows reads as released. */
static UWORD             fb_buttons;

/* ------------------------------------------------------------ diagnostics -- */

static VOID fb_say(const char *text)
{
    ULONG i;

    for (i = 0; i + 1U < sizeof(fb_why) && text[i] != '\0'; i++)
        fb_why[i] = text[i];
    fb_why[i] = '\0';
}

/* Decimal, into a caller's buffer, returning where it ended.  No printf: this
   module builds the same message into a close frame on a 4 KB stack. */
static ULONG fb_put_num(UBYTE *out, ULONG cap, ULONG at, ULONG v)
{
    char  digits[12];
    ULONG n = 0;

    do {
        digits[n++] = (char)('0' + (v % 10UL));
        v /= 10UL;
    } while (v != 0UL);

    while (n > 0UL && at < cap)
        out[at++] = (UBYTE)digits[--n];

    return at;
}

/* One number in a sentence, which is all the reporting here needs beyond a
   fixed string. */
static VOID fb_say3(const char *a, ULONG v, const char *b)
{
    ULONG at = 0;
    ULONG i;

    for (i = 0; a[i] != '\0' && at + 1U < sizeof(fb_why); i++)
        fb_why[at++] = a[i];

    at = fb_put_num((UBYTE *)fb_why, (ULONG)sizeof(fb_why) - 1U, at, v);

    for (i = 0; b[i] != '\0' && at + 1U < sizeof(fb_why); i++)
        fb_why[at++] = b[i];

    fb_why[at] = '\0';
}

const char *http_fb_fault(VOID)
{
    return fb_why;
}

/* The same sentence to the log and to the close frame.  Every refusal goes
   through one of these two. */
static VOID fb_refuse(const char *text)
{
    fb_say(text);
    fb_refuse_why = fb_why;
}

static VOID fb_refuse3(const char *a, ULONG v, const char *b)
{
    fb_say3(a, v, b);
    fb_refuse_why = fb_why;
}

/* ---------------------------------------------------------------- the clock */

/* Monotonic fiftieths derived from DateStamp.  Including ds_Days removes the
   artificial midnight reset; accumulating only forward deltas also makes an
   SNTP or manual backward correction cost one zero-length interval instead of
   leaving a console waiting for the old wall clock to catch up.  Both the
   wall value and the result may wrap naturally as ULONGs. */
static ULONG fb_ticks(VOID)
{
    static ULONG last;
    static ULONG ticks = 1UL;           /* 0 is a sentinel in the caller */
    static UBYTE started;
    struct DateStamp ds;
    ULONG            wall;
    LONG             delta;

    (VOID)DateStamp(&ds);
    wall = (ULONG)ds.ds_Days * 4320000UL +
           (ULONG)ds.ds_Minute * 3000UL + (ULONG)ds.ds_Tick;

    if (!started)
    {
        last    = wall;
        started = 1;
        return ticks;
    }

    delta = (LONG)(wall - last);
    last  = wall;
    if (delta > 0L)
        ticks += (ULONG)delta;

    return ticks;
}

/* ---------------------------------------------------------------- library -- */

static BOOL fb_open_libraries(VOID)
{
    GfxBase = (struct GfxBase *)
        OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    IntuitionBase = (struct IntuitionBase *)
        OpenLibrary((CONST_STRPTR)"intuition.library", 39);

    /* Neither is required and neither is an error: what this decides is only
       whether an RTG screen in front can be read at all. */
    (VOID)http_rtg_open();

    if (GfxBase != NULL && IntuitionBase != NULL)
        return TRUE;

    fb_say("requires Kickstart 3.0 (V39)");
    return FALSE;
}

static VOID fb_close_libraries(VOID)
{
    http_rtg_close();

    if (IntuitionBase != NULL)
    {
        CloseLibrary((struct Library *)IntuitionBase);
        IntuitionBase = NULL;
    }
    if (GfxBase != NULL)
    {
        CloseLibrary((struct Library *)GfxBase);
        GfxBase = NULL;
    }
}

/* --------------------------------------------------- which screen is front -- */

/* TRUE when `sc` is still one of Intuition's screens.  The caller must hold
   LockIBase(): CloseScreen() takes IntuitionBase to unlink a screen before it
   frees it, so one found under that lock cannot be freed while it is held. */
static BOOL fb_listed(struct Screen *sc)
{
    struct Screen *s;

    for (s = IntuitionBase->FirstScreen; s != NULL; s = s->NextScreen)
    {
        if (s == sc)
            return TRUE;
    }

    return FALSE;
}

/* The frontmost screen, locked when a lock is available.  FirstScreen is read
   under LockIBase() and the lock dropped at once, since Intuition is blocked
   while it is held.  A screen that is not public comes back unlocked. */
static struct Screen *fb_lock_front(BOOL *pub)
{
    /* Static for the reason every buffer in this file is: a Shell command has
       4 KB of stack and MAXPUBSCREENNAME is 139 of them. */
    static char           name[MAXPUBSCREENNAME + 1];
    struct List          *list;
    struct PubScreenNode *node;
    struct Screen        *front;
    struct Screen        *got;
    ULONG                 ilock;
    UWORD                 i;
    BOOL                  named = FALSE;

    *pub = FALSE;

    ilock = LockIBase(0);
    front = IntuitionBase->FirstScreen;
    UnlockIBase(ilock);

    if (front == NULL)
        return NULL;

    list = LockPubScreenList();
    if (list != NULL)
    {
        for (node = (struct PubScreenNode *)list->lh_Head;
             node->psn_Node.ln_Succ != NULL;
             node = (struct PubScreenNode *)node->psn_Node.ln_Succ)
        {
            if (node->psn_Screen != front || node->psn_Node.ln_Name == NULL)
                continue;

            for (i = 0; i < (UWORD)MAXPUBSCREENNAME &&
                        node->psn_Node.ln_Name[i] != '\0'; i++)
                name[i] = node->psn_Node.ln_Name[i];
            name[i] = '\0';
            named = TRUE;
            break;
        }
        UnlockPubScreenList();
    }

    if (named)
    {
        got = LockPubScreen((CONST_STRPTR)name);

        if (got == front)
        {
            *pub = TRUE;
            return front;
        }

        /* The name is now somebody else's screen, so the lock is not a lock on
           the one in front.  Given back, and the front pointer goes out
           unlocked to be re-checked against the screen list. */
        if (got != NULL)
            UnlockPubScreen(NULL, got);
    }

    return front;
}

/* --------------------------------------------------------------- geometry -- */

/* What a screen's bitmap is, or why it is not one that can be read.  Three
   answers: FB_GEOM_UNSURE is a bitmap this could not identify from where it
   was standing, which is not a refusal and must not end a session. */
enum
{
    FB_GEOM_OK = 0,
    FB_GEOM_NO,         /* a bitmap this cannot read, and fb_why says why    */
    FB_GEOM_UNSURE      /* the card that owns it could not be asked from here */
};

static int fb_unsure(VOID)
{
    fb_refuse("front screen: no lock, not planar");
    return FB_GEOM_UNSURE;
}

/* Which of the planar pixel meanings a chipset screen carries.  The answer is
   on the ViewPort and not in the bitmap, so it is read from GetVPModeID() with
   the ViewPort's Modes word as the fallback.  Never inferred from the depth. */
static UWORD fb_planar_format(struct ViewPort *vp, ULONG depth)
{
    ULONG id;
    ULONG modes;

    if (vp == NULL)
        return (UWORD)RFB_FMT_PLANAR;

    id    = GetVPModeID(vp);
    modes = (id != (ULONG)INVALID_ID) ? id : (ULONG)(UWORD)vp->Modes;

    if ((modes & HAM_KEY) != 0UL)
    {
        if (depth == 6UL)
            return (UWORD)RFB_FMT_HAM6;
        if (depth == 8UL)
            return (UWORD)RFB_FMT_HAM8;
        return (UWORD)RFB_FMT_PLANAR;
    }

    if ((modes & EXTRAHALFBRITE_KEY) != 0UL && depth == 6UL)
        return (UWORD)RFB_FMT_EHB;

    return (UWORD)RFB_FMT_PLANAR;
}

static int fb_geometry_of(struct BitMap *bm, struct ViewPort *vp,
                          FbGeometry *g, BOOL may_ask_rtg)
{
    ULONG flags;
    ULONG depth;
    ULONG width;
    ULONG height;
    ULONG stride;
    UWORD plane;
    BOOL  blind;

    /* Cleared here, so a refusal from an earlier screen is never the sentence
       a later one closes with. */
    fb_refuse_why = NULL;

    if (bm == NULL)
    {
        fb_refuse("the front screen has no bitmap");
        return FB_GEOM_NO;
    }

    /* The card is asked before BMF_STANDARD is read, because a Picasso96 or
       CyberGraphX bitmap can carry that flag too.  `may_ask_rtg` is FALSE on
       the pass under LockIBase(), a screen that is not public: no call that
       takes a lock may be made there.  Picasso96 still answers by attribute,
       which takes none, so a private Picasso96 screen is described and then
       read by http_rtg_read_private(). */
    if ((may_ask_rtg && http_rtg_owns(bm)) ||
        (!may_ask_rtg && http_rtg_owns_p96(bm)))
    {
        HttpRtgScreen rs;
        const char   *why = NULL;

        if (!http_rtg_describe(bm, (UWORD)(vp != NULL ? vp->DWidth : 0),
                               &rs, &why))
        {
            fb_refuse((why != NULL) ? why
                                    : "front screen: unreadable RTG screen");
            return FB_GEOM_NO;
        }

        /* The staging buffer's row, and therefore the tile grid's.  Not the
           card's own stride, which is only valid while the bitmap is locked,
           and rounded up to a longword for the encoder's compare. */
        g->interleaved = 0;
        g->width       = rs.width;
        g->height      = rs.height;

        if (rs.bpp == 2)
        {
            g->format = RFB_FMT_RGB565;
            g->depth  = RFB_RGB565_DEPTH;
        }
        else
        {
            g->format = RFB_FMT_CLUT8;
            g->depth  = 8;
        }

        g->row_bytes   = (UWORD)((((ULONG)rs.width * rs.bpp) + 3UL) & ~3UL);
        g->row_stride  = (ULONG)g->row_bytes;
        g->frame_bytes = (ULONG)g->row_bytes * (ULONG)g->height;
        return FB_GEOM_OK;
    }

    /* Whether a refusal below is a finding or a guess.  Without the two calls
       above, a card's bitmap fails every planar test for reasons that say
       nothing about whether it can be read, so a blind refusal is UNSURE. */
    blind = (BOOL)(!may_ask_rtg && http_rtg_present());

    flags  = GetBitMapAttr(bm, BMA_FLAGS);
    depth  = GetBitMapAttr(bm, BMA_DEPTH);
    width  = GetBitMapAttr(bm, BMA_WIDTH);
    height = GetBitMapAttr(bm, BMA_HEIGHT);

    if ((flags & BMF_STANDARD) == 0)
    {
        if (blind)
            return fb_unsure();

        fb_refuse(http_rtg_present()
                  ? "front screen: not planar, not claimed by Picasso96 or "
                    "CyberGraphX"
                  : "front screen: not planar, no Picasso96API.library or "
                    "cybergraphics.library");
        return FB_GEOM_NO;
    }

    g->format = RFB_FMT_PLANAR;

    if (depth < 1 || depth > FB_MAX_DEPTH)
    {
        if (blind)
            return fb_unsure();

        fb_refuse3("front screen: ", depth, " planes, 1 to 8 supported");
        return FB_GEOM_NO;
    }

    if (width < 1 || width > 65535 || height < 1 || height > 65535)
    {
        if (blind)
            return fb_unsure();

        fb_refuse("the front screen does not fit the wire format");
        return FB_GEOM_NO;
    }

    stride = (ULONG)(UWORD)bm->BytesPerRow;

    /* An interleaved bitmap's BytesPerRow spans every plane, so that is the
       stride from one row to the next in a plane, and a plane's row is that
       divided by the depth.  A non-interleaved one has the two equal. */
    g->interleaved = (UWORD)(((flags & BMF_INTERLEAVED) != 0) ? 1 : 0);

    if (g->interleaved)
    {
        if (stride == 0 || (stride % depth) != 0)
        {
            if (blind)
                return fb_unsure();

            fb_refuse3("interleaved bitmap: BytesPerRow=", stride,
                       " not a multiple of depth");
            return FB_GEOM_NO;
        }
        g->row_bytes = (UWORD)(stride / depth);
    }
    else
    {
        g->row_bytes = (UWORD)stride;
    }

    if ((ULONG)g->row_bytes * 8UL < width)
    {
        if (blind)
            return fb_unsure();

        fb_refuse3("bitmap: BytesPerRow=", (ULONG)g->row_bytes,
                   " too small for width");
        return FB_GEOM_NO;
    }

    for (plane = 0; plane < (UWORD)depth; plane++)
    {
        if (bm->Planes[plane] == NULL)
        {
            if (blind)
                return fb_unsure();

            fb_refuse3("bitplane ", (ULONG)plane, " is not allocated");
            return FB_GEOM_NO;
        }
    }

    /* BMA_WIDTH answers for the allocation, which a planar screen rounds up
       to 16, so a 1368-wide screen sits in a 1376-wide bitmap and the last
       8 columns are not the screen's. */
    if (vp != NULL && vp->DWidth > 0 && (ULONG)vp->DWidth < width)
        width = (ULONG)vp->DWidth;

    g->width       = (UWORD)width;
    g->height      = (UWORD)height;
    g->depth       = (UWORD)depth;
    g->row_stride  = stride;
    g->frame_bytes = (ULONG)g->row_bytes * (ULONG)g->height * depth;

    /* Last, because it needs the depth the checks above have settled.  It
       changes nothing measured here, only what the receiver is told to make
       of it. */
    g->format = fb_planar_format(vp, depth);

    return FB_GEOM_OK;
}

static BOOL fb_geometry_same(const FbGeometry *a, const FbGeometry *b)
{
    return (BOOL)(a->width == b->width && a->height == b->height &&
                  a->depth == b->depth && a->row_bytes == b->row_bytes &&
                  a->row_stride == b->row_stride &&
                  a->interleaved == b->interleaved &&
                  a->format == b->format);
}

VOID http_fb_geometry(UWORD *w, UWORD *h, UWORD *depth)
{
    if (w != NULL)     *w = fb_open_geom.width;
    if (h != NULL)     *h = fb_open_geom.height;
    if (depth != NULL) *depth = fb_open_geom.depth;
}

BOOL http_fb_screenless(VOID)
{
    return fb_open_screenless;
}

/* ---------------------------------------------------------------- palette -- */

/* How many colours this screen's `pal` word carries, and 0 when it has none.
   Asked of rfb_pal_colours() rather than computed here, because 1 << depth is
   right on a plain planar screen and on nothing else. */
static ULONG fb_colours(const FbGeometry *g)
{
    rfb_geom q;

    memset(&q, 0, sizeof(q));
    q.depth  = (rfb_u8)g->depth;
    q.format = (rfb_u8)g->format;

    return (ULONG)rfb_pal_colours(&q);
}

/* 3 * `colours` bytes whatever the ColorMap holds; a shorter map leaves the
   tail black rather than shortening the word.  TRUE when it changed, which is
   what decides whether a `pal` word goes out. */
static BOOL fb_read_palette(struct ColorMap *cm, ULONG colours, UBYTE *pal)
{
    /* Static rather than automatic: 768 bytes at depth 8, and a Shell command
       has 4 KB of stack for everything httpd already has on it. */
    static UBYTE fresh[3U * FB_MAX_COLOURS];
    ULONG have    = (cm != NULL) ? (ULONG)cm->Count : 0;
    ULONG first;
    ULONG i;
    BOOL  moved = FALSE;

    /* A truecolour screen has no palette, so there is nothing to compare and
       nothing ever moves.  Answering FALSE here is what keeps the `pal` word
       off the wire for the whole session. */
    if (colours == 0UL)
        return FALSE;
    if (colours > FB_MAX_COLOURS)
        colours = FB_MAX_COLOURS;

    memset(fresh, 0, (size_t)(3UL * colours));

    if (have > colours)
        have = colours;

    for (first = 0; first < have; first += 16)
    {
        ULONG table[3 * 16];
        ULONG n = have - first;

        if (n > 16)
            n = 16;

        GetRGB32(cm, first, n, table);

        for (i = 0; i < n; i++)
        {
            fresh[(first + i) * 3 + 0] = (UBYTE)(table[i * 3 + 0] >> 24);
            fresh[(first + i) * 3 + 1] = (UBYTE)(table[i * 3 + 1] >> 24);
            fresh[(first + i) * 3 + 2] = (UBYTE)(table[i * 3 + 2] >> 24);
        }
    }

    for (i = 0; i < 3UL * colours; i++)
    {
        if (pal[i] != fresh[i])
        {
            moved = TRUE;
            pal[i] = fresh[i];
        }
    }

    return moved;
}

/* ---------------------------------------------------------- the pointer -- */

/* The mouse pointer is a sprite, so it is in no frame, and the one on screen
   cannot be read back: SetWindowPointer() leaves struct Window's Pointer
   fields stale and pointerclass answers no OM_GET.  So the prefs are read. */

/* An IFF PREF file for a pointer is a few hundred bytes.  This is room for a
   64x64 four-plane pointer twice over and then some.  Static, for the reason
   every buffer in this file is: a Shell command has 4 KB of stack. */
#define FB_PREFS_MAX        8192U

/* struct PointerPrefs, up to its colour table, as it is on disk. */
#define PP_WHICH            16
#define PP_SIZE             18
#define PP_WIDTH            20
#define PP_HEIGHT           22
#define PP_DEPTH            24
#define PP_YSIZE            26
#define PP_X                28
#define PP_Y                30
#define PP_HEAD             32

typedef struct FbPointer
{
    UWORD width;
    UWORD height;
    UWORD depth;
    UWORD row_bytes;
    UWORD x_scale;
    UWORD y_scale;
    WORD  hot_x;
    WORD  hot_y;
    ULONG bits_len;
    UBYTE rgb[3U * RFB_PTR_MAX_COLOURS];
    UBYTE bits[RFB_PTR_MAX_BITS];
} FbPointer;

static FbPointer fb_ptr;        /* what the viewer was last told  */
static UBYTE     fb_ptr_have;   /* fb_ptr holds something         */
static UBYTE     fb_want_ptr;   /* a `ptr` word is queued         */
static ULONG     fb_ptr_next;   /* when to look at the prefs again */

/* How often the preferences are re-read, in fiftieths.  Looking means three DOS
   calls on the one task that also serves every connection. */
#define FB_PTR_EVERY        50UL

/* Big-endian, out of a byte buffer, because that is how the file is and
   nothing here can assume the reader's alignment. */
static UWORD fb_be16(const UBYTE *p)
{
    return (UWORD)(((UWORD)p[0] << 8) | p[1]);
}

static ULONG fb_be32(const UBYTE *p)
{
    return ((ULONG)p[0] << 24) | ((ULONG)p[1] << 16) |
           ((ULONG)p[2] << 8) | p[3];
}

/* The four numbers the display database has and the mode bits do not, each a
   ratio of two lengths in ticks.  Re-read only when the mode changes; the
   screen's position in the view is re-read every time. */
static VOID fb_display_units(struct Screen *sc)
{
    struct DisplayInfo di;
    struct MonitorInfo mi;
    ULONG              id;
    UWORD              modes;
    BOOL               have_disp = FALSE;

    fb_left = sc->LeftEdge;
    fb_top  = sc->TopEdge;

    id = GetVPModeID(&sc->ViewPort);
    if (id != (ULONG)INVALID_ID && id == fb_mode_id)
        return;

    fb_mode_id = id;
    modes      = (UWORD)sc->ViewPort.Modes;

    /* The mode bits, which are what is left when there is no database entry to
       ask.  Right for PAL and NTSC. */
    if ((modes & SUPERHIRES) != 0)
    {
        fb_res_x    = 11;
        fb_pixel_ns = 35;
    }
    else if ((modes & HIRES) != 0)
    {
        fb_res_x    = 22;
        fb_pixel_ns = 70;
    }
    else
    {
        fb_res_x    = 44;
        fb_pixel_ns = 140;
    }
    fb_res_y  = (UWORD)(((modes & LACE) != 0) ? 22 : 44);
    fb_spr_x  = (UWORD)(fb_res_x * 2U);
    fb_spr_y  = fb_res_y;
    fb_tick_x = 22;
    fb_tick_y = 22;

    if (id == (ULONG)INVALID_ID)
        return;

    /* A short answer is not a failure.  GetDisplayInfoData() fills what the
       database record holds, which is 48 bytes of a struct that is longer than
       that, so the fields are checked over a struct zeroed first. */
    memset(&di, 0, sizeof(di));
    memset(&mi, 0, sizeof(mi));

    if (GetDisplayInfoData(NULL, (UBYTE *)&di, sizeof(di), DTAG_DISP, id) > 0 &&
        di.Resolution.x > 0 && di.Resolution.y > 0)
    {
        have_disp    = TRUE;
        fb_res_x    = (UWORD)di.Resolution.x;
        fb_res_y    = (UWORD)di.Resolution.y;
        if (di.PixelSpeed > 0)
            fb_pixel_ns = (UWORD)di.PixelSpeed;
        if (di.SpriteResolution.x > 0 && di.SpriteResolution.y > 0)
        {
            fb_spr_x = (UWORD)di.SpriteResolution.x;
            fb_spr_y = (UWORD)di.SpriteResolution.y;
        }
    }

    /* The two halves of the position must come from the same place, so a mode
       with no record of its own keeps the pair that was there before. */
    if (!have_disp)
        return;

    if (GetDisplayInfoData(NULL, (UBYTE *)&mi, sizeof(mi), DTAG_MNTR, id) > 0 &&
        mi.MouseTicks.x > 0 && mi.MouseTicks.y > 0)
    {
        fb_tick_x = (UWORD)mi.MouseTicks.x;
        fb_tick_y = (UWORD)mi.MouseTicks.y;
        return;
    }

    switch (id & MONITOR_ID_MASK)
    {
    case NTSC_MONITOR_ID:
    case DBLNTSC_MONITOR_ID:
        fb_tick_y = 26;
        break;
    case DEFAULT_MONITOR_ID:
    case A2024_MONITOR_ID:
        if ((GfxBase->DisplayFlags & PAL) == 0)
            fb_tick_y = 26;
        break;
    default:
        break;
    }
}

/* How many screen pixels one sprite pixel covers.  Both ratios come off the
   database, in ticks.  A sprite whose resolution was changed is in the V39
   ColorMap instead, in nanoseconds, so it divides the pixel speed. */
static VOID fb_pointer_scale(struct Screen *sc, UWORD *xs, UWORD *ys)
{
    struct ColorMap *cm = sc->ViewPort.ColorMap;
    UWORD            sprite_ns;
    UBYTE            resn = (UBYTE)SPRITERESN_ECS;

    fb_display_units(sc);

    /* On a graphics card the pointer is not a chipset sprite: the RTG driver
       draws the same 16-pixel image a pixel to a pixel, whatever the display
       database says about ticks.  The database said 8 ticks a pixel for a
       1024x768 VideoCore mode under Picasso96 against 44 for the sprite, and
       the viewer drew the arrow five times too wide (A1200 + PiStorm32,
       2026-09-18).  The session's own format says which kind of screen this
       is -- it was read from the bitmap, not the mode -- and only a card's
       bitmap is chunky. */
    if (fb_geom.format == RFB_FMT_CLUT8 || fb_geom.format == RFB_FMT_RGB565)
    {
        *xs = 1;
        *ys = 1;
        return;
    }

    /* Only a V39 ColorMap has the fields.  An older one is an ECS sprite. */
    if (cm != NULL && cm->Type >= (UBYTE)COLORMAP_TYPE_V39)
    {
        resn = cm->SpriteResolution;
        if (resn == (UBYTE)SPRITERESN_DEFAULT)
            resn = cm->SpriteResDefault;
    }

    switch (resn)
    {
    case SPRITERESN_140NS: sprite_ns = 140; break;
    case SPRITERESN_70NS:  sprite_ns = 70;  break;
    case SPRITERESN_35NS:  sprite_ns = 35;  break;
    case SPRITERESN_ECS:
    default:
        sprite_ns = 0;      /* the default sprite: the database has it */
        break;
    }

    if (sprite_ns != 0 && fb_pixel_ns != 0)
        *xs = (UWORD)((sprite_ns >= fb_pixel_ns) ? (sprite_ns / fb_pixel_ns)
                                                 : 1);
    else
        *xs = (UWORD)((fb_spr_x >= fb_res_x) ? (fb_spr_x / fb_res_x) : 1);

    *ys = (UWORD)((fb_spr_y >= fb_res_y) ? (fb_spr_y / fb_res_y) : 1);
}

/* The sprite's own colours: pens 17, 18 and 19, with 16 transparent.  The
   registers carry the live values and are preferred.  Only at depth 2: a
   deeper sprite is an attached pair whose registers cannot be told here. */
static VOID fb_pointer_colours(struct Screen *sc, FbPointer *p)
{
    struct ColorMap *cm = sc->ViewPort.ColorMap;
    ULONG            table[3 * 3];
    ULONG            i;

    if (p->depth != 2 || cm == NULL || (ULONG)cm->Count < 20UL)
        return;

    GetRGB32(cm, 17, 3, table);

    for (i = 0; i < 3UL; i++)
    {
        p->rgb[i * 3 + 0] = (UBYTE)(table[i * 3 + 0] >> 24);
        p->rgb[i * 3 + 1] = (UBYTE)(table[i * 3 + 1] >> 24);
        p->rgb[i * 3 + 2] = (UBYTE)(table[i * 3 + 2] >> 24);
    }
}

/* devs:system-configuration's pointer, through GetPrefs(): a 16x16 two-plane
   sprite.  PointerMatrix is (1 + 16 + 1) word pairs, a control pair, sixteen
   interleaved rows and a terminator, and here is where the planes separate. */
static BOOL fb_pointer_from_prefs(FbPointer *p)
{
    /* Static, because struct Preferences is over 300 bytes and this runs on
       httpd's stack, which is a Shell command's. */
    static struct Preferences prefs;
    UWORD row;

    if (GetPrefs(&prefs, (LONG)sizeof(prefs)) == NULL)
        return FALSE;

    p->width     = 16;
    p->height    = 16;
    p->depth     = 2;
    p->row_bytes = 2;
    p->bits_len  = 2UL * 2UL * 16UL;
    p->hot_x     = (WORD)prefs.XOffset;
    p->hot_y     = (WORD)prefs.YOffset;

    memset(p->bits, 0, (size_t)p->bits_len);

    for (row = 0; row < 16; row++)
    {
        UWORD p0 = prefs.PointerMatrix[2 + row * 2 + 0];
        UWORD p1 = prefs.PointerMatrix[2 + row * 2 + 1];

        p->bits[row * 2 + 0]      = (UBYTE)(p0 >> 8);
        p->bits[row * 2 + 1]      = (UBYTE)p0;
        p->bits[32 + row * 2 + 0] = (UBYTE)(p1 >> 8);
        p->bits[32 + row * 2 + 1] = (UBYTE)p1;
    }

    /* RGB4 to RGB8, by repeating the nibble, so 0xF becomes 0xFF rather than
       0xF0.  0xF0 is a quarter of a step dark on everything and it shows on a
       white pointer. */
    {
        const UWORD c[3] = { prefs.color17, prefs.color18, prefs.color19 };
        ULONG i;

        for (i = 0; i < 3UL; i++)
        {
            UBYTE r = (UBYTE)((c[i] >> 8) & 0x0F);
            UBYTE g = (UBYTE)((c[i] >> 4) & 0x0F);
            UBYTE b = (UBYTE)(c[i] & 0x0F);

            p->rgb[i * 3 + 0] = (UBYTE)(r * 17U);
            p->rgb[i * 3 + 1] = (UBYTE)(g * 17U);
            p->rgb[i * 3 + 2] = (UBYTE)(b * 17U);
        }
    }

    return TRUE;
}

/* ENV:Sys/pointer.prefs, if it is there: an IFF FORM PREF holding one PNTR
   chunk per pointer.  The one wanted is pp_Which == WBP_NORMAL. */
static BOOL fb_pointer_from_env(FbPointer *p)
{
    static UBYTE buf[FB_PREFS_MAX];
    BPTR  fh;
    LONG  got;
    ULONG at;
    BOOL  found = FALSE;

    fh = Open((CONST_STRPTR)"ENV:Sys/pointer.prefs", MODE_OLDFILE);
    if (fh == 0)
        return FALSE;

    got = Read(fh, buf, (LONG)sizeof(buf));
    Close(fh);

    if (got < 12 || memcmp(buf, "FORM", 4) != 0 || memcmp(buf + 8, "PREF", 4) != 0)
        return FALSE;

    at = 12;
    while (at + 8UL <= (ULONG)got && !found)
    {
        ULONG len  = fb_be32(buf + at + 4);
        ULONG body = at + 8UL;

        if (len > (ULONG)got || body + len > (ULONG)got)
            break;                          /* truncated, so take nothing */

        if (memcmp(buf + at, "PNTR", 4) == 0 && len >= (ULONG)PP_HEAD)
        {
            const UBYTE *c = buf + body;

            if (fb_be16(c + PP_WHICH) == (UWORD)WBP_NORMAL)
            {
                UWORD w = fb_be16(c + PP_WIDTH);
                UWORD h = fb_be16(c + PP_HEIGHT);
                UWORD d = fb_be16(c + PP_DEPTH);
                ULONG cols;
                ULONG rb;
                ULONG need;

                if (w == 0U || w > RFB_PTR_MAX_W ||
                    h == 0U || h > RFB_PTR_MAX_H ||
                    d == 0U || d > RFB_PTR_MAX_DEPTH)
                {
                    /* A shape past what the wire carries.  Refused rather than
                       truncated, so the viewer keeps its own arrow instead of
                       drawing half a sprite at the wrong scale. */
                    return FALSE;
                }

                cols = (1UL << d) - 1UL;
                rb   = ((w + 15UL) / 16UL) * 2UL;
                need = (ULONG)PP_HEAD + cols * 3UL + (ULONG)d * rb * h;

                if (len < need)
                    return FALSE;           /* the chunk is shorter than it says */

                p->width     = w;
                p->height    = h;
                p->depth     = d;
                p->row_bytes = (UWORD)rb;
                p->bits_len  = (ULONG)d * rb * h;
                p->hot_x     = (WORD)fb_be16(c + PP_X);
                p->hot_y     = (WORD)fb_be16(c + PP_Y);

                memcpy(p->rgb, c + PP_HEAD, (size_t)(cols * 3UL));
                memcpy(p->bits, c + PP_HEAD + cols * 3UL, (size_t)p->bits_len);
                found = TRUE;
            }
        }

        /* IFF chunks are word aligned. */
        at = body + len + (len & 1UL);
    }

    return found;
}

/* The hotspot, kept inside the sprite.  A hotspot outside the image is not a
   hotspot for anything this draws.  A wrong one costs nothing: a click goes to
   the coordinate the viewer sends, not to where the image was drawn. */
static VOID fb_pointer_hotspot(FbPointer *p)
{
    if (p->hot_x < 0)                       p->hot_x = 0;
    if (p->hot_x > (WORD)(p->width - 1))    p->hot_x = (WORD)(p->width - 1);
    if (p->hot_y < 0)                       p->hot_y = 0;
    if (p->hot_y > (WORD)(p->height - 1))   p->hot_y = (WORD)(p->height - 1);
}

/* The current pointer, whatever it takes.  No screen is touched and nothing is
   locked, because this opens a file and a DOS call must not be made with
   Intuition stopped; the scale and colours are added in fb_pointer_poll(). */
static BOOL fb_pointer_read(FbPointer *p)
{
    memset(p, 0, sizeof(*p));

    if (!fb_pointer_from_env(p) && !fb_pointer_from_prefs(p))
        return FALSE;

    fb_pointer_hotspot(p);
    return TRUE;
}

/* Two pointers are the same picture.  Compared over the fields and the bytes
   rather than with one memcmp of the struct, because the tail of bits[] past
   bits_len is not written and would compare as noise. */
static BOOL fb_pointer_same(const FbPointer *a, const FbPointer *b)
{
    if (a->width != b->width || a->height != b->height ||
        a->depth != b->depth || a->x_scale != b->x_scale ||
        a->y_scale != b->y_scale || a->hot_x != b->hot_x ||
        a->hot_y != b->hot_y || a->bits_len != b->bits_len)
        return FALSE;

    if (memcmp(a->rgb, b->rgb, (size_t)(3UL * ((1UL << a->depth) - 1UL))) != 0)
        return FALSE;

    return (BOOL)(memcmp(a->bits, b->bits, (size_t)a->bits_len) == 0);
}

/* Look again, and queue a word if the picture moved.  The file is read with
   nothing held; the screen is resolved afterwards and only the scale and the
   sprite's live colours come out of it. */
static VOID fb_pointer_poll(ULONG now)
{
    /* Static, and 2 KB of it.  This is the second of these buffers and it does
       not go on a 4 KB stack. */
    static FbPointer fresh;
    struct Screen   *sc;
    ULONG            ilock = 0;
    BOOL             pub;

    if (fb_ptr_next != 0UL && (LONG)(now - fb_ptr_next) < 0L)
        return;

    fb_ptr_next = now + FB_PTR_EVERY;
    if (fb_ptr_next == 0UL)
        fb_ptr_next = 1UL;              /* 0 means it has never looked */

    if (!fb_pointer_read(&fresh))
        return;

    sc = fb_lock_front(&pub);
    if (sc == NULL)
        return;

    if (!pub)
        ilock = LockIBase(0);

    if (pub || fb_listed(sc))
    {
        fb_pointer_scale(sc, &fresh.x_scale, &fresh.y_scale);
        fb_pointer_colours(sc, &fresh);
    }
    else
    {
        fresh.x_scale = 0;              /* refused below */
    }

    if (!pub)
        UnlockIBase(ilock);
    else
        UnlockPubScreen(NULL, sc);

    if (fresh.x_scale == 0)
        return;

    if (fb_ptr_have && fb_pointer_same(&fb_ptr, &fresh))
        return;

    fb_ptr      = fresh;
    fb_ptr_have = 1;
    fb_want_ptr = 1;
}

/* ------------------------------------------------------------------- grab -- */

/* The screen is not copied: the encoder reads the bitplanes where they are,
   without a drawing lock, and reads a tile it decides has changed once into a
   buffer, so the shadow cannot disagree with what the far end was sent. */
static LONG fb_encode_planes(const UBYTE **planes, UBYTE *out, ULONG out_cap,
                             UWORD ty0, UWORD ty1)
{
    return rfb_encode_band(&fb_enc, planes, out, out_cap,
                           (rfb_u16)ty0, (rfb_u16)ty1);
}

enum
{
    FB_GRAB_OK = 0,
    FB_GRAB_GONE,       /* there are no screens at all any more              */
    FB_GRAB_CHANGED,    /* it is not the screen the client was told about   */
    FB_GRAB_REFUSED,    /* a bitmap this cannot read, fb_why says why       */
    FB_GRAB_VANISHED,   /* it closed while it was being resolved            */
    FB_GRAB_UNREADABLE  /* an RTG screen nothing here can safely read       */
};

/* Everything that dereferences the Screen, its BitMap or its ColorMap.  The
   caller holds a public screen lock or LockIBase(), so this must not block and
   must not call Intuition.  What leaves is geometry, palette, units, planes. */
static int fb_examine(struct Screen *sc, const FbGeometry *want,
                      FbGeometry *now, const UBYTE **planes,
                      BOOL *palette_moved, BOOL locked, BOOL pass_start)
{
    UWORD plane;
    int   what;

    what = fb_geometry_of(sc->RastPort.BitMap, &sc->ViewPort, now, locked);

    /* Nothing this pass, rather than the end of the session: the next pass
       resolves the front screen again with the card asked. */
    if (what == FB_GEOM_UNSURE)
        return FB_GRAB_UNREADABLE;

    if (what != FB_GEOM_OK)
        return FB_GRAB_REFUSED;

    if (!fb_geometry_same(want, now))
        return FB_GRAB_CHANGED;

    fb_display_units(sc);

    /* Once a screen pass and not once a band.  A depth-8 ColorMap is sixteen
       GetRGB32() calls, and colours that move mid-pass restart the pass in any
       case, so asking again for every band is the same answer at eight times
       the price.  What it costs is one pass of the old palette under new
       pixels, against a pass that was going to be reissued anyway. */
    *palette_moved = pass_start
                     ? fb_read_palette(sc->ViewPort.ColorMap,
                                       fb_colours(want), fb_pal)
                     : FALSE;

    /* Colours before pixels, and the encode is skipped entirely on the pass
       that finds them moved. */
    if (*palette_moved)
        return FB_GRAB_OK;

    /* A card's pixels are not addressable from here, so they are read in
       fb_grab_frame() where the lock that makes the call safe is still held. */
    if (RFB_FMT_IS_CHUNKY(want->format))
        return FB_GRAB_OK;

    for (plane = 0; plane < want->depth; plane++)
        planes[plane] = (const UBYTE *)sc->RastPort.BitMap->Planes[plane];

    return FB_GRAB_OK;
}

/* One frame into `buf`.  The layer lock is attempted and never waited for: it
   is held for as long as a mouse button is down.  A screen with no public lock
   is read under LockIBase() and never layer-locked -- that pair deadlocks. */
static int fb_grab_frame(const FbGeometry *want, FbGeometry *now,
                         BOOL *palette_moved, UBYTE *out, ULONG out_cap,
                         LONG *encoded, UWORD ty0, UWORD ty1)
{
    struct Screen *sc;
    const UBYTE   *planes[FB_MAX_DEPTH];
    ULONG          ilock = 0;
    int            rc;
    BOOL           pub;
    BOOL           locked = FALSE;

    *palette_moved = FALSE;
    *encoded = -1L;                     /* nothing encoded this pass */

    /* A band after the first of a chunky pass that took the whole frame never
       touches the screen: the fetch holds one moment of it and every band
       encodes that copy.  A pass that read a band at a time goes the long way
       round, because its pixels are not in fb_stage yet.  The planar path has
       no copy at all and holds the screen for each band. */
    if (!fb_offload && ty0 != 0 && RFB_FMT_IS_CHUNKY(want->format) &&
        fb_stage_whole && !fb_band_hot)
    {
        const UBYTE *stage = fb_stage;

        *now = *want;
        *encoded = fb_encode_planes(&stage, out, out_cap, ty0, ty1);
        return FB_GRAB_OK;
    }

    sc = fb_lock_front(&pub);
    if (sc == NULL)
    {
        fb_say("no screens");
        return FB_GRAB_GONE;
    }

    if (!pub)
        ilock = LockIBase(0);

    if (pub || fb_listed(sc))
    {
        rc = fb_examine(sc, want, now, planes, palette_moved, pub,
                        (BOOL)(ty0 == 0));

        /* Only on a screen that is held, and see above for why.  Attempted and
           never waited for, because the lock is held for as long as a mouse
           button is down and this server has one task. */
        if (pub && rc == FB_GRAB_OK && !*palette_moved)
            locked = (BOOL)(AttemptSemaphore(&sc->LayerInfo.Lock) != 0);

        /* On the ZZ9000 the card encodes its own framebuffer, so none of the
           host readback below runs.  fb_examine() above already resolved the
           geometry and palette, so a mode or colour change is still caught
           here; only the pixels stay on the Zynq.  A chunky front screen is
           taken to be the ZZ9000's: v1 targets the single-card A3000. */
        if (rc == FB_GRAB_OK && !*palette_moved && fb_offload)
            goto skip_readback;

        /* A card's screen with no public lock: a game's or a GL library's
           own screen.  The fetch routes below are library calls against the
           RastPort, which must not run under LockIBase(), so this one reads
           the board's memory by attribute instead, under the LockIBase() that
           keeps CloseScreen() out (http_rtg_read_private()).  One band at a
           time and never the whole frame, because Intuition waits for as
           long as the lock is held. */
        if (rc == FB_GRAB_OK && !*palette_moved &&
            RFB_FMT_IS_CHUNKY(want->format) && !pub)
        {
            ULONG top = (ULONG)ty0 * (ULONG)HTTP_FB_TILE_H;
            ULONG bot = (ULONG)ty1 * (ULONG)HTTP_FB_TILE_H;

            if (ty0 == 0)
                fb_stage_whole = 0;
            if (bot > (ULONG)want->height)
                bot = (ULONG)want->height;

            BOOL first = FALSE;

            if (bot <= top ||
                !http_rtg_read_private(sc->RastPort.BitMap, fb_stage,
                                       want->row_stride, want->width,
                                       want->height,
                                       (UBYTE)(want->format == RFB_FMT_CLUT8
                                               ? 1 : 2),
                                       (UWORD)top, (UWORD)(bot - top),
                                       &first))
                rc = FB_GRAB_UNREADABLE;
            else
                planes[0] = fb_stage;
            if (first)
                fb_want_rtg = 1;
            goto skip_readback;
        }

        /* Equal wire geometry does not make two RTG bitmaps interchangeable:
           the readback route and the snapshot offscreen belong to the bitmap
           that was probed.  So that screen change is an attach barrier. */
        if (rc == FB_GRAB_OK && !*palette_moved &&
            RFB_FMT_IS_CHUNKY(want->format) && fb_rtg_ready &&
            !http_rtg_attached_to(sc->RastPort.BitMap))
            fb_rtg_ready = 0;

        /* Attach on the first frame of a bitmap rather than in
           fb_take_buffers(), because the probe is library calls against a
           screen and this is where one is held. */
        if (rc == FB_GRAB_OK && !*palette_moved &&
            RFB_FMT_IS_CHUNKY(want->format) &&
            !fb_rtg_ready)
        {
            fb_rtg_ready = (UBYTE)http_rtg_attach(sc->RastPort.BitMap,
                                                  &sc->RastPort,
                                                  want->width, want->height,
                                                  want->row_stride, fb_stage);
            if (fb_rtg_ready)
                fb_want_rtg = 1;
            else
                rc = FB_GRAB_UNREADABLE;
        }

        /* The fetch itself: whole contiguous rows into Fast RAM, with the
           screen still held.  Everything after this, the compare, the PackBits
           and the socket, runs on the copy. */
        if (rc == FB_GRAB_OK && !*palette_moved &&
            RFB_FMT_IS_CHUNKY(want->format))
        {
            UWORD ry0;
            UWORD rrows;

            /* What the pass needs, decided once at its first band.  The scroll
               probe samples rows the height of the screen, so a pass that is
               going to run it needs the whole frame in one moment; a pass that
               is not needs the band it is about to encode and nothing else.
               At 640x480 truecolour that is 80 KB of Zorro against 600 KB, and
               the band it reads is the one the encode is about to look at
               rather than a copy taken up to a pass ago. */
            if (ty0 == 0)
                fb_stage_whole =
                    (UBYTE)(rfb_scroll_probe_due(&fb_enc) ? 1 : 0);

            /* A chased band reads its own rows whatever the pass decided:
               the point of it is pixels newer than the pass has. */
            if (fb_stage_whole && !fb_band_hot)
            {
                ry0   = 0;
                rrows = want->height;
            }
            else
            {
                ULONG top = (ULONG)ty0 * (ULONG)HTTP_FB_TILE_H;
                ULONG bot = (ULONG)ty1 * (ULONG)HTTP_FB_TILE_H;

                if (bot > (ULONG)want->height)
                    bot = (ULONG)want->height;

                ry0   = (UWORD)top;
                rrows = (UWORD)((bot > top) ? (bot - top) : 0UL);
            }

            if (rrows == 0)
                rc = FB_GRAB_UNREADABLE;
            else if (http_rtg_read(sc->RastPort.BitMap, &sc->RastPort,
                                   fb_stage, ry0, rrows))
                planes[0] = fb_stage;
            else
                rc = FB_GRAB_UNREADABLE;
        }
    }
    else
    {
        /* It closed between being read out of FirstScreen and being looked at.
           Nothing this pass.  The next one resolves the front screen again,
           which by then is whatever is really in front. */
        rc = FB_GRAB_VANISHED;
    }

skip_readback:
    if (!pub)
        UnlockIBase(ilock);

    if (rc == FB_GRAB_OK && !*palette_moved)
    {
        if (!locked && !fb_offload)
            fb_torn++;

        WaitBlit();
        if (fb_offload)
        {
            /* The card holds the delta baseline and the sequence number; the
               host encoder is untouched while the offload runs.  A band the
               card could not encode -- or one wrapped in a wire codec the
               viewer was not told to expect -- ends the offload for the rest
               of the session: the host encoder takes over with a full frame
               (its shadow dropped here) and the viewer's seq-gap recovery
               bridges the one-frame discontinuity. */
            UWORD codec = HTTPZZ_CODEC_NONE;

            *encoded = httpzz_encode(ty0, ty1, out, out_cap, &codec);
            fb_zz_extra = (*encoded > FB_OFFLOAD_EMPTY)
                          ? *encoded - FB_OFFLOAD_EMPTY : 0L;
            if (*encoded < 0L || codec != HTTPZZ_CODEC_NONE)
            {
                /* The card could not encode this band.  Give the offload up
                   for the session and treat this pass as an UNREADABLE one --
                   NOT a negative *encoded, which the caller reads as an encoder
                   failure and closes the socket on.  The next pass runs the
                   host readback + encode; the viewer keeps its picture until
                   then. */
                fb_offload = FALSE;
                fb_forget_shadow();
                rc = FB_GRAB_UNREADABLE;
            }
        }
        else
        {
            *encoded = fb_encode_planes(planes, out, out_cap, ty0, ty1);
        }
    }

    /* Whatever the pass came to.  Taken above whenever the screen examined
       cleanly, and a card's read can still fail after that: released only on
       a good pass, the lock stayed with this task and every window on the
       screen stopped moving for good. */
    if (locked)
        ReleaseSemaphore(&sc->LayerInfo.Lock);

    if (pub)
        UnlockPubScreen(NULL, sc);

    return rc;
}

/* ------------------------------------------------------------- the buffers -- */

static VOID fb_free_buffers(VOID)
{
    /* Before the staging buffer goes, because the probe was given that buffer
       as scratch and the offscreen snapshot bitmap is the module's own. */
    http_rtg_detach();
    fb_rtg_ready = 0;

    ami_free(fb_tx);
    ami_free(fb_scratch);
    ami_free(fb_shadow);
    ami_free(fb_stage);

    fb_tx = NULL;
    fb_scratch = NULL;
    fb_shadow = NULL;
    fb_stage = NULL;
    fb_stage_len = 0;
    fb_stage_whole = 0;
    fb_tx_cap = 0;
    fb_tx_len = 0;
    fb_tx_sent = 0;
    fb_shadow_len = 0;
    fb_scratch_len = 0;
}

/* Everything the session holds, sized from one geometry.  Called again when the
   screen changes shape under a live session, which is why it frees first. */
static BOOL fb_take_buffers(const FbGeometry *g)
{
    ULONG worst;

    fb_free_buffers();

    fb_rg.width         = g->width;
    fb_rg.height        = g->height;
    fb_rg.bytes_per_row = g->row_bytes;
    fb_rg.depth         = (rfb_u8)g->depth;
    fb_rg.tile_w        = HTTP_FB_TILE_W;
    fb_rg.tile_h        = HTTP_FB_TILE_H;
    /* One eight-bit plane or eight one-bit ones.  The depth above stays 8 on a
       card because it is what sizes the palette.  rfb_planes() is what says
       there is one plane. */
    fb_rg.format        = (rfb_u8)g->format;

    rfb_scroll_defaults(&fb_cfg);

    /* Straight off what the BitMap said.  The encoder walks the real bitplanes,
       so this has to be GetBitMapAttr(BMA_FLAGS) & BMF_INTERLEAVED and nothing
       inferred from the strides. */
    fb_flags = (rfb_u32)FB_FLAGS;
    if (g->interleaved)
        fb_flags |= RFB_F_INTERLEAVED;

    fb_shadow_len  = rfb_shadow_size(&fb_rg);
    fb_scratch_len = rfb_scratch_size(&fb_rg, fb_flags, &fb_cfg);
    worst          = rfb_worst_case_frame(&fb_rg);

    if (fb_shadow_len == 0UL || fb_scratch_len == 0UL || worst == 0UL)
    {
        fb_say("encoder refused screen geometry");
        return FALSE;
    }

    /* Ten bytes of room ahead of the payload so a WebSocket header can be
       written backwards into it.  The frame is then contiguous and the send
       cursor starts wherever the header turned out to begin. */
    fb_tx_cap = worst + 10UL;

    fb_shadow  = (UBYTE *)ami_alloc(fb_shadow_len);
    fb_scratch = (UBYTE *)ami_alloc(fb_scratch_len);
    fb_tx      = (UBYTE *)ami_alloc(fb_tx_cap);

    /* One frame of the card, in Fast RAM.  Only on a card, because the chipset
       path has no copy of the screen and this would be 40 KB for nothing. */
    if (RFB_FMT_IS_CHUNKY(g->format))
    {
        fb_stage_len = (ULONG)g->row_bytes * (ULONG)g->height;
        fb_stage = (UBYTE *)ami_alloc(fb_stage_len);
        if (fb_stage == NULL)
        {
            fb_say3("no memory for ", fb_stage_len / 1024UL,
                    " KB screen copy");
            fb_free_buffers();
            return FALSE;
        }
    }

    if (fb_shadow == NULL || fb_scratch == NULL || fb_tx == NULL)
    {
        fb_say3("no memory for ", fb_shadow_len / 1024UL,
                " KB screen buffers");
        fb_free_buffers();
        return FALSE;
    }

    /* ami_alloc() clears, so the shadow starts as the all-zero screen the
       receiver starts from and the first frame codes as a delta from it. */
    if (rfb_encoder_init(&fb_enc, &fb_rg, fb_flags, &fb_cfg,
                         fb_shadow, fb_shadow_len,
                         fb_scratch, fb_scratch_len) != 0L)
    {
        fb_say("encoder refused screen geometry");
        fb_free_buffers();
        return FALSE;
    }

    fb_geom = *g;

    /* The ZZ9000 offload is all-or-nothing for a screen and decided here:
       only a chunky (card) screen, and only when zz9k.library, the
       framebuffer-surface capability and the 0x8200 service are all present.
       The card's delta baseline is dropped so its first band is a full frame,
       matching the zeroed shadow the host would otherwise have sent from. */
    fb_offload = (BOOL)(RFB_FMT_IS_CHUNKY(g->format) && httpzz_available());
    if (fb_offload)
    {
        /* This is the observable proof that the firmware service, rather than
           the transparent host fallback, owns the session.  Without it a
           successful-looking /console cannot close the firmware activation
           test: both paths deliberately put identical bytes on the wire. */
        fb_say("ZZ9000 console encoder active");
        /* The card encodes per band like the host, but the scroll probe on
           band 0 costs ~19 ms/frame there and mostly misfires under a window
           drag (a wrong COPYRECT on a mid-drag read leaves torn regions), so
           the offload runs without it: plain tile deltas, which the viewer
           decodes the same and which cost the card far less. */
        httpzz_configure((UWORD)fb_rg.width, (UWORD)fb_rg.height,
                         (UWORD)fb_rg.bytes_per_row, (UBYTE)fb_rg.depth,
                         (UBYTE)fb_rg.tile_w, (UBYTE)fb_rg.tile_h,
                         (UBYTE)fb_rg.format,
                         (ULONG)(fb_flags & ~(rfb_u32)(RFB_F_COPYRECT |
                                                       RFB_F_SCROLL_ADAPTIVE)));
    }

    /* The shape is queued and the colours are not.  Zeroing the remembered
       palette is what makes the next grab report a change; queueing one here
       would send 3 << depth zeroes, which a viewer draws as a black screen. */
    memset(fb_pal, 0, sizeof(fb_pal));
    fb_want_geom = 1;
    fb_want_pal  = 0;

    return TRUE;
}

/* Forget the shadow, which is what `refresh` asks for.  The sequence number is
   not reset: it is what the receiver checks for gaps with. */
static VOID fb_forget_shadow(VOID)
{
    rfb_u16 seq;

    /* A refresh forgets the card's baseline as well, so its next band is a
       full frame from the same zero the viewer has just been returned to.
       Skipped once the offload has been abandoned (fb_offload cleared first). */
    if (fb_offload)
        httpzz_reset();

    if (fb_shadow == NULL)
        return;

    seq = fb_enc.seq;
    memset(fb_shadow, 0, (size_t)fb_shadow_len);

    (VOID)rfb_encoder_init(&fb_enc, &fb_rg, fb_flags, &fb_cfg,
                           fb_shadow, fb_shadow_len,
                           fb_scratch, fb_scratch_len);
    fb_enc.seq = seq;
}

/* ------------------------------------------------------------ the framing -- */

/* Queue one control frame.  There is room for exactly one, so nothing must
   overtake a close: a pong written over it would leave the viewer told the
   connection dropped rather than why. */
static VOID fb_control(HttpWsEvent ev, const UBYTE *payload, ULONG len)
{
    unsigned long head;
    ULONG         i;

    if (fb_closing)
        return;

    if (len > (unsigned long)HTTP_WS_CTL_MAX)
        len = (unsigned long)HTTP_WS_CTL_MAX;

    head = http_ws_head(fb_ctl, sizeof(fb_ctl), ev, len, 1);
    if (head == 0UL)
        return;

    for (i = 0; i < len; i++)
        fb_ctl[head + i] = payload[i];

    fb_ctl_n  = (UWORD)(head + len);
    fb_ctl_at = 0;
}

/* A close this end sends because the far end broke the framing.  It goes to
   fb_why as well, because fb_close_code is what the log keys off. */
static VOID fb_close_session(UWORD code)
{
    if (fb_closing)
        return;

    fb_say(http_ws_close_reason(code));

    fb_ctl_n      = (UWORD)http_ws_close_frame(fb_ctl, sizeof(fb_ctl), code,
                                               http_ws_close_reason(code));
    fb_ctl_at     = 0;
    fb_closing    = 1;
    fb_close_code = code;
}

/* A close carrying this module's own sentence rather than the codec's.
   `reason` is what the browser is told; the log is told fb_why, so nothing
   passed here overwrites fb_why. */
static VOID fb_close_saying(UWORD code, const char *reason)
{
    if (fb_closing)
        return;

    fb_ctl_n      = (UWORD)http_ws_close_frame(fb_ctl, sizeof(fb_ctl), code,
                                               reason);
    fb_ctl_at     = 0;
    fb_closing    = 1;
    fb_close_code = code;
}

/* The header, backwards from offset 10, over a payload already at fb_tx+10. */
static VOID fb_frame_payload(HttpWsEvent ev, ULONG len)
{
    UBYTE         head[10];
    unsigned long hn;
    unsigned long i;

    hn = http_ws_head(head, sizeof(head), ev, (unsigned long)len, 1);

    for (i = 0; i < hn; i++)
        fb_tx[10UL - hn + i] = head[i];

    fb_tx_sent = 10UL - hn;
    fb_tx_len  = 10UL + len;
}

/* ------------------------------------------------------------------ input -- */

static BOOL fb_input_open(VOID)
{
    fb_in_port = CreateMsgPort();
    if (fb_in_port == NULL)
    {
        fb_say("no message port for input.device");
        return FALSE;
    }

    fb_in_req = (struct IOStdReq *)
        CreateIORequest(fb_in_port, (ULONG)sizeof(struct IOStdReq));
    if (fb_in_req == NULL)
    {
        fb_say("no IORequest for input.device");
        return FALSE;
    }

    if (OpenDevice((CONST_STRPTR)"input.device", 0,
                   (struct IORequest *)fb_in_req, 0) != 0)
    {
        fb_say("input.device did not open; input disabled");
        return FALSE;
    }

    fb_in_open = TRUE;
    return TRUE;
}

static VOID fb_input_close(VOID)
{
    if (fb_in_open)
    {
        CloseDevice((struct IORequest *)fb_in_req);
        fb_in_open = FALSE;
    }
    if (fb_in_req != NULL)
    {
        DeleteIORequest((struct IORequest *)fb_in_req);
        fb_in_req = NULL;
    }
    if (fb_in_port != NULL)
    {
        DeleteMsgPort(fb_in_port);
        fb_in_port = NULL;
    }
}

/* One event into the input stream.  Synchronous: IND_WRITEEVENT hands the event
   to the input task and returns.  No lock is held across this. */
static VOID fb_write_event(VOID)
{
    /* Whatever this is, the viewer did it, and the screen is about to answer:
       an idle backoff in force ends here -- the count, and the wait already
       scheduled from it, which otherwise held the answer up to the 500 ms end
       of the ladder.  A pass in flight sets its own next tick when it ends. */
    fb_quiet = 0;
    if (fb_next_tick != 0UL)
    {
        fb_next_tick = fb_ticks();
        if (fb_next_tick == 0UL)
            fb_next_tick = 1UL;
    }

    if (!fb_in_open)
        return;

    fb_event.ie_NextEvent = NULL;
    /* Double-click and key repeat are both decided from this, so an event with
       no time on it is an event Intuition cannot group with the one before. */
    CurrentTime((ULONG *)&fb_event.ie_TimeStamp.tv_secs,
                (ULONG *)&fb_event.ie_TimeStamp.tv_micro);

    fb_in_req->io_Command = IND_WRITEEVENT;
    fb_in_req->io_Flags   = 0;
    fb_in_req->io_Length  = (LONG)sizeof(struct InputEvent);
    fb_in_req->io_Data    = (APTR)&fb_event;

    (VOID)DoIO((struct IORequest *)fb_in_req);
}

/* The pointer, absolutely.  IECLASS_POINTERPOS is the one class that takes a
   screen coordinate rather than a delta, which is what a viewer has. */
static VOID fb_inject_pointer(rfb_s32 x, rfb_s32 y)
{
    memset(&fb_event, 0, sizeof(fb_event));
    fb_event.ie_Class     = IECLASS_POINTERPOS;
    fb_event.ie_Code      = IECODE_NOBUTTON;
    fb_event.ie_Qualifier = fb_buttons;
    /* Screen pixels in, mouse units out: ticks per pixel over ticks per unit.
       The screen's own origin goes in first, in the screen's pixels, because
       that is what Intuition scales it as. */
    fb_event.ie_X         = (WORD)(((x + (rfb_s32)fb_left) *
                                    (rfb_s32)fb_res_x) / (rfb_s32)fb_tick_x);
    fb_event.ie_Y         = (WORD)(((y + (rfb_s32)fb_top) *
                                    (rfb_s32)fb_res_y) / (rfb_s32)fb_tick_y);
    fb_write_event();
}

static UBYTE fb_chase_bands(VOID)
{
    ULONG n = ((ULONG)fb_enc.tiles_y + (ULONG)FB_BAND_ROWS - 1UL) /
              (ULONG)FB_BAND_ROWS;

    if (n < (ULONG)FB_CHASE_MIN)
        n = (ULONG)FB_CHASE_MIN;
    if (n > (ULONG)FB_CHASE_MAX)
        n = (ULONG)FB_CHASE_MAX;

    return (UBYTE)n;
}

/* The buttons, as the difference between what is held now and what was held
   before.  A mask that arrives with two bits changed produces two events,
   because IECODE carries one button. */
static VOID fb_inject_buttons(rfb_s32 mask)
{
    static const struct {
        rfb_u32 bit;        /* the browser's, which is also the viewer's */
        UWORD   qualifier;
        UWORD   code;
    } map[3] = {
        { RFB_BUTTON_LEFT,   IEQUALIFIER_LEFTBUTTON,  IECODE_LBUTTON },
        { RFB_BUTTON_RIGHT,  IEQUALIFIER_RBUTTON,     IECODE_RBUTTON },
        { RFB_BUTTON_MIDDLE, IEQUALIFIER_MIDBUTTON,   IECODE_MBUTTON }
    };
    ULONG i;

    for (i = 0; i < 3UL; i++)
    {
        BOOL now  = (BOOL)((((rfb_u32)mask) & map[i].bit) != 0);
        BOOL was  = (BOOL)((fb_buttons & map[i].qualifier) != 0);

        if (now == was)
            continue;

        if (now)
            fb_buttons |= map[i].qualifier;
        else
            fb_buttons &= (UWORD)~map[i].qualifier;

        memset(&fb_event, 0, sizeof(fb_event));
        fb_event.ie_Class = IECLASS_RAWMOUSE;
        fb_event.ie_Code  = now ? map[i].code
                                : (UWORD)(map[i].code | IECODE_UP_PREFIX);
        /* RELATIVEMOUSE with no movement.  Without it ie_X and ie_Y read as
           an absolute position and every click would jump to the corner. */
        fb_event.ie_Qualifier = (UWORD)(fb_buttons |
                                        IEQUALIFIER_RELATIVEMOUSE);
        fb_event.ie_X = 0;
        fb_event.ie_Y = 0;
        fb_write_event();
        /* A button that changed, and not a pointer that moved: the pointer is
           the viewer's own overlay and moving it changes no pixel here. */
        fb_input_left = fb_chase_bands();
    }
}

/* A key, as the Amiga rawkey code the viewer already sends.  IECODE_UP_PREFIX
   is the release, which is the same convention the keyboard itself uses. */
static VOID fb_inject_key(rfb_s32 raw, rfb_s32 qual, BOOL down)
{
    memset(&fb_event, 0, sizeof(fb_event));
    fb_event.ie_Class = IECLASS_RAWKEY;
    fb_event.ie_Code  = (UWORD)((raw & 0x7F) |
                                (down ? 0 : IECODE_UP_PREFIX));
    /* The mouse buttons stay in it: a drag with a qualifier held is one state
       and Intuition reads all of it off this field. */
    fb_event.ie_Qualifier = (UWORD)(((ULONG)qual & 0xFFFFUL) | fb_buttons);
    fb_write_event();
    fb_input_left = fb_chase_bands();
}

/* The wheel, as AmigaOS 3.2 (Intuition V47) takes it: a notch is the NewMouse
   rawkey below, pressed and released.  Measured on the A3000's 3.2 Workbench:
   a drawer window scrolls on the rawkey and ignores the IECLASS_NEWMOUSE
   (0x16) event some drivers send beside it, so that one is not sent. */
#define FB_NM_WHEEL_UP      0x7A
#define FB_NM_WHEEL_DOWN    0x7B
#define FB_NM_WHEEL_LEFT    0x7C
#define FB_NM_WHEEL_RIGHT   0x7D
#define FB_WHEEL_MAX        8       /* notches taken from one word */

static VOID fb_inject_notch(UWORD code)
{
    UBYTE up;

    for (up = 0; up < 2; up++)
    {
        memset(&fb_event, 0, sizeof(fb_event));
        fb_event.ie_Class     = IECLASS_RAWKEY;
        fb_event.ie_Code      = (UWORD)(code | (up ? IECODE_UP_PREFIX : 0));
        fb_event.ie_Qualifier = fb_buttons;
        fb_write_event();
    }
}

static VOID fb_inject_wheel(rfb_s32 dx, rfb_s32 dy)
{
    rfb_s32 n;

    /* 3.1 has no wheel: these rawkeys would be taken as keystrokes there. */
    if (IntuitionBase == NULL ||
        IntuitionBase->LibNode.lib_Version < 47)
        return;

    for (n = 0; n < dy && n < FB_WHEEL_MAX; n++)
        fb_inject_notch(FB_NM_WHEEL_DOWN);
    for (n = 0; n < -dy && n < FB_WHEEL_MAX; n++)
        fb_inject_notch(FB_NM_WHEEL_UP);
    for (n = 0; n < dx && n < FB_WHEEL_MAX; n++)
        fb_inject_notch(FB_NM_WHEEL_RIGHT);
    for (n = 0; n < -dx && n < FB_WHEEL_MAX; n++)
        fb_inject_notch(FB_NM_WHEEL_LEFT);

    if (dx != 0 || dy != 0)
        fb_input_left = fb_chase_bands();
}

/* A refresh, honoured, coalesced or deferred.  The shadow goes and geom and pal
   are re-queued: a full frame is XOR against the shadow, so both ends need a
   known zero at the same point in the stream. */
static VOID fb_ask_resync(VOID)
{
    ULONG now = fb_ticks();

    /* One is already on its way, and a second changes only the timing. */
    if (fb_resync)
        return;

    /* Too soon after the last, so it is remembered rather than dropped.  A
       viewer asking constantly still re-syncs, but not every frame. */
    if (fb_resync_ever && (LONG)(now - fb_resync_at) < (LONG)FB_RESYNC_FLOOR)
    {
        fb_resync_due = 1;
        return;
    }

    fb_forget_shadow();
    fb_want_geom   = 1;
    fb_want_pal    = 1;
    fb_resync      = 1;
    fb_resync_due  = 0;
    fb_resync_ever = 1;
    fb_resync_at   = now;
}

/* --------------------------------------------------------------- clipboard -- */

/*
 * The Amiga's clipboard, unit 0, both ways.  A paste in the browser arrives
 * as `cp TEXT` (UTF-8, any length the buffer holds); it goes onto the
 * clipboard as a FORM FTXT and Right-Amiga V is pressed, so it lands where a
 * local paste would.  A change to the clipboard made on the Amiga -- a copy
 * in an editor, a Shell, a string gadget -- is told to the browser as
 * `cb TEXT`.  CBD_CHANGEHOOK says when: the hook runs on whatever task did
 * the CMD_UPDATE, so all it does is note the clip and signal this one, whose
 * WaitSelect() has the bit (http_fb_sigmask()).  This end's own writes are
 * recognised by their clip ID and not sent back.
 *
 * Text only, the machine's codeset on the Amiga and UTF-8 in the browser
 * (clipftxt.c).
 * A session without clipboard.device keeps working without it.
 */
#define FB_CLIP_MAX         (32UL * 1024UL)
#define FB_RAW_V            0x34
#define FB_QUAL_RCOMMAND    0x0080

static UBYTE            *fb_clip;           /* FB_CLIP_MAX while live    */
static ULONG             fb_clip_n;
static UBYTE             fb_clip_mode;      /* this message is a `cp`    */
static struct MsgPort   *fb_clip_port;
static struct IOClipReq *fb_clip_req;
static BOOL              fb_clip_open;
static BOOL              fb_clip_hooked;
static struct Hook       fb_clip_hook;
static struct Task      *fb_clip_task;
static BYTE              fb_clip_sig = -1;
static LONG              fb_clip_own_id = -1;
static volatile UBYTE    fb_clip_changed;
static volatile LONG     fb_clip_change_id;

/* On the task that changed the clipboard: note it, wake the server. */
static ULONG fb_clip_hook_entry(register struct Hook *hook __asm("a0"),
                                register APTR object __asm("a2"),
                                register struct ClipHookMsg *msg __asm("a1"))
{
    (VOID)hook;
    (VOID)object;
    fb_clip_change_id = msg->chm_ClipID;
    fb_clip_changed   = 1;
    Signal(fb_clip_task, 1UL << fb_clip_sig);
    return 0;
}

static VOID fb_clip_stop(VOID)
{
    if (fb_clip_hooked)
    {
        fb_clip_req->io_Command = CBD_CHANGEHOOK;
        fb_clip_req->io_Data    = (STRPTR)&fb_clip_hook;
        fb_clip_req->io_Length  = 0;            /* 0 removes it */
        (VOID)DoIO((struct IORequest *)fb_clip_req);
        fb_clip_hooked = FALSE;
    }
    if (fb_clip_sig >= 0)
    {
        FreeSignal(fb_clip_sig);
        fb_clip_sig = -1;
    }
    if (fb_clip_open)
        CloseDevice((struct IORequest *)fb_clip_req);
    fb_clip_open = FALSE;
    if (fb_clip_req != NULL)
        DeleteIORequest((struct IORequest *)fb_clip_req);
    fb_clip_req = NULL;
    if (fb_clip_port != NULL)
        DeleteMsgPort(fb_clip_port);
    fb_clip_port = NULL;
    if (fb_clip != NULL)
        FreeMem(fb_clip, FB_CLIP_MAX);
    fb_clip         = NULL;
    fb_clip_mode    = 0;
    fb_clip_changed = 0;
}

static VOID fb_clip_start(VOID)
{
    fb_clip_n       = 0;
    fb_clip_mode    = 0;
    fb_clip_changed = 0;
    fb_clip_own_id  = -1;

    fb_clip      = (UBYTE *)AllocMem(FB_CLIP_MAX, MEMF_ANY);
    fb_clip_port = CreateMsgPort();
    if (fb_clip_port != NULL)
        fb_clip_req = (struct IOClipReq *)CreateIORequest(fb_clip_port,
                                                  sizeof(struct IOClipReq));
    if (fb_clip == NULL || fb_clip_req == NULL ||
        OpenDevice((CONST_STRPTR)"clipboard.device", PRIMARY_CLIP,
                   (struct IORequest *)fb_clip_req, 0) != 0)
    {
        fb_clip_stop();
        return;
    }
    fb_clip_open = TRUE;

    /* Without a signal the paste still works; only the watching does not. */
    fb_clip_sig = AllocSignal(-1);
    if (fb_clip_sig < 0)
        return;
    fb_clip_task = FindTask(NULL);
    /* Through void (*)(void), which -Wcast-function-type takes as generic:
       the hook is called with its own registers, not this prototype. */
    fb_clip_hook.h_Entry    = (HOOKFUNC)(void (*)(void))fb_clip_hook_entry;
    fb_clip_hook.h_SubEntry = NULL;
    fb_clip_hook.h_Data     = NULL;
    fb_clip_req->io_Command = CBD_CHANGEHOOK;
    fb_clip_req->io_Data    = (STRPTR)&fb_clip_hook;
    fb_clip_req->io_Length  = 1;
    if (DoIO((struct IORequest *)fb_clip_req) == 0)
        fb_clip_hooked = TRUE;
}

/* `n` bytes of local text onto the clipboard as one FTXT. */
static BOOL fb_clip_write(const UBYTE *text, ULONG n)
{
    struct IOClipReq *r = fb_clip_req;
    UBYTE             hdr[CLIP_FTXT_HEADER];
    UBYTE             pad = 0;
    BOOL              ok;

    clip_ftxt_header(n, hdr);
    r->io_Offset  = 0;
    r->io_ClipID  = 0;
    r->io_Error   = 0;
    r->io_Command = CMD_WRITE;
    r->io_Data    = (STRPTR)hdr;
    r->io_Length  = sizeof(hdr);
    ok = (BOOL)(DoIO((struct IORequest *)r) == 0);
    /* Known before the update, which is what calls the hook. */
    fb_clip_own_id = r->io_ClipID;
    if (ok && n != 0)
    {
        r->io_Command = CMD_WRITE;
        r->io_Data    = (STRPTR)text;
        r->io_Length  = n;
        ok = (BOOL)(DoIO((struct IORequest *)r) == 0);
    }
    if (ok && (n & 1UL) != 0)
    {
        r->io_Command = CMD_WRITE;
        r->io_Data    = (STRPTR)&pad;
        r->io_Length  = 1;
        ok = (BOOL)(DoIO((struct IORequest *)r) == 0);
    }
    /* Always: the update ends the write the device is holding open. */
    r->io_Command = CMD_UPDATE;
    if (DoIO((struct IORequest *)r) != 0)
        ok = FALSE;
    return ok;
}

/* The clip into fb_clip, at most FB_CLIP_MAX of it; the rest is read and
   dropped, because a read ends only when it has been read to the end. */
static ULONG fb_clip_read(VOID)
{
    struct IOClipReq *r = fb_clip_req;
    UBYTE             junk[64];
    ULONG             n = 0;

    r->io_Offset = 0;
    r->io_ClipID = 0;
    r->io_Error  = 0;
    for (;;)
    {
        r->io_Command = CMD_READ;
        if (n < FB_CLIP_MAX)
        {
            r->io_Data   = (STRPTR)(fb_clip + n);
            r->io_Length = FB_CLIP_MAX - n;
        }
        else
        {
            r->io_Data   = (STRPTR)junk;
            r->io_Length = sizeof(junk);
        }
        if (DoIO((struct IORequest *)r) != 0 || r->io_Actual == 0)
            break;
        if (n < FB_CLIP_MAX)
            n += r->io_Actual;
    }
    return n;
}

/* A `cp`: onto the clipboard, then Right-Amiga V into the active window. */
static VOID fb_take_paste(VOID)
{
    ULONG n = clip_utf8_to_local(http_path_get_codeset(), fb_clip,
                                 (uint32_t)fb_clip_n, fb_clip,
                                 (uint32_t)FB_CLIP_MAX);

    if (n == 0 || !fb_clip_write(fb_clip, n))
        return;
    fb_inject_key(FB_RAW_V, FB_QUAL_RCOMMAND, TRUE);
    fb_inject_key(FB_RAW_V, FB_QUAL_RCOMMAND, FALSE);
}

/* A clip the Amiga changed, as a `cb` word.  FALSE when there is nothing to
   send: not text, empty, or this end's own paste coming back. */
static BOOL fb_clip_word(VOID)
{
    ULONG n;
    ULONG len;

    fb_clip_changed = 0;
    if (!fb_clip_open || fb_clip_change_id == fb_clip_own_id)
        return FALSE;

    n = fb_clip_read();
    n = clip_ftxt_text(fb_clip, (uint32_t)n, fb_clip, (uint32_t)FB_CLIP_MAX);
    if (n == 0 || fb_tx_cap < 14UL)
        return FALSE;

    fb_tx[10] = 'c'; fb_tx[11] = 'b'; fb_tx[12] = ' ';
    len = clip_local_to_utf8(http_path_get_codeset(), fb_clip, (uint32_t)n,
                             &fb_tx[13], (uint32_t)(fb_tx_cap - 13UL));
    fb_frame_payload(HTTP_WS_EV_TEXT, 3UL + len);
    return TRUE;
}

ULONG http_fb_sigmask(VOID)
{
    return (fb_live && fb_clip_hooked) ? (1UL << fb_clip_sig) : 0UL;
}

/* ------------------------------------------------------------- input words -- */

static VOID fb_take_word(const char *w, ULONG len)
{
    rfb_input ev;

    if (!rfb_word_parse(w, (rfb_u32)len, &ev))
        return;                     /* not a word of ours, and not an error */

    switch (ev.kind)
    {
    case RFB_IN_REFRESH:
        fb_ask_resync();
        break;

    case RFB_IN_POINTER:
        /* Position first: a press that arrives in the same word as a move is a
           press at that position, and the other order clicks where the pointer
           used to be. */
        fb_inject_pointer(ev.a, ev.b);
        fb_inject_buttons(ev.c);
        break;

    case RFB_IN_KEYDOWN:
        fb_inject_key(ev.a, ev.b, TRUE);
        break;

    case RFB_IN_KEYUP:
        fb_inject_key(ev.a, ev.b, FALSE);
        break;

    case RFB_IN_RESET:
        fb_reset = 1;
        fb_say("the Amiga is rebooting");
        fb_close_saying(HTTP_WS_CLOSE_GOING, fb_why);
        break;

    case RFB_IN_WHEEL:
        /* Forwarded on 3.2 and later only; see fb_inject_wheel(). */
        fb_inject_wheel(ev.a, ev.b);
        break;

    default:
        break;
    }
}

static VOID fb_sink(void *ctx, HttpWsEvent ev, const unsigned char *data,
                    long len, int final)
{
    (VOID)ctx;

    switch (ev)
    {
    case HTTP_WS_EV_TEXT:
    {
        long i;

        for (i = 0; i < len; i++)
        {
            /* A `cp` is text of any length, and goes to its own buffer once
               its three bytes have said what it is. */
            if (fb_clip_mode)
            {
                if (fb_clip_n < FB_CLIP_MAX)
                    fb_clip[fb_clip_n++] = data[i];
                continue;
            }
            if (fb_word_n < (UWORD)FB_WORD_MAX)
                fb_word[fb_word_n++] = (char)data[i];
            else
                fb_word_over = 1;
            if (fb_word_n == 3 && fb_clip_open && fb_word[0] == 'c' &&
                fb_word[1] == 'p' && fb_word[2] == ' ')
            {
                fb_clip_mode = 1;
                fb_clip_n    = 0;
            }
        }

        if (final)
        {
            if (fb_clip_mode)
                fb_take_paste();
            else if (!fb_word_over)
                fb_take_word(fb_word, (ULONG)fb_word_n);
            fb_word_n    = 0;
            fb_word_over = 0;
            fb_clip_mode = 0;
        }
        break;
    }

    case HTTP_WS_EV_BINARY:
        /* There is no inbound data stream on this socket.  A viewer sends
           input and asks for redraws, and both are text.  A binary frame is a
           client sending something this does not read. */
        break;

    case HTTP_WS_EV_PING:
        fb_control(HTTP_WS_EV_PONG, data, (ULONG)len);
        break;

    case HTTP_WS_EV_PONG:
        break;

    case HTTP_WS_EV_CLOSE:
    {
        UWORD code = HTTP_WS_CLOSE_NORMAL;

        /* The decoder has already validated a status that is present.  Echo
           it the way the terminal endpoint does, so a clean 1001 or an
           application close does not come back as an unrelated 1000. */
        if (len >= 2)
            code = (UWORD)(((UWORD)data[0] << 8) | (UWORD)data[1]);

        fb_close_session(code);
        break;
    }

    /* No message, which the decoder reports between frames. */
    case HTTP_WS_EV_NONE:
    default:
        break;
    }
}

/* ------------------------------------------------------------ the lifetime -- */

BOOL http_fb_open(VOID)
{
    struct Screen *sc;
    ULONG          ilock = 0;
    BOOL           pub;
    int            what = FB_GEOM_NO;

    fb_why[0] = '\0';
    fb_open_screenless = FALSE;

    if (!fb_open_libraries())
    {
        fb_close_libraries();
        return FALSE;
    }

    /* No screen is not no, it is not yet.  Out of S:User-Startup the screen
       list is empty until LoadWB, so this comes up serving and remembers that
       it did; http_fb_start() reads the front screen again per session. */
    sc = fb_lock_front(&pub);
    if (sc == NULL)
    {
        fb_open_screenless = TRUE;
        fb_open_geom.width  = 0;
        fb_open_geom.height = 0;
        fb_open_geom.depth  = 0;

        if (!fb_input_open())
        {
            fb_input_close();
            fb_close_libraries();
            return FALSE;
        }

        fb_on = TRUE;
        return TRUE;
    }

    if (!pub)
        ilock = LockIBase(0);

    if (pub || fb_listed(sc))
        what = fb_geometry_of(sc->RastPort.BitMap, &sc->ViewPort,
                              &fb_open_geom, pub);
    else
        fb_say("front screen closed");

    if (!pub)
        UnlockIBase(ilock);
    else
        UnlockPubScreen(NULL, sc);

    /* Unsure is not no either.  The boot-time screen before LoadWB can be
       neither public nor planar, so this comes up screenless, as above, and
       each session asks again. */
    if (what == FB_GEOM_UNSURE)
    {
        fb_why[0] = '\0';
        fb_open_screenless = TRUE;
        fb_open_geom.width  = 0;
        fb_open_geom.height = 0;
        fb_open_geom.depth  = 0;
    }
    else if (what != FB_GEOM_OK)
    {
        fb_close_libraries();
        return FALSE;
    }

    /* And the input stream, held for the server's life beside the libraries: a
       machine that cannot be typed at says so before it is serving anything. */
    if (!fb_input_open())
    {
        fb_input_close();
        fb_close_libraries();
        return FALSE;
    }

    fb_on = TRUE;
    return TRUE;
}

VOID http_fb_close(VOID)
{
    http_fb_stop();
    fb_input_close();
    fb_close_libraries();
    fb_on = FALSE;
}

BOOL http_fb_enabled(VOID)
{
    return fb_on;
}

/* The button state the far end is holding.  Set before the event that makes
   Intuition take the layer lock is written and cleared before the release is
   written, so it is never FALSE while Intuition holds it on our account. */
BOOL http_fb_buttons_held(VOID)
{
    return (BOOL)(fb_live && fb_buttons != 0);
}

BOOL http_fb_available(VOID)
{
    return (BOOL)(fb_on && !fb_live);
}

BOOL http_fb_start(struct Library *sb, LONG sock,
                   const UBYTE *first, ULONG first_len, ULONG now)
{
    struct Screen *sc;
    FbGeometry     g;
    FbGeometry     again;
    const UBYTE   *planes[FB_MAX_DEPTH];
    ULONG          ilock = 0;
    BOOL           pub;
    BOOL           moved;
    BOOL           ok;

    if (!fb_on || fb_live)
    {
        fb_say("the console is not available");
        return FALSE;
    }

    fb_why[0] = '\0';

    /* The geometry is read again rather than taken from startup.  A screen
       mode changed since then, or another screen come to the front, is the
       ordinary case and not an error. */
    sc = fb_lock_front(&pub);
    if (sc == NULL)
    {
        fb_say("no screen");
        return FALSE;
    }

    if (!pub)
        ilock = LockIBase(0);

    ok = (BOOL)(pub || fb_listed(sc));
    if (ok)
        ok = (BOOL)(fb_geometry_of(sc->RastPort.BitMap, &sc->ViewPort, &g,
                                   pub) == FB_GEOM_OK);
    else
        fb_say("front screen closed");

    if (!pub)
        UnlockIBase(ilock);
    else
        UnlockPubScreen(NULL, sc);

    if (!ok)
        return FALSE;

    /* Outside every lock, because it allocates: LockIBase() stops Intuition
       and AllocVec() is not something to stop it across. */
    if (!fb_take_buffers(&g))
        return FALSE;

    /* The colours, before the first grab.  fb_take_buffers() cleared the
       remembered palette, and without this the first `pal` word out is a black
       palette.  The screen is resolved again and skipped if it changed. */
    sc = fb_lock_front(&pub);
    if (sc != NULL)
    {
        if (!pub)
            ilock = LockIBase(0);

        if ((pub || fb_listed(sc)) &&
            fb_examine(sc, &g, &again, planes, &moved, pub,
                       TRUE) == FB_GRAB_OK)
            fb_want_pal = 1;

        if (!pub)
            UnlockIBase(ilock);
        else
            UnlockPubScreen(NULL, sc);
    }

    fb_sb         = sb;
    fb_sock       = sock;
    fb_ctl_n      = 0;
    fb_ctl_at     = 0;
    fb_pinged     = 0;
    fb_closing    = 0;
    fb_close_code = 0;
    fb_progress   = now;
    fb_word_n     = 0;
    fb_word_over  = 0;
    fb_tx_len     = 0;
    fb_tx_sent    = 0;
    fb_next_tick  = 0;
    fb_frame_t0   = 0;
    fb_busy_ticks = 0;
    fb_idle_given = 0;
    fb_band_ty0   = 0;
    fb_band_hot   = 0;
    fb_input_left = 0;
    fb_hot_ty0    = 0;
    fb_hot_have   = 0;
    /* The first pass is priced before it runs: every tile of the screen is
       dirty against an empty shadow, which is the most expensive pass a
       session ever makes.  Taken whole, nothing reaches the viewer until
       all of it is encoded -- 18 s to the first byte of a 1280x720x16 screen
       on a 25 MHz 68030, then the frame at line speed.  Banded, the first
       strip is on its way while the second is being read. */
    fb_pass_ticks = FB_BAND_WHEN;
    fb_pass_acc   = 0;
    fb_pass_found = 0;
    fb_pass_tiles = 0;
    fb_quiet      = 0;
    fb_pass_t0    = 0;
    fb_frames     = 0;
    fb_bytes      = 0;
    fb_grab_ticks = 0;
    fb_encode_ticks = 0;
    fb_since_stat = 0;
    fb_torn       = 0;
    fb_nolock     = 0;
    fb_gone       = 0;
    fb_gone_at    = 0;
    fb_gone_passes = 0;
    fb_ptr_have   = 0;
    fb_want_ptr   = 0;
    fb_ptr_next   = 0;
    fb_want_stat  = 0;
    fb_want_rtg   = 0;
    fb_reset      = 0;
    /* A session opens with geom, pal and a full frame already queued, which
       is the sequence a resync produces.  A refresh arriving before that frame
       has gone must not restart it. */
    fb_resync      = 1;
    fb_resync_due  = 0;
    fb_resync_ever = 0;
    fb_resync_at   = 0;

    http_ws_reset(&fb_in);

    fb_clip_start();
    fb_live = TRUE;

    if (first_len > 0UL)
    {
        (VOID)http_ws_feed(&fb_in, first, (long)first_len, fb_sink, NULL);

        /* The bytes behind the upgrade are already WebSocket input and can
           fail framing.  Without this the decoder is dead but the screen
           producer keeps running, because no second read is needed. */
        if (fb_in.failed != 0)
            fb_close_session((UWORD)fb_in.failed);
    }

    return TRUE;
}

BOOL http_fb_session_geometry(UWORD *w, UWORD *h, UWORD *depth)
{
    if (!fb_live)
        return FALSE;

    if (w != NULL)     *w = fb_geom.width;
    if (h != NULL)     *h = fb_geom.height;
    if (depth != NULL) *depth = fb_geom.depth;

    return TRUE;
}

VOID http_fb_stop(VOID)
{
    /* Free the card's shared buffer and close zz9k.library, if the offload
       ever opened it.  Safe when it did not; the next session re-probes. */
    fb_offload = FALSE;
    httpzz_cleanup();

    if (!fb_live)
    {
        /* A start that failed half way frees its own buffers, but a shutdown
           must not depend on that having been the only path. */
        fb_free_buffers();
        return;
    }

    fb_live = FALSE;
    fb_sb   = NULL;
    fb_sock = -1;
    fb_clip_stop();

    /* A viewer that goes away mid-drag leaves a button down, and the machine
       then behaves as if somebody held the mouse.  Released here, the only
       place that knows the far end has gone. */
    if (fb_buttons != 0)
        fb_inject_buttons(0);

    fb_free_buffers();

    /* Last, because this does not return.  Here rather than where the word was
       read, because the session had to end first, so the close frame saying
       why has already gone to the socket. */
    if (fb_reset)
    {
        fb_reset = 0;
        tool_reboot();
    }
}

UWORD http_fb_why(VOID)
{
    return fb_close_code;
}

VOID http_fb_stats(ULONG *frames, ULONG *bytes, ULONG *grab_ticks,
                   ULONG *encode_ticks)
{
    if (frames != NULL)       *frames = fb_frames;
    if (bytes != NULL)        *bytes = fb_bytes;
    if (grab_ticks != NULL)   *grab_ticks = fb_grab_ticks;
    if (encode_ticks != NULL) *encode_ticks = fb_encode_ticks;
}

/* --------------------------------------------------------------- the passes -- */

BOOL http_fb_wants_write(VOID)
{
    if (!fb_live)
        return FALSE;

    return (BOOL)(fb_tx_sent < fb_tx_len || fb_ctl_at < fb_ctl_n ||
                  fb_closing);
}

/*
 * How long the server's WaitSelect() may sleep before the console has work of
 * its own, in microseconds: 0 when it has some now (a frame draining, a word
 * queued, a pass under way, a resync owed, a pass never made), otherwise the
 * time to whichever comes first of the next pass (fb_next_tick) and the
 * pointer's next look (fb_ptr_next).  The socket stays in the read set, so a
 * key, a click or a close wakes the server at once regardless.  Without this
 * the server ticked every 2 ms while a viewer was attached -- 500
 * WaitSelect()s a second, 8.6% of an A1200 + PiStorm32 (Emu68) looking at a
 * still screen whose passes were already half a second apart.
 */
ULONG http_fb_wait_micros(VOID)
{
    ULONG tick;
    ULONG due;

    if (!fb_live || fb_closing)
        return 0;
    if (fb_tx_sent < fb_tx_len || fb_ctl_at < fb_ctl_n)
        return 0;
    if (fb_want_geom || fb_want_pal || fb_want_stat || fb_want_rtg ||
        fb_want_ptr || fb_resync || fb_resync_due || fb_input_left != 0 ||
        fb_clip_changed)
        return 0;
    if (fb_pass_t0 != 0UL || fb_next_tick == 0UL)
        return 0;

    tick = fb_ticks();
    if ((LONG)(fb_next_tick - tick) <= 0L)
        return 0;
    due = fb_next_tick - tick;

    if (fb_ptr_next != 0UL)
    {
        if ((LONG)(fb_ptr_next - tick) <= 0L)
            return 0;
        if (fb_ptr_next - tick < due)
            due = fb_ptr_next - tick;
    }

    return due * 20000UL;               /* fiftieths to microseconds */
}

BOOL http_fb_ready(VOID)
{
    if (!fb_live || fb_closing)
        return FALSE;
    if (fb_tx_sent < fb_tx_len || fb_ctl_at < fb_ctl_n)
        return FALSE;
    if (fb_want_geom || fb_want_pal || fb_want_stat || fb_want_rtg ||
        fb_want_ptr || fb_resync || fb_resync_due || fb_clip_changed)
        return TRUE;
    if (fb_pass_t0 != 0UL || fb_next_tick == 0UL)
        return TRUE;

    return (BOOL)((LONG)(fb_ticks() - fb_next_tick) >= 0L);
}

BOOL http_fb_read(ULONG now)
{
    /* Static for the reason the palette scratch is.  One connection is read
       per pass of the server's loop, so there is never a second reader. */
    static UBYTE scratch[512];
    LONG  got;

    if (!fb_live)
        return FALSE;

    got = tool_sock_recv(fb_sb, fb_sock, scratch, (LONG)sizeof(scratch));

    if (got == 0)
        return FALSE;                   /* the browser hung up */

    if (got < 0)
    {
        LONG err = tool_sock_errno(fb_sb);

        return (err == TOOL_EWOULDBLOCK || err == TOOL_EINTR) ? TRUE : FALSE;
    }

    fb_progress = now;
    fb_pinged   = 0;                    /* anything at all is a live peer */

    (VOID)http_ws_feed(&fb_in, scratch, got, fb_sink, NULL);

    if (fb_in.failed != 0)
    {
        /* The framing is lost and cannot be resynchronised. */
        fb_close_session((UWORD)fb_in.failed);
        return TRUE;
    }

    return TRUE;
}

/* One grab and one encode, or one control word, per pass of the server's loop.
   Nothing is produced while the transmit buffer still holds bytes, so a slow
   client cannot make this build a backlog. */
BOOL http_fb_slice(ULONG now)
{
    ULONG      t0;
    ULONG      t1;
    long       n;
    FbGeometry seen;
    BOOL       palette_moved;
    int        rc;

    (VOID)now;

    if (!fb_live || fb_closing)
        return TRUE;

    /* Still draining, or a pong is waiting to overtake.  Either way there is
       nowhere to put anything. */
    if (fb_tx_sent < fb_tx_len || fb_ctl_at < fb_ctl_n)
        return TRUE;

    /* A refresh that was asked for under the floor is owed one, and this is
       where it comes due. */
    if (fb_resync_due && !fb_resync)
        fb_ask_resync();

    /* And the pointer, which is its own clock: see FB_PTR_EVERY. */
    fb_pointer_poll(fb_ticks());

    if (fb_want_geom)
    {
        rfb_u32 len = rfb_word_geom((char *)&fb_tx[10],
                                    fb_tx_cap - 10UL, &fb_rg);

        if (len == 0UL)
        {
            fb_say("the geometry word did not fit");
            fb_close_saying(HTTP_WS_CLOSE_PROTOCOL, fb_why);
            return TRUE;
        }

        fb_frame_payload(HTTP_WS_EV_TEXT, (ULONG)len);
        fb_want_geom = 0;
        return TRUE;
    }

    /* A format with no palette never has one to send, and every place that
       raises the flag raises it without asking what the format is.  Dropped
       here, in the one place that would act on it. */
    if (fb_want_pal && fb_colours(&fb_geom) == 0UL)
        fb_want_pal = 0;

    if (fb_want_pal)
    {
        rfb_u32 len = rfb_word_pal((char *)&fb_tx[10], fb_tx_cap - 10UL,
                                   fb_pal, (rfb_u32)fb_colours(&fb_geom));

        if (len == 0UL)
        {
            fb_say("the palette word did not fit");
            fb_close_saying(HTTP_WS_CLOSE_PROTOCOL, fb_why);
            return TRUE;
        }

        fb_frame_payload(HTTP_WS_EV_TEXT, (ULONG)len);
        fb_want_pal = 0;
        return TRUE;
    }

    /* What the readback probe measured, once a screen.  Sent rather than
       kept, because nobody has published what an Amiga graphics card costs
       to read back.  An unrecognised word is ignored at the far end. */
    if (fb_want_rtg)
    {
        ULONG len = http_rtg_word((char *)&fb_tx[10], fb_tx_cap - 10UL);

        fb_want_rtg = 0;
        if (len != 0UL)
        {
            fb_frame_payload(HTTP_WS_EV_TEXT, len);
            return TRUE;
        }
    }

    if (fb_want_ptr)
    {
        rfb_pointer w;
        rfb_u32     len;

        w.width   = (rfb_u16)fb_ptr.width;
        w.height  = (rfb_u16)fb_ptr.height;
        w.depth   = (rfb_u16)fb_ptr.depth;
        w.x_scale = (rfb_u16)fb_ptr.x_scale;
        w.y_scale = (rfb_u16)fb_ptr.y_scale;
        w.hot_x   = (rfb_s16)fb_ptr.hot_x;
        w.hot_y   = (rfb_s16)fb_ptr.hot_y;

        len = rfb_word_ptr((char *)&fb_tx[10], fb_tx_cap - 10UL, &w,
                           fb_ptr.rgb, fb_ptr.bits);

        /* A pointer this cannot carry is dropped rather than fatal.  The
           viewer keeps whatever it had, which is its own arrow at worst, and
           nothing else about the session is affected. */
        fb_want_ptr = 0;

        if (len != 0UL)
        {
            fb_frame_payload(HTTP_WS_EV_TEXT, (ULONG)len);
            return TRUE;
        }
    }

    if (fb_clip_changed && !fb_clip_mode && fb_clip_word())
        return TRUE;

    if (fb_want_stat)
    {
        /* An unrecognised word is ignored at the far end, which is what lets
           this go down the same channel without the viewer knowing it. */
        static const char *const tags[8] = { "fbstat f=", " b=", " gt=", " et=",
                                            " tn=", " gn=", " nl=", " bt=" };
        const ULONG values[8] = { fb_frames, fb_bytes, fb_grab_ticks,
                                  fb_encode_ticks, fb_torn, fb_gone_passes,
                                  fb_nolock, fb_busy_ticks };
        ULONG at = 0;
        ULONG f;
        ULONG i;

        for (f = 0; f < 8UL; f++)
        {
            for (i = 0; tags[f][i] != '\0'; i++)
                fb_tx[10 + at++] = (UBYTE)tags[f][i];

            at = fb_put_num(&fb_tx[10], fb_tx_cap - 10UL, at, values[f]);
        }

        fb_frame_payload(HTTP_WS_EV_TEXT, at);
        fb_want_stat = 0;
        return TRUE;
    }

    {
        ULONG tick = fb_ticks();

        /* A signed difference on the continuous, modulo-ULONG clock makes its
           eventual natural wrap harmless. */
        if (fb_next_tick != 0UL && (LONG)(tick - fb_next_tick) < 0L)
            return TRUE;

        /* Nothing is owed until the pass ends and its real cost is known;
           http_fb_write() is what sets the next one.  No floor here: added at
           the first band it fell between that band and the second, so every
           banded pass carried a 20 ms stall one band in -- which is the one
           place the floor cannot be about a screen nobody drew on. */
        fb_next_tick = tick;
        if (fb_next_tick == 0UL)
            fb_next_tick = 1UL;         /* 0 means it has never grabbed */

        /* The clock the duty cycle is charged against starts here, at the
           grab, and stops when the last byte of the frame has gone. */
        fb_frame_t0 = tick;
        if (fb_frame_t0 == 0UL)
            fb_frame_t0 = 1UL;          /* 0 means no frame is in flight */

        /* And the pass's own, which is what the floor is measured from. */
        if (fb_band_ty0 == 0)
        {
            fb_pass_t0 = tick;
            if (fb_pass_t0 == 0UL)
                fb_pass_t0 = 1UL;       /* 0 means no pass is in flight */
        }
    }

    /* gt= is the rest of the grab; et= is the pass that reads the planes. */
    {
        /* The band to produce this pass: FB_BAND_ROWS tile rows, so the work
           between two reads of the socket is bounded by a strip.  A grid
           shorter than one band is a single band covering all of it. */
        /* The offload encodes on the card in ~3 ms/band, so the ~35 ms of
           per-band host overhead (a mailbox round-trip and a WebSocket send
           each) is the whole cost, and 12 of them per frame is what held the
           drag to ~2.75 fps.  So the offload sizes each message to a wire-byte
           budget instead: a cheap frame goes in one call and one send (~16 fps
           on Workbench), a photo backdrop in a few bounded chunks so the viewer
           keeps up; deflate covers the larger messages.  Banding stays for the
           68k readback, whose per-band cost is real and whose responsiveness
           the bands are for. */
        UWORD rows;
        if (fb_offload)
        {
            /* Aim each message at ~FB_OFFLOAD_BUDGET wire bytes, from the last
               frame's bytes-per-tile-row.  Cheap frame -> whole in one send;
               photo backdrop -> bounded chunks so the viewer keeps up. */
            /* Rows = budget / (bytes per row), without the intermediate
               division: an empty frame is fewer bytes than there are rows,
               and bytes per row truncated to 0 used to fall back to
               FB_OFFLOAD_DEFROWS, five card calls a pass on a still screen. */
            ULONG r   = (fb_last_frame_bytes != 0UL)
                        ? (FB_OFFLOAD_BUDGET * (ULONG)fb_enc.tiles_y) /
                          fb_last_frame_bytes
                        : FB_OFFLOAD_DEFROWS;
            if (r < 1UL) r = 1UL;
            if (r > (ULONG)fb_enc.tiles_y) r = (ULONG)fb_enc.tiles_y;
            rows = (UWORD)r;
        }
        else
        {
            rows = (UWORD)((fb_pass_ticks >= (ULONG)FB_BAND_WHEN)
                           ? FB_BAND_ROWS : fb_enc.tiles_y);
        }
        UWORD ty0;
        UWORD ty1;
        rfb_u32 was_dirty = fb_enc.st.tiles_dirty;
        rfb_u32 was_copies = fb_enc.st.copies;

        /* A key is owed an answer and the console knows which band the last
           change was in, so that one is produced before the rest of the pass.
           The pass keeps its place: this is a band BESIDE it and not a band OF
           it, which is why it is only ever taken with a band either side of
           it -- the encoder's per-frame work, the scroll probe at tile row
           zero and the counters a pass closes at the last tile row, then stays
           where it belongs and a chased band is a plain middle one. */
        fb_band_hot = 0;
        if (fb_input_left != 0 && fb_hot_have &&
            fb_pass_ticks >= (ULONG)FB_BAND_WHEN &&
            fb_hot_ty0 != 0 &&
            (ULONG)fb_hot_ty0 + (ULONG)rows < (ULONG)fb_enc.tiles_y &&
            fb_hot_ty0 != fb_band_ty0)
            fb_band_hot = 1;

        ty0 = fb_band_hot ? fb_hot_ty0 : fb_band_ty0;
        ty1 = (UWORD)(ty0 + rows);

        if (ty1 > fb_enc.tiles_y)
            ty1 = (UWORD)fb_enc.tiles_y;

        fb_band_last = (UBYTE)(!fb_band_hot && ty1 >= fb_enc.tiles_y);

        t0 = fb_ticks();
        rc = fb_grab_frame(&fb_geom, &seen, &palette_moved,
                           &fb_tx[10], fb_tx_cap - 10UL, &n,
                           ty0, ty1);
        t1 = fb_ticks();

        /* Where the change was, which is where the next one will be.  Asked of
           the encoder's own counter rather than of the message length, because
           a band that sent nothing still wrote a header. */
        if (rc == FB_GRAB_OK && !palette_moved &&
            fb_enc.st.tiles_dirty != was_dirty)
        {
            fb_hot_ty0  = ty0;
            fb_hot_have = 1;
            fb_input_left = 0;          /* the viewer has its answer */
        }
        if (rc == FB_GRAB_OK && !palette_moved && fb_offload)
        {
            /* The card's band: a frame longer than empty found something.
               A short one (a cursor, a clock digit) counts as one tile, so it
               keeps the still-screen ladder where it is; more is drawing. */
            if (fb_zz_extra != 0L)
            {
                fb_hot_ty0  = ty0;
                fb_hot_have = 1;
                fb_input_left = 0;
                fb_pass_found = 1;
                fb_pass_tiles += (fb_zz_extra <= FB_OFFLOAD_SMALL)
                                 ? 1UL : (ULONG)FB_QUIET_SMALL + 1UL;
            }
            else if (fb_input_left != 0)
                fb_input_left--;
        }
        else if (rc == FB_GRAB_OK && !palette_moved &&
            (fb_enc.st.tiles_dirty != was_dirty ||
             fb_enc.st.copies != was_copies))
        {
            fb_pass_found = 1;
            fb_pass_tiles += (fb_enc.st.tiles_dirty - was_dirty) +
                             (fb_enc.st.copies - was_copies);
        }
        else if (fb_input_left != 0)
        {
            /* Every band and not only a chased one.  A key that draws nothing
               -- a qualifier on its own, a keystroke nothing on the screen is
               listening for -- otherwise leaves the chase set for ever, and
               with it the idle the duty cycle owes: a screen too cheap to be
               banded produces no chased bands at all and would have run flat
               out from the first such key to the next thing that moved. */
            fb_input_left--;
        }

        /* Where the next one starts.  Anything but a clean band restarts the
           pass: half of one picture followed by half of another is worse
           than a repeated frame.  A CLEAN chased band changes nothing here --
           the pass was not the thing that just ran -- but a failed one still
           restarts it, because a screen that changed shape under the session
           leaves both the pass's place and the hot band describing a tile grid
           that is gone. */
        if (rc != FB_GRAB_OK)
        {
            fb_band_ty0 = 0;
            fb_hot_have = 0;
        }
        else if (palette_moved)
        {
            fb_band_ty0 = 0;
        }
        else if (!fb_band_hot)
        {
            fb_band_ty0 = fb_band_last ? 0 : ty1;
        }
    }
    if (t1 >= t0)
        fb_encode_ticks += t1 - t0;

    switch (rc)
    {
    case FB_GRAB_OK:
        break;

    case FB_GRAB_GONE:
        /* No screen this pass, which is what a resolution change looks like.
           The session is not ended and the viewer is told nothing; it gets
           the geom that announces the screen that came back. */
        fb_gone_passes++;

        if (!fb_gone)
        {
            fb_gone    = 1;
            fb_gone_at = fb_ticks();
            return TRUE;
        }

        if ((LONG)(fb_ticks() - fb_gone_at) < (LONG)FB_GONE_GRACE)
            return TRUE;

        fb_say("no screen for 10 s");
        fb_close_saying(HTTP_WS_CLOSE_GOING, fb_why);
        return TRUE;

    case FB_GRAB_UNREADABLE:
        /* A card's screen that could not be read this pass.  Not fatal and
           not a geom: the viewer keeps the picture it has and the next pass
           tries again. */
        fb_nolock++;
        return TRUE;

    case FB_GRAB_VANISHED:
        /* The screen closed while it was being resolved.  Nothing this pass;
           the next one resolves whatever is in front now. */
        return TRUE;

    case FB_GRAB_CHANGED:
        /* The screen changed shape under a live session.  Everything the
           receiver has is about a screen it is not being shown, so the
           buffers are retaken and it is told again. */
        fb_gone = 0;

        if (!fb_take_buffers(&seen))
        {
            fb_close_saying(HTTP_WS_CLOSE_GOING,
                            "the new screen could not be read");
            /* fb_take_buffers() freed the old TX buffer before failing.
               End the session now: http_fb_write() cannot send the queued
               close frame without dereferencing that freed buffer. */
            return FALSE;
        }
        /* A first frame again, against a shadow that is empty again. */
        fb_pass_ticks = FB_BAND_WHEN;
        fb_band_ty0   = 0;
        return TRUE;

    case FB_GRAB_REFUSED:
    default:
        fb_close_saying(HTTP_WS_CLOSE_GOING,
                        (fb_refuse_why != NULL)
                        ? fb_refuse_why
                        : "the front screen could not be read");
        return TRUE;
    }

    /* A screen came back into an empty list at the same shape, so nothing above
       fires and yet the shadow describes a picture that is not there.  The
       barrier is raised by hand, and the frame just encoded is dropped. */
    if (fb_gone)
    {
        fb_gone = 0;
        fb_forget_shadow();
        fb_want_geom = 1;
        fb_want_pal  = 1;
        return TRUE;
    }

    if (palette_moved)
    {
        fb_want_pal = 1;
        return TRUE;                    /* colours before the pixels */
    }

    if (n < 0)
    {
        fb_say("frame encoder failed");
        fb_close_saying(HTTP_WS_CLOSE_PROTOCOL, fb_why);
        return TRUE;
    }

    fb_frame_payload(HTTP_WS_EV_BINARY, (ULONG)n);

    /* The frame the resync promised has gone, so the next refresh is a new
       question rather than a repeat of this one. */
    fb_resync = 0;

    /* Screens and not messages, so f= keeps meaning what it meant before the
       frame was broken into bands.  Bytes are every band's. */
    fb_bytes += (ULONG)n;
    fb_frame_bytes += (ULONG)n;
    if (fb_band_last)
    {
        fb_frames++;
        fb_last_frame_bytes = fb_frame_bytes;   /* feeds adaptive band sizing */
        fb_frame_bytes = 0;
    }

    if (++fb_since_stat >= (ULONG)FB_STAT_EVERY)
    {
        fb_since_stat = 0;
        fb_want_stat  = 1;
    }

    return TRUE;
}

BOOL http_fb_write(ULONG now)
{
    /* Not a liveness signal.  What this end managed to hand the local stack
       says the socket buffer had room and nothing about whether anybody is
       still on the far end.  See http_ws_live_stale(). */
    (VOID)now;

    if (!fb_live)
        return FALSE;

    for (;;)
    {
        if (fb_tx_sent < fb_tx_len)
        {
            LONG sent = tool_sock_send(fb_sb, fb_sock, &fb_tx[fb_tx_sent],
                                       (LONG)(fb_tx_len - fb_tx_sent));

            if (sent < 0)
            {
                LONG err = tool_sock_errno(fb_sb);

                return (err == TOOL_EWOULDBLOCK || err == TOOL_EINTR)
                           ? TRUE : FALSE;
            }

            fb_tx_sent += (ULONG)sent;

            if (fb_tx_sent < fb_tx_len)
                return TRUE;            /* the socket is full for now */
        }

        fb_tx_len  = 0;
        fb_tx_sent = 0;

        /* The frame is out, so what it cost is known: everything from the
           grab to this byte.  Only a frame is charged -- a word queued by
           the slice leaves fb_frame_t0 at zero and passes through. */
        if (fb_frame_t0 != 0UL)
        {
            ULONG done = fb_ticks();
            ULONG cost = (done >= fb_frame_t0) ? (done - fb_frame_t0) : 0UL;
            /* A chased band is not a pass boundary even when it went out
               with the pass at tile row zero: charging one as a pass sets
               fb_pass_ticks to what a single band cost, and the pass after it
               then reads as cheap enough to take whole -- one uninterrupted
               encode of the entire screen, which is the opposite of what the
               chase is for. */
            int   pass_done = (fb_band_ty0 == 0 && !fb_band_hot);
            /* Against the running totals rather than against this band
               alone: a band costs a handful of ticks and dividing one by
               three rounds wrong either way.  What was granted is taken off. */
            ULONG owed;
            ULONG idle;
            ULONG resume;

            fb_busy_ticks += cost;
            fb_pass_acc += cost;
            fb_frame_t0 = 0;

            /* At the end of a screen pass and not between its bands.
               Waiting after every band adds the wait to how long input
               takes to be acted on, with no long encode to interrupt. */
            if (!pass_done)
                return TRUE;

            /* What the pass that just ended cost, which is what decides
               whether the next one is banded.  See FB_BAND_WHEN. */
            fb_pass_ticks = fb_pass_acc;
            fb_pass_acc = 0;

            /* A pass that found a tile or two -- a shell's cursor blinking,
               a clock's digit -- keeps the ladder where it is rather than
               starting it over: on a screen with one blinking cursor the
               reset made every blink four quick passes and the still-screen
               rate 4.7 a second (7.7% of an Emu68 A1200) instead of two.
               More than FB_QUIET_SMALL tiles is somebody drawing.

               The offload takes the same ladder, from the length of what the
               card sent back (fb_zz_extra) rather than the host encoder's
               counters, which do not move while the card encodes. */
            if (fb_pass_found && fb_pass_tiles > (ULONG)FB_QUIET_SMALL)
                fb_quiet = 0;
            else if (!fb_pass_found && fb_quiet < 255 && fb_input_left == 0)
                fb_quiet++;     /* not while a key's answer is being chased:
                                   the chase's empty passes come before the
                                   answer is drawn, and counting them put the
                                   pass that finds it at the 500 ms end */
            fb_pass_found = 0;
            fb_pass_tiles = 0;

            owed = fb_busy_ticks / (ULONG)FB_IDLE_DIVISOR;
            idle = (owed > fb_idle_given) ? (owed - fb_idle_given) : 0UL;

            /* A still screen is looked at less often the longer it has been
               still.  See FB_QUIET_MULT. */
            if (fb_quiet != 0)
            {
                ULONG mult = (fb_quiet > FB_QUIET_MULT)
                             ? (ULONG)FB_QUIET_MULT : (ULONG)fb_quiet;
                ULONG back = fb_pass_ticks * mult;

                ULONG floor = (ULONG)FB_QUIET_FLOOR
                              << ((fb_quiet > 4) ? 4 : (fb_quiet - 1));

                if (back > (ULONG)FB_QUIET_IDLE_MAX)
                    back = (ULONG)FB_QUIET_IDLE_MAX;
                if (floor > (ULONG)FB_QUIET_FLOOR_MAX)
                    floor = (ULONG)FB_QUIET_FLOOR_MAX;
                if (floor > back)
                    back = floor;       /* see FB_QUIET_FLOOR */
                if (back > idle)
                    idle = back;
            }

            /* Except that somebody typed while this pass was running.  The
               share and the floor are both about not spending the machine on
               a screen nobody drew on, and a key that has not been answered
               yet is the one moment that is not what is happening.  Measured
               at a fifth of a second of the wait on the pass that carries a
               keystroke's answer. */
            if (fb_input_left != 0)
                idle = 0UL;

            resume = done + idle;

            /* The floor is about not re-reading a screen nobody drew on, and
               that is a floor on how often a PASS starts.  Measured from where
               this one began, so a pass that already took a fiftieth owes
               nothing and a pass that came in under one waits out the rest.
               Added to the end instead it was a flat 20 ms whatever the pass
               cost, which is a cheaper pass turning into a later frame.

               As a remainder and not as an instant, because the modulo-ULONG
               clock eventually wraps: a pass that straddles that has a start
               later than its end.  A wrap counts as nothing served. */
            if (fb_pass_t0 != 0UL && fb_input_left == 0)
            {
                ULONG since = (done >= fb_pass_t0) ? (done - fb_pass_t0) : 0UL;

                if (since < (ULONG)FB_GRAB_FLOOR &&
                    (ULONG)FB_GRAB_FLOOR - since > idle)
                    resume = done + ((ULONG)FB_GRAB_FLOOR - since);
            }
            fb_pass_t0 = 0;

            /* Credited with what is really being handed back and not with what
               the share asked for, floor included, so the accounting can see
               it is already under the cap.  Banked no further than
               FB_IDLE_BANK past what is owed. */
            {
                ULONG gave = (resume > done) ? (resume - done) : 0UL;
                ULONG bank = owed + (ULONG)FB_IDLE_BANK;

                fb_idle_given += gave;
                if (fb_idle_given > bank)
                    fb_idle_given = bank;
            }

            fb_next_tick = resume;
            if (fb_next_tick == 0UL)
                fb_next_tick = 1UL;
        }

        /* A pong or a close does not wait behind a frame. */
        if (fb_ctl_at < fb_ctl_n)
        {
            ULONG i;

            for (i = 0; i + fb_ctl_at < fb_ctl_n; i++)
                fb_tx[i] = fb_ctl[fb_ctl_at + i];

            fb_tx_len  = i;
            fb_tx_sent = 0;
            fb_ctl_at  = fb_ctl_n;
            continue;
        }

        /* RFC 6455 7.1.1 lets the server shut the socket once it has both
           sent and received a close, and this server is always the one that
           sent last. */
        if (fb_closing)
            return FALSE;

        return TRUE;
    }
}

BOOL http_fb_stale(ULONG now, ULONG timeout)
{
    if (!fb_live)
        return FALSE;

    return (BOOL)(http_ws_live_stale(fb_progress, (int)fb_pinged, now, timeout)
                      ? TRUE : FALSE);
}

BOOL http_fb_idle(ULONG now, ULONG timeout)
{
    if (!fb_live)
        return FALSE;

    if (http_fb_stale(now, timeout))
        return FALSE;

    if (http_ws_live_ping_due(fb_progress, (int)fb_pinged, now, timeout) &&
        fb_ctl_at >= fb_ctl_n)
    {
        fb_control(HTTP_WS_EV_PING, (const UBYTE *)"", 0);
        fb_pinged   = 1;
        fb_progress = now;
    }

    return TRUE;
}

/* A close frame can only go at a frame boundary, so what is already half out is
   pushed first, as far as the socket will take it in one go and no further.  If
   it will not all go, the close is not sent at all. */
VOID http_fb_evict(UWORD code)
{
    UBYTE         frame[HTTP_FB_CTL];
    unsigned long n;
    unsigned long at = 0;

    if (!fb_live || fb_closing)
        return;

    fb_closing    = 1;
    fb_close_code = code;

    while (fb_tx_sent < fb_tx_len)
    {
        LONG sent = tool_sock_send(fb_sb, fb_sock, &fb_tx[fb_tx_sent],
                                   (LONG)(fb_tx_len - fb_tx_sent));

        if (sent <= 0)
            return;

        fb_tx_sent += (ULONG)sent;
    }

    n = http_ws_close_frame(frame, sizeof(frame), code,
                            "taken over by another browser");

    /* Best effort, still without waiting.  Keep consuming positive short
       writes: the caller closes the socket as soon as this returns, so there
       is no later write pass that can finish this control frame. */
    while (at < n)
    {
        LONG sent = tool_sock_send(fb_sb, fb_sock, &frame[at], (LONG)(n - at));

        if (sent <= 0)
            break;

        at += (unsigned long)sent;
    }
}

/* ------------------------------------------------------------ screenshot -- */

/* /screen.png's half.  One picture, read a band at a time between passes of
   the loop: the front screen is locked for the band and let go before a byte
   of it reaches the socket, exactly as a console pass holds it.  Nothing is
   kept between bands but the Screen pointer, and that only to compare: each
   band finds the front screen again and refuses one that is not this one. */

static struct Screen *shot_sc;
static FbGeometry     shot_geom;
static UBYTE          shot_pal[3U * 256U];
static UBYTE          shot_rtg;
static UBYTE          shot_libs;        /* fb_open_libraries() was ours     */
static UBYTE         *shot_idx;         /* one row of indices, planar       */

VOID http_fb_shot_end(VOID)
{
    ami_free(shot_idx);
    shot_idx = NULL;
    shot_sc  = NULL;

    if (shot_libs)
    {
        fb_close_libraries();
        shot_libs = 0;
    }
}

/* The front screen, held, with the geometry checked; NULL with fb_why set.
   `*ilock` is set when it is held by LockIBase() rather than a public lock. */
static struct Screen *shot_hold(BOOL *pub, ULONG *ilock, FbGeometry *g)
{
    struct Screen *sc = fb_lock_front(pub);

    *ilock = 0;
    if (sc == NULL)
    {
        fb_say("there is no screen");
        return NULL;
    }

    if (!*pub)
    {
        *ilock = LockIBase(0);
        if (!fb_listed(sc))
        {
            UnlockIBase(*ilock);
            fb_say("the screen closed");
            return NULL;
        }
    }

    if (fb_geometry_of(sc->RastPort.BitMap, &sc->ViewPort, g, *pub) !=
        FB_GEOM_OK)
    {
        if (fb_refuse_why != NULL)
            fb_say(fb_refuse_why);
        if (*pub)
            UnlockPubScreen(NULL, sc);
        else
            UnlockIBase(*ilock);
        return NULL;
    }

    return sc;
}

static VOID shot_release(struct Screen *sc, BOOL pub, ULONG ilock)
{
    if (pub)
        UnlockPubScreen(NULL, sc);
    else
        UnlockIBase(ilock);
}

BOOL http_fb_shot_begin(HttpFbShot *s)
{
    struct Screen *sc;
    ULONG          ilock;
    BOOL           pub;
    ULONG          i;

    http_fb_shot_end();
    fb_why[0] = '\0';

    /* /info asks without -C, which opened nothing. */
    if (IntuitionBase == NULL)
    {
        if (!fb_open_libraries())
        {
            fb_close_libraries();
            return FALSE;
        }
        shot_libs = 1;
    }

    sc = shot_hold(&pub, &ilock, &shot_geom);
    if (sc == NULL)
    {
        http_fb_shot_end();
        return FALSE;
    }

    s->width   = shot_geom.width;
    s->height  = shot_geom.height;
    s->depth   = shot_geom.depth;
    s->format  = (UBYTE)shot_geom.format;
    shot_rtg   = (UBYTE)RFB_FMT_IS_CHUNKY(shot_geom.format);
    s->colours = 0;

    /* A card's pixels come back as RGB from the card's own library, which
       must not be called under LockIBase(). */
    if (shot_rtg && !pub)
    {
        shot_release(sc, pub, ilock);
        fb_say("the front screen is a private RTG screen");
        http_fb_shot_end();
        return FALSE;
    }

    if (shot_rtg || shot_geom.format == RFB_FMT_HAM6 ||
        shot_geom.format == RFB_FMT_HAM8)
    {
        s->type = HTTP_FB_SHOT_RGB;
        if (!shot_rtg)
            (VOID)fb_read_palette(sc->ViewPort.ColorMap,
                                  fb_colours(&shot_geom), shot_pal);
    }
    else
    {
        ULONG n = fb_colours(&shot_geom);

        memset(shot_pal, 0, sizeof(shot_pal));
        (VOID)fb_read_palette(sc->ViewPort.ColorMap, n, shot_pal);

        /* Extra Half-Brite: 32..63 are 0..31 at half brightness. */
        if (shot_geom.format == RFB_FMT_EHB)
        {
            for (i = 0; i < 96UL; i++)
                shot_pal[96UL + i] = (UBYTE)(shot_pal[i] >> 1);
            n = 64;
        }

        s->type    = HTTP_FB_SHOT_INDEXED;
        s->colours = (UWORD)n;
    }

    shot_sc = sc;
    shot_release(sc, pub, ilock);

    s->pal = shot_pal;

    if (!shot_rtg)
    {
        shot_idx = (UBYTE *)ami_alloc((ULONG)shot_geom.width + 16UL);
        if (shot_idx == NULL)
        {
            fb_say("no memory for a row");
            http_fb_shot_end();
            return FALSE;
        }
    }

    return TRUE;
}

/* A planar row as one index a byte. */
static VOID shot_row_indices(struct BitMap *bm, UWORD y)
{
    UWORD x8;
    UWORD p;
    ULONG off = (ULONG)y * shot_geom.row_stride;
    UWORD bytes = (UWORD)((shot_geom.width + 7U) / 8U);

    memset(shot_idx, 0, (size_t)bytes * 8U);

    for (p = 0; p < shot_geom.depth; p++)
    {
        const UBYTE *plane = (const UBYTE *)bm->Planes[p] + off;
        UBYTE        bit = (UBYTE)(1U << p);
        UBYTE       *o = shot_idx;

        for (x8 = 0; x8 < bytes; x8++, o += 8)
        {
            UBYTE b = plane[x8];

            if (b == 0)
                continue;
            if (b & 0x80) o[0] |= bit;
            if (b & 0x40) o[1] |= bit;
            if (b & 0x20) o[2] |= bit;
            if (b & 0x10) o[3] |= bit;
            if (b & 0x08) o[4] |= bit;
            if (b & 0x04) o[5] |= bit;
            if (b & 0x02) o[6] |= bit;
            if (b & 0x01) o[7] |= bit;
        }
    }
}

/* Indices into PNG's packing, `bits` a pixel, high bits first. */
static VOID shot_pack(UBYTE *dst, UBYTE bits)
{
    UWORD x;
    UWORD w = shot_geom.width;

    if (bits == 8)
    {
        memcpy(dst, shot_idx, (size_t)w);
        return;
    }

    memset(dst, 0, (size_t)((w * bits + 7U) / 8U));
    for (x = 0; x < w; x++)
    {
        UWORD at = (UWORD)(x * bits);

        dst[at >> 3] |= (UBYTE)(shot_idx[x] << (8U - bits - (at & 7U)));
    }
}

/* Hold-And-Modify back to RGB.  A row starts from colour 0, as the display
   does at its left edge. */
static VOID shot_ham(UBYTE *dst)
{
    BOOL  ham8 = (BOOL)(shot_geom.format == RFB_FMT_HAM8);
    UBYTE r = shot_pal[0], g = shot_pal[1], b = shot_pal[2];
    UWORD x;

    for (x = 0; x < shot_geom.width; x++)
    {
        UBYTE v = shot_idx[x];
        UBYTE ctl, data, full;

        if (ham8)
        {
            ctl  = (UBYTE)(v >> 6);
            data = (UBYTE)(v & 63U);
        }
        else
        {
            ctl  = (UBYTE)(v >> 4);
            data = (UBYTE)(v & 15U);
        }

        /* The new upper bits of one channel.  HAM6's four become eight by
           repeating them; HAM8's six keep the old low two. */
        if (ctl == 0)
        {
            r = shot_pal[data * 3U];
            g = shot_pal[data * 3U + 1U];
            b = shot_pal[data * 3U + 2U];
        }
        else
        {
            UBYTE *ch = (ctl == 1) ? &b : (ctl == 2) ? &r : &g;

            full = ham8 ? (UBYTE)((data << 2) | (*ch & 3U))
                        : (UBYTE)((data << 4) | data);
            *ch = full;
        }

        *dst++ = r;
        *dst++ = g;
        *dst++ = b;
    }
}

BOOL http_fb_shot_rows(UWORD y0, UWORD rows, UBYTE *dst, ULONG stride,
                       UBYTE bits)
{
    struct Screen *sc;
    FbGeometry     now;
    ULONG          ilock;
    BOOL           pub;
    BOOL           ok = TRUE;
    UWORD          y;

    if (shot_sc == NULL)
        return FALSE;

    sc = shot_hold(&pub, &ilock, &now);
    if (sc == NULL)
        return FALSE;

    if (sc != shot_sc || !fb_geometry_same(&now, &shot_geom) ||
        (shot_rtg && !pub))
    {
        shot_release(sc, pub, ilock);
        fb_say("the screen changed while it was being read");
        return FALSE;
    }

    if (y0 + (ULONG)rows > shot_geom.height)
        rows = (UWORD)(shot_geom.height - y0);

    if (shot_rtg)
    {
        ok = http_rtg_read_rgb(&sc->RastPort, shot_geom.width, y0, rows,
                               dst, stride);
        if (!ok)
            fb_say("the card would not read back as RGB");
    }
    else
    {
        for (y = 0; y < rows; y++)
        {
            shot_row_indices(sc->RastPort.BitMap, (UWORD)(y0 + y));
            if (shot_geom.format == RFB_FMT_HAM6 ||
                shot_geom.format == RFB_FMT_HAM8)
                shot_ham(dst + (ULONG)y * stride);
            else
                shot_pack(dst + (ULONG)y * stride, bits);
        }
    }

    shot_release(sc, pub, ilock);
    return ok;
}

/* ------------------------------------------------------------------ /input -- */

struct Library *KeymapBase;

/* The units the pointer is scaled by, for the front screen as it is now. */
static BOOL fb_input_units(VOID)
{
    struct Screen *sc;
    ULONG          ilock = 0;
    BOOL           pub;

    sc = fb_lock_front(&pub);
    if (sc == NULL)
        return FALSE;

    if (!pub)
        ilock = LockIBase(0);
    if (pub || fb_listed(sc))
        fb_display_units(sc);
    shot_release(sc, pub, ilock);

    return TRUE;
}

BOOL http_fb_input_ready(VOID)
{
    return fb_in_open;
}

VOID http_fb_input_key(UWORD raw, UWORD qual)
{
    fb_inject_key((rfb_s32)raw, (rfb_s32)qual, TRUE);
    fb_inject_key((rfb_s32)raw, (rfb_s32)qual, FALSE);
}

/* Through the keymap that is in use, so "@" is whatever key makes "@" on
   this machine.  The number of keystrokes, or -1 when one does not map. */
LONG http_fb_input_text(const char *text, ULONG len, UWORD qual)
{
    UBYTE pairs[16];
    ULONG i;
    LONG  done = 0;

    if (KeymapBase == NULL)
        KeymapBase = OpenLibrary((CONST_STRPTR)"keymap.library", 37);
    if (KeymapBase == NULL)
        return -1;

    for (i = 0; i < len; i++)
    {
        LONG n = MapANSI((CONST_STRPTR)&text[i], 1, (STRPTR)pairs,
                         (LONG)(sizeof(pairs) / 2U), NULL);
        LONG k;

        if (n <= 0)
            return -1;

        /* A dead key and the key after it come back as two strokes. */
        for (k = 0; k < n; k++)
        {
            http_fb_input_key(pairs[k * 2], (UWORD)(pairs[k * 2 + 1] | qual));
            done++;
        }
    }

    return done;
}

/* A press and a release at (x, y) on the front screen. */
BOOL http_fb_input_click(LONG x, LONG y, BOOL right)
{
    rfb_s32 mask = right ? (rfb_s32)RFB_BUTTON_RIGHT : (rfb_s32)RFB_BUTTON_LEFT;

    if (!fb_input_units())
        return FALSE;

    fb_inject_pointer((rfb_s32)x, (rfb_s32)y);
    fb_inject_buttons(mask);
    fb_inject_buttons(0);
    return TRUE;
}

VOID http_fb_input_close(VOID)
{
    if (KeymapBase != NULL)
    {
        CloseLibrary(KeymapBase);
        KeymapBase = NULL;
    }
}
