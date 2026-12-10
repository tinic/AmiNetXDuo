/*
 * A card's row into the console's.  See httprtgcvt.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include "httprtgcvt.h"

typedef unsigned char  cvt_u8;
typedef unsigned short cvt_u16;
typedef unsigned int   cvt_u32;     /* int, not long: long is 64 bits on a host */

typedef char cvt_u32_is_four_bytes[(sizeof(cvt_u32) == 4) ? 1 : -1];

/* The longword paths below load and store whole longwords.  The Amiga is
   big-endian and the wire is too, so there both are plain moves; a
   little-endian host, where test/test_httprtgcvt.c runs, swaps at the edges
   so the same arithmetic in the middle is tested. */
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#define CVT_LE 1
#define CVT_BE32(x) __builtin_bswap32(x)
#else
#define CVT_LE 0
#define CVT_BE32(x) (x)
#endif

/* Where byte k of a four-byte pixel sits in a native longword load. */
#define CVT_SHIFT(k) (CVT_LE ? 8U * (cvt_u32)(k) : 24U - 8U * (cvt_u32)(k))

/* A 16-bit pixel repacked as R5G6B5. Five bits of green become six by repeating
   the top bit at the bottom, so 0x1F stays full scale. */
static cvt_u16 rtg_565_from16(cvt_u16 v, cvt_u8 layout)
{
    cvt_u16 r = 0, g = 0, b = 0;

    switch (layout)
    {
    case RTG_L_R555:
        r = (cvt_u16)((v >> 10) & 0x1FU);
        g = (cvt_u16)((v >> 5) & 0x1FU);
        b = (cvt_u16)(v & 0x1FU);
        g = (cvt_u16)((g << 1) | (g >> 4));
        break;

    case RTG_L_B565:
        b = (cvt_u16)((v >> 11) & 0x1FU);
        g = (cvt_u16)((v >> 5) & 0x3FU);
        r = (cvt_u16)(v & 0x1FU);
        break;

    case RTG_L_B555:
        b = (cvt_u16)((v >> 10) & 0x1FU);
        g = (cvt_u16)((v >> 5) & 0x1FU);
        r = (cvt_u16)(v & 0x1FU);
        g = (cvt_u16)((g << 1) | (g >> 4));
        break;

    default:
        return v;                       /* RTG_L_R565 is the wire format */
    }

    return (cvt_u16)((r << 11) | (g << 5) | b);
}

/* Byte loads throughout: a 24-bit mode puts the odd pixel on an odd address,
   and a 68000 traps on that. */
static void rtg_row16(cvt_u8 *dst, const cvt_u8 *src, cvt_u16 pixels,
                      cvt_u8 layout, cvt_u8 swap)
{
    cvt_u16 i;

    for (i = 0; i < pixels; i++)
    {
        cvt_u16 v;

        if (swap != 0)
            v = (cvt_u16)(((cvt_u16)src[1] << 8) | (cvt_u16)src[0]);
        else
            v = (cvt_u16)(((cvt_u16)src[0] << 8) | (cvt_u16)src[1]);

        v = rtg_565_from16(v, layout);
        dst[0] = (cvt_u8)(v >> 8);
        dst[1] = (cvt_u8)v;
        src += 2;
        dst += 2;
    }
}

static void rtg_row8(cvt_u8 *dst, const cvt_u8 *src, cvt_u16 pixels,
                     const RtgSrcFmt *f)
{
    cvt_u8 step = f->step;
    cvt_u8 ro = f->r;
    cvt_u8 go = f->g;
    cvt_u8 bo = f->b;
    cvt_u16 i;

    for (i = 0; i < pixels; i++)
    {
        cvt_u16 v = (cvt_u16)((((cvt_u16)(src[ro] >> 3)) << 11) |
                              (((cvt_u16)(src[go] >> 2)) << 5) |
                              ((cvt_u16)(src[bo] >> 3)));

        dst[0] = (cvt_u8)(v >> 8);
        dst[1] = (cvt_u8)v;
        src += step;
        dst += 2;
    }
}

/*
 * A 32-bit pixel a longword at a time: one load a pixel instead of three
 * byte loads, and two pixels' worth of R5G6B5 stored in one longword.  It is
 * what a truecolour Workbench on a PiStorm's RTG is, B8G8R8A8.  On an
 * A1200 + PiStorm32 (Emu68) it took the readback of an 800x600 pass from
 * 18.6 to 16.5 ms; the rest is the driver's blit.  The same pixels as
 * rtg_row8() to the bit; test/test_httprtgcvt.c holds the two to that.
 */
static void rtg_row32(cvt_u8 *dst, const cvt_u8 *src, cvt_u16 pixels,
                      const RtgSrcFmt *f)
{
    const cvt_u32 rs = CVT_SHIFT(f->r);
    const cvt_u32 gs = CVT_SHIFT(f->g);
    const cvt_u32 bs = CVT_SHIFT(f->b);
    const cvt_u32 *s = (const cvt_u32 *)(const void *)src;
    cvt_u32       *d = (cvt_u32 *)(void *)dst;
    cvt_u32        i = pixels;

    while (i >= 2u)
    {
        cvt_u32 a = s[0];
        cvt_u32 b = s[1];
        cvt_u32 pa = (((a >> rs) & 0xF8u) << 8) | (((a >> gs) & 0xFCu) << 3) |
                     (((a >> bs) & 0xF8u) >> 3);
        cvt_u32 pb = (((b >> rs) & 0xF8u) << 8) | (((b >> gs) & 0xFCu) << 3) |
                     (((b >> bs) & 0xF8u) >> 3);

        *d++ = CVT_BE32((pa << 16) | pb);
        s += 2;
        i -= 2u;
    }

    if (i != 0u)
        rtg_row8((cvt_u8 *)(void *)d, (const cvt_u8 *)(const void *)s, 1, f);
}

/* R5G6B5 with the two bytes of every pixel the other way round, which is what
   Picasso96 gives a 16-bit screen on nearly every board -- the mode is named
   R5G6B5PC.  The channels are already the wire's, so the whole conversion is a
   byte swap, and a longword at a time does two pixels in one pass over the row.
   Through rtg_row16() above this was the slowest thing in the readback: it held
   every lock route to 2.7 MB/s on an emulated 68030, which is under an eighth
   of what p96ReadPixelArray converts at, so the probe picked the driver call
   and a mapping the console could have read directly went unused. */
static void rtg_row_swap16(cvt_u8 *dst, const cvt_u8 *src, cvt_u16 pixels)
{
    cvt_u16 i = pixels;

    /* Both ends longword-aligned, which a card row and the staging buffer are
       unless one of them starts on an odd pixel.  A 68000 traps on the wide
       load when they do not, so the test is correctness before it is speed. */
    if ((((unsigned long)dst | (unsigned long)src) & 3UL) == 0UL)
    {
        cvt_u32       *d = (cvt_u32 *)(void *)dst;
        const cvt_u32 *s = (const cvt_u32 *)(const void *)src;

        /* Eight pixels a turn.  The swap itself is four instructions on a
           68020 and the loop around it was most of what a two-pixel body
           cost. */
        while (i >= 8u)
        {
            cvt_u32 a = s[0], b = s[1], c = s[2], e = s[3];

            d[0] = ((a & 0xFF00FF00U) >> 8) | ((a & 0x00FF00FFU) << 8);
            d[1] = ((b & 0xFF00FF00U) >> 8) | ((b & 0x00FF00FFU) << 8);
            d[2] = ((c & 0xFF00FF00U) >> 8) | ((c & 0x00FF00FFU) << 8);
            d[3] = ((e & 0xFF00FF00U) >> 8) | ((e & 0x00FF00FFU) << 8);
            s += 4;
            d += 4;
            i = (cvt_u16)(i - 8u);
        }

        while (i >= 2u)
        {
            cvt_u32 v = *s++;

            *d++ = ((v & 0xFF00FF00U) >> 8) | ((v & 0x00FF00FFU) << 8);
            i = (cvt_u16)(i - 2u);
        }

        dst = (cvt_u8 *)(void *)d;
        src = (const cvt_u8 *)(const void *)s;
    }

    while (i-- != 0u)
    {
        cvt_u8 lo = src[0];

        dst[0] = src[1];
        dst[1] = lo;
        src += 2;
        dst += 2;
    }
}

void rtg_cvt_row(unsigned char *dst, const unsigned char *src,
                 unsigned short pixels, const RtgSrcFmt *f)
{
    if (f->step == 4)
    {
        /* The wide path wants both ends on a longword, which a card row and
           the staging buffer are; a 68000 traps on the wide load when they
           are not, so the test is correctness before it is speed. */
        if ((((unsigned long)dst | (unsigned long)src) & 3UL) == 0UL)
            rtg_row32(dst, src, pixels, f);
        else
            rtg_row8(dst, src, pixels, f);
        return;
    }

    if (f->step != 2)
    {
        rtg_row8(dst, src, pixels, f);
        return;
    }

    /* The two cases a 16-bit screen is really in.  Neither reaches the general
       loop, which is left for the 15-bit layouts that have to repack green. */
    if (f->layout == RTG_L_R565)
    {
        if (f->swap == 0)
            memcpy(dst, src, (size_t)pixels * 2u);   /* already the wire's */
        else
            rtg_row_swap16(dst, src, pixels);
        return;
    }

    rtg_row16(dst, src, pixels, f->layout, f->swap);
}
