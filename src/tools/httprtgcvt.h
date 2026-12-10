/*
 * A graphics card's pixels into the console's: one row at a time, from the
 * card's own format into a palette byte or big-endian R5G6B5.
 *
 * Nothing here calls AmigaOS, so test/test_httprtgcvt.c runs this exact code
 * against a per-pixel reference.  httprtg.c owns the formats' names and the
 * routes that fetch the rows.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AMINETXDUO_HTTPRTGCVT_H
#define AMINETXDUO_HTTPRTGCVT_H

#define RTG_L_R565  0U          /* rrrrrggg gggbbbbb */
#define RTG_L_R555  1U          /* xrrrrrgg gggbbbbb */
#define RTG_L_B565  2U          /* bbbbbggg gggrrrrr */
#define RTG_L_B555  3U          /* xbbbbbgg gggrrrrr */

/* One source pixel, once both libraries' numbering is on the same footing.
   `step` is source bytes a pixel, 0 meaning a format this does not read;
   r, g, b are the byte offsets in a 24 or 32-bit pixel. */
typedef struct RtgSrcFmt
{
    unsigned char step;
    unsigned char layout;
    unsigned char swap;
    unsigned char r;
    unsigned char g;
    unsigned char b;
} RtgSrcFmt;

/* One row of `pixels` from the card's format into the wire's: two bytes a
   pixel, big-endian R5G6B5, for every format whose step is 2, 3 or 4.  A
   palette screen (step 1) is a memcpy and does not come here. */
void rtg_cvt_row(unsigned char *dst, const unsigned char *src,
                 unsigned short pixels, const RtgSrcFmt *f);

#endif /* AMINETXDUO_HTTPRTGCVT_H */
