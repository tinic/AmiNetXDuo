/*
 * fbchurn -- keep the front screen changing at a fixed rate, so the /console
 * benchmark (tests/perf/run-console-bench.sh) measures the same work on every
 * build.
 *
 *   fbchurn MODE/K,SECS/N,MODEID/K,WIDTH/N,HEIGHT/N,DEPTH/N
 *
 * MODE is `scroll` (default), `full` or `still`:
 *
 *   scroll  a Shell that prints a line every tick: ScrollRaster() up by one
 *           text line and a new line of text at the bottom, which is what
 *           console.device does.  The encoder sees a vertical scroll.
 *   full    every pixel of the area changes every tick: vertical stripes
 *           eight pixels wide whose pens move on by one each tick.
 *   still   the stripes of `full`, drawn once and left alone.
 *
 * The area is a borderless window over the whole Workbench screen, or WIDTH x
 * HEIGHT of it.  With MODEID (hex) the program opens its own screen of that
 * mode, WIDTH x HEIGHT x DEPTH, and draws on that instead: that is how a
 * chipset screen is put in front of a machine whose Workbench is on a card.
 *
 * One change per Delay(1), a fiftieth of a second, until SECS of wall time
 * have passed or CTRL-C.  Prints fbchurn_ticks=N, the changes drawn, and
 * fbchurn_secs=N at the end.
 *
 * DOS, never stdio: a Shell command has 4 KB of stack.
 *
 * SPDX-License-Identifier: MIT
 */

#include <exec/types.h>
#include <dos/dos.h>
#include <dos/rdargs.h>
#include <graphics/gfxbase.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <utility/tagitem.h>

#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>

struct GfxBase       *GfxBase;
struct IntuitionBase *IntuitionBase;

#define TEMPLATE "MODE/K,SECS/N,MODEID/K,WIDTH/N,HEIGHT/N,DEPTH/N"

enum { A_MODE, A_SECS, A_MODEID, A_WIDTH, A_HEIGHT, A_DEPTH, A_N };

static LONG args[A_N];

static const char line_text[] =
    "fbchurn: the quick brown fox jumps over the lazy dog 0123456789 ";

static ULONG hex_value(const char *s)
{
    ULONG v = 0;

    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    for (; *s != '\0'; s++)
    {
        char c = *s;
        ULONG d;

        if (c >= '0' && c <= '9')
            d = (ULONG)(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = (ULONG)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = (ULONG)(c - 'A' + 10);
        else
            break;
        v = (v << 4) | d;
    }
    return v;
}

static VOID draw_full(struct RastPort *rp, LONG w, LONG h, ULONG pens,
                      ULONG tick)
{
    LONG x;
    ULONG i = tick;

    for (x = 0; x < w; x += 8, i++)
    {
        LONG x1 = x + 7;

        if (x1 >= w)
            x1 = w - 1;
        SetAPen(rp, (ULONG)(i % pens));
        RectFill(rp, x, 0, x1, h - 1);
    }
}

static VOID draw_scroll(struct RastPort *rp, LONG w, LONG h, ULONG pens,
                        ULONG tick)
{
    LONG lh = rp->TxHeight + 1;
    LONG n = (LONG)sizeof(line_text) - 1;
    LONG cols = w / (rp->TxWidth ? rp->TxWidth : 8);
    LONG off = (LONG)(tick % (ULONG)n);

    if (lh < 2 || h <= lh)
        return;
    if (cols > n - off)
        cols = n - off;

    ScrollRaster(rp, 0, lh, 0, 0, w - 1, h - 1);
    SetAPen(rp, (pens > 1) ? 1UL : 0UL);
    Move(rp, 0, h - lh + rp->TxBaseline);
    Text(rp, (CONST_STRPTR)&line_text[off], (ULONG)cols);
}

int main(void)
{
    struct RDArgs  *rda;
    struct Screen  *own = NULL;
    struct Screen  *wb = NULL;
    struct Window  *win = NULL;
    struct RastPort *rp;
    ULONG           secs = 30, ticks = 0, limit, pens;
    LONG            w, h;
    int             full = 0;
    int             still = 0;
    int             rc = RETURN_FAIL;
    struct DateStamp t0;

    GfxBase = (struct GfxBase *)OpenLibrary((CONST_STRPTR)"graphics.library", 39);
    IntuitionBase = (struct IntuitionBase *)
        OpenLibrary((CONST_STRPTR)"intuition.library", 39);
    if (GfxBase == NULL || IntuitionBase == NULL)
        goto out;

    rda = ReadArgs((CONST_STRPTR)TEMPLATE, args, NULL);
    if (rda == NULL)
    {
        PutStr((CONST_STRPTR)"fbchurn_error=args\n");
        goto out;
    }
    if (args[A_MODE] != 0 && ((const char *)args[A_MODE])[0] == 'f')
        full = 1;
    if (args[A_MODE] != 0 && ((const char *)args[A_MODE])[0] == 's' &&
        ((const char *)args[A_MODE])[1] == 't')
        still = 1;
    if (args[A_SECS] != 0)
        secs = *(ULONG *)args[A_SECS];

    if (args[A_MODEID] != 0)
    {
        ULONG mode = hex_value((const char *)args[A_MODEID]);
        ULONG sw = args[A_WIDTH] ? *(ULONG *)args[A_WIDTH] : 640UL;
        ULONG sh = args[A_HEIGHT] ? *(ULONG *)args[A_HEIGHT] : 256UL;
        ULONG sd = args[A_DEPTH] ? *(ULONG *)args[A_DEPTH] : 4UL;

        own = OpenScreenTags(NULL,
                             SA_DisplayID, mode,
                             SA_Width, sw, SA_Height, sh, SA_Depth, sd,
                             SA_ShowTitle, FALSE, SA_Quiet, TRUE,
                             SA_Type, CUSTOMSCREEN,
                             TAG_DONE);
        if (own == NULL)
        {
            PutStr((CONST_STRPTR)"fbchurn_error=screen\n");
            FreeArgs(rda);
            goto out;
        }
        rp = &own->RastPort;
        w = (LONG)sw;
        h = (LONG)sh;
        pens = 1UL << sd;
    }
    else
    {
        wb = LockPubScreen(NULL);
        if (wb == NULL)
        {
            FreeArgs(rda);
            goto out;
        }
        w = args[A_WIDTH] ? (LONG)*(ULONG *)args[A_WIDTH] : wb->Width;
        h = args[A_HEIGHT] ? (LONG)*(ULONG *)args[A_HEIGHT] : wb->Height;
        if (w > wb->Width) w = wb->Width;
        if (h > wb->Height) h = wb->Height;
        win = OpenWindowTags(NULL,
                             WA_PubScreen, (ULONG)wb,
                             WA_Left, 0, WA_Top, 0,
                             WA_Width, (ULONG)w, WA_Height, (ULONG)h,
                             WA_Borderless, TRUE, WA_Activate, FALSE,
                             WA_RMBTrap, TRUE, WA_SimpleRefresh, TRUE,
                             TAG_DONE);
        UnlockPubScreen(NULL, wb);
        if (win == NULL)
        {
            PutStr((CONST_STRPTR)"fbchurn_error=window\n");
            FreeArgs(rda);
            goto out;
        }
        rp = win->RPort;
        pens = 1UL << (wb->RastPort.BitMap->Depth > 8
                       ? 8 : wb->RastPort.BitMap->Depth);
        if (pens > 8UL)
            pens = 8UL;
    }
    FreeArgs(rda);

    SetAPen(rp, 0);
    RectFill(rp, 0, 0, w - 1, h - 1);

    /* Wall time, not a count of changes: a change that takes longer than a
       tick to draw must not stretch the run past SECS. */
    limit = secs * 50UL;
    DateStamp(&t0);
    for (;;)
    {
        struct DateStamp now;
        ULONG elapsed;

        DateStamp(&now);
        elapsed = (ULONG)(now.ds_Days - t0.ds_Days) * 24UL * 60UL * 50UL * 60UL
                + (ULONG)(now.ds_Minute - t0.ds_Minute) * 60UL * 50UL
                + (ULONG)(now.ds_Tick - t0.ds_Tick);
        if (elapsed >= limit)
            break;
        if (SetSignal(0, 0) & SIGBREAKF_CTRL_C)
            break;
        if (still)
        {
            if (ticks == 0)
                draw_full(rp, w, h, pens, 0);
        }
        else if (full)
            draw_full(rp, w, h, pens, ticks);
        else
            draw_scroll(rp, w, h, pens, ticks);
        ticks++;
        Delay(1);
    }

    {
        LONG out[2];

        out[0] = (LONG)ticks;
        out[1] = (LONG)secs;
        VPrintf((CONST_STRPTR)"fbchurn_ticks=%ld fbchurn_secs=%ld\n", out);
    }
    rc = RETURN_OK;

out:
    if (win != NULL)
        CloseWindow(win);
    if (own != NULL)
        CloseScreen(own);
    if (IntuitionBase != NULL)
        CloseLibrary((struct Library *)IntuitionBase);
    if (GfxBase != NULL)
        CloseLibrary((struct Library *)GfxBase);
    return rc;
}
