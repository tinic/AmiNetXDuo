/*
 * httprtgcvt.c against a pixel-at-a-time reference: every source format the
 * console reads, every alignment of both ends and row lengths odd and even,
 * byte for byte.  The reference is the per-pixel loop the console shipped
 * before the longword path, so a pass here is the wire carrying the same
 * pixels it always did.
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "httprtgcvt.h"

static int failures;

static unsigned short ref_565_from16(unsigned short v, unsigned char layout)
{
    unsigned r, g, b;

    switch (layout)
    {
    case RTG_L_R555:
        r = (v >> 10) & 0x1Fu; g = (v >> 5) & 0x1Fu; b = v & 0x1Fu;
        g = (g << 1) | (g >> 4);
        break;
    case RTG_L_B565:
        b = (v >> 11) & 0x1Fu; g = (v >> 5) & 0x3Fu; r = v & 0x1Fu;
        break;
    case RTG_L_B555:
        b = (v >> 10) & 0x1Fu; g = (v >> 5) & 0x1Fu; r = v & 0x1Fu;
        g = (g << 1) | (g >> 4);
        break;
    default:
        return v;
    }
    return (unsigned short)((r << 11) | (g << 5) | b);
}

static void ref_row(unsigned char *dst, const unsigned char *src,
                    unsigned pixels, const RtgSrcFmt *f)
{
    unsigned i;

    for (i = 0; i < pixels; i++)
    {
        unsigned v;

        if (f->step == 2)
        {
            v = f->swap ? ((unsigned)src[1] << 8 | src[0])
                        : ((unsigned)src[0] << 8 | src[1]);
            v = ref_565_from16((unsigned short)v, f->layout);
        }
        else
        {
            v = ((unsigned)(src[f->r] >> 3) << 11) |
                ((unsigned)(src[f->g] >> 2) << 5) |
                (unsigned)(src[f->b] >> 3);
        }
        dst[0] = (unsigned char)(v >> 8);
        dst[1] = (unsigned char)v;
        src += f->step;
        dst += 2;
    }
}

#define MAXPIX 801u

static unsigned char src_buf[MAXPIX * 4u + 16u];
static unsigned char got_buf[MAXPIX * 2u + 16u];
static unsigned char want_buf[MAXPIX * 2u + 16u];

static void check(const RtgSrcFmt *f, unsigned soff, unsigned doff,
                  unsigned pixels)
{
    unsigned char *s = src_buf + soff;

    memset(got_buf, 0x5A, sizeof(got_buf));
    memset(want_buf, 0x5A, sizeof(want_buf));
    rtg_cvt_row(got_buf + doff, s, (unsigned short)pixels, f);
    ref_row(want_buf + doff, s, pixels, f);

    if (memcmp(got_buf, want_buf, sizeof(got_buf)) != 0)
    {
        if (failures < 10)
            printf("FAIL step=%u layout=%u swap=%u rgb=%u%u%u soff=%u "
                   "doff=%u pixels=%u\n", f->step, f->layout, f->swap,
                   f->r, f->g, f->b, soff, doff, pixels);
        failures++;
    }
}

static void sweep(const RtgSrcFmt *f)
{
    static const unsigned lens[] = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 15, 16, 17,
                                     31, 33, 640, 799, 800, 801 };
    unsigned soff, doff, i;

    for (soff = 0; soff < 4u; soff++)
        for (doff = 0; doff < 4u; doff += 2u)
            for (i = 0; i < sizeof(lens) / sizeof(lens[0]); i++)
                check(f, soff, doff, lens[i]);
}

int main(void)
{
    RtgSrcFmt f;
    unsigned i, a, b, c, n = 0;

    srand(1);
    for (i = 0; i < sizeof(src_buf); i++)
        src_buf[i] = (unsigned char)(rand() >> 7);

    /* Sixteen-bit: every layout, both byte orders. */
    for (a = 0; a < 4u; a++)
        for (b = 0; b < 2u; b++)
        {
            memset(&f, 0, sizeof(f));
            f.step = 2; f.layout = (unsigned char)a; f.swap = (unsigned char)b;
            sweep(&f); n++;
        }

    /* Twenty-four and thirty-two: every placement of the three channels the
       pixel has room for, which covers each table entry in httprtg.c and the
       orders no driver has been seen to use. */
    for (i = 3; i <= 4u; i++)
        for (a = 0; a < i; a++)
            for (b = 0; b < i; b++)
                for (c = 0; c < i; c++)
                {
                    if (a == b || a == c || b == c)
                        continue;
                    memset(&f, 0, sizeof(f));
                    f.step = (unsigned char)i;
                    f.r = (unsigned char)a; f.g = (unsigned char)b;
                    f.b = (unsigned char)c;
                    sweep(&f); n++;
                }

    printf("rtgcvt_formats=%u rtgcvt_failures=%d\n", n, failures);
    return failures ? 1 : 0;
}
