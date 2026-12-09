/*
 * A PNG writer for /screen.png that never holds the picture.  See httppng.h.
 *
 * SPDX-License-Identifier: MIT
 */

#include "httppng.h"

#define PNG_BLOCK_MAX   65535UL     /* a stored deflate block's longest   */
#define PNG_ADLER_MOD   65521UL
/* Bytes the Adler sums can take before b can pass 2^32: zlib's NMAX. */
#define PNG_ADLER_RUN   5552UL

/* Sixteen entries and two lookups a byte, not 256 and one: a kilobyte of
   table is a kilobyte of a resident C: command for every user, and the
   screen goes out at the network's speed, not the CRC's. */
static const unsigned long png_crc_nibble[16] =
{
    0x00000000UL, 0x1db71064UL, 0x3b6e20c8UL, 0x26d930acUL,
    0x76dc4190UL, 0x6b6b51f4UL, 0x4db26158UL, 0x5005713cUL,
    0xedb88320UL, 0xf00f9344UL, 0xd6d6a3e8UL, 0xcb61b38cUL,
    0x9b64c2b0UL, 0x86d3d2d4UL, 0xa00ae278UL, 0xbdbdf21cUL
};

unsigned long http_png_crc(unsigned long crc, const unsigned char *buf,
                           unsigned long len)
{
    crc = ~crc & 0xffffffffUL;

    while (len-- != 0UL)
    {
        crc ^= *buf++;
        crc = (crc >> 4) ^ png_crc_nibble[crc & 15UL];
        crc = (crc >> 4) ^ png_crc_nibble[crc & 15UL];
    }

    return ~crc & 0xffffffffUL;
}

static void png_adler(HttpPng *p, const unsigned char *buf, unsigned long len)
{
    unsigned long a = p->adler_a;
    unsigned long b = p->adler_b;

    while (len != 0UL)
    {
        unsigned long run = (len < PNG_ADLER_RUN) ? len : PNG_ADLER_RUN;

        len -= run;
        while (run-- != 0UL)
        {
            a += *buf++;
            b += a;
        }
        a %= PNG_ADLER_MOD;
        b %= PNG_ADLER_MOD;
    }

    p->adler_a = a;
    p->adler_b = b;
}

static unsigned char *png_be32(unsigned char *o, unsigned long v)
{
    o[0] = (unsigned char)(v >> 24);
    o[1] = (unsigned char)(v >> 16);
    o[2] = (unsigned char)(v >> 8);
    o[3] = (unsigned char)v;
    return o + 4;
}

unsigned char http_png_bits_for(unsigned long colours)
{
    if (colours <= 2UL)  return 1;
    if (colours <= 4UL)  return 2;
    if (colours <= 16UL) return 4;
    return 8;
}

static unsigned long png_row_bytes(unsigned long width, unsigned int type,
                                   unsigned int bits)
{
    if (type == HTTP_PNG_RGB)
        return (bits == 8U) ? width * 3UL : 0UL;

    if (type != HTTP_PNG_INDEXED ||
        (bits != 1U && bits != 2U && bits != 4U && bits != 8U))
        return 0UL;

    return (width * bits + 7UL) / 8UL;
}

/* The zlib payload: every row with its filter byte, cut into stored blocks
   of five bytes of head each. */
static unsigned long png_raw(unsigned long width, unsigned long height,
                             unsigned int type, unsigned int bits)
{
    unsigned long rb = png_row_bytes(width, type, bits);

    if (rb == 0UL || height == 0UL || width == 0UL)
        return 0UL;

    return (rb + 1UL) * height;
}

static unsigned long png_zlib_len(unsigned long raw)
{
    unsigned long blocks = (raw + PNG_BLOCK_MAX - 1UL) / PNG_BLOCK_MAX;

    return 2UL + raw + 5UL * blocks + 4UL;
}

unsigned long http_png_size(unsigned long width, unsigned long height,
                            unsigned int type, unsigned int bits,
                            unsigned long colours)
{
    unsigned long raw = png_raw(width, height, type, bits);
    unsigned long size;

    if (raw == 0UL)
        return 0UL;

    size = 8UL + 25UL;
    if (type == HTTP_PNG_INDEXED)
    {
        if (colours == 0UL || colours > 256UL)
            return 0UL;
        size += 12UL + 3UL * colours;
    }

    return size + 12UL + png_zlib_len(raw) + 12UL;
}

/* A whole small chunk: length, type, data, CRC. */
static unsigned char *png_chunk(unsigned char *o, const char *type,
                                const unsigned char *data, unsigned long len)
{
    unsigned char *start = o + 4;
    unsigned long  i;

    o = png_be32(o, len);
    for (i = 0; i < 4UL; i++)
        *o++ = (unsigned char)type[i];
    for (i = 0; i < len; i++)
        *o++ = data[i];

    return png_be32(o, http_png_crc(0, start, len + 4UL));
}

unsigned long http_png_begin(HttpPng *p, unsigned long width,
                             unsigned long height, unsigned int type,
                             unsigned int bits, const unsigned char *pal,
                             unsigned long colours, unsigned char *out)
{
    static const unsigned char sig[8] =
        { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
    unsigned char  ihdr[13];
    unsigned char *o = out;
    unsigned long  raw = png_raw(width, height, type, bits);
    unsigned long  i;

    if (raw == 0UL || http_png_size(width, height, type, bits, colours) == 0UL)
        return 0UL;

    p->width      = width;
    p->height     = height;
    p->row_bytes  = png_row_bytes(width, type, bits);
    p->raw_left   = raw;
    p->block_left = 0;
    p->adler_a    = 1;
    p->adler_b    = 0;
    p->rows_done  = 0;
    p->type       = (unsigned char)type;
    p->bits       = (unsigned char)bits;
    p->colours    = (unsigned short)colours;

    for (i = 0; i < 8UL; i++)
        *o++ = sig[i];

    (void)png_be32(ihdr, width);
    (void)png_be32(ihdr + 4, height);
    ihdr[8]  = (unsigned char)bits;
    ihdr[9]  = (unsigned char)type;
    ihdr[10] = 0;                       /* deflate                         */
    ihdr[11] = 0;                       /* adaptive filtering, type 0 only */
    ihdr[12] = 0;                       /* not interlaced                  */
    o = png_chunk(o, "IHDR", ihdr, 13UL);

    if (type == HTTP_PNG_INDEXED)
        o = png_chunk(o, "PLTE", pal, 3UL * colours);

    /* The IDAT head: its length is the zlib stream's, known now. */
    o = png_be32(o, png_zlib_len(raw));
    o[0] = 'I'; o[1] = 'D'; o[2] = 'A'; o[3] = 'T';
    /* zlib: deflate, 32 KB window, no dictionary, check bits for 0x78. */
    o[4] = 0x78;
    o[5] = 0x01;
    p->crc = http_png_crc(0, o, 6UL);
    o += 6;

    return (unsigned long)(o - out);
}

unsigned long http_png_row_max(const HttpPng *p)
{
    return p->row_bytes + 1UL +
           5UL * ((p->row_bytes + 1UL) / PNG_BLOCK_MAX + 2UL);
}

/* Bytes of payload into `o`, with a stored block's head wherever one starts. */
static unsigned long png_put(HttpPng *p, unsigned char *o,
                             const unsigned char *src, unsigned long len)
{
    unsigned long wrote = 0;

    while (len != 0UL)
    {
        unsigned long take;

        if (p->block_left == 0UL)
        {
            unsigned long n = (p->raw_left < PNG_BLOCK_MAX)
                                  ? p->raw_left : PNG_BLOCK_MAX;
            unsigned char *h = o + wrote;

            h[0] = (unsigned char)((n == p->raw_left) ? 1 : 0); /* BFINAL */
            h[1] = (unsigned char)n;
            h[2] = (unsigned char)(n >> 8);
            h[3] = (unsigned char)~n;
            h[4] = (unsigned char)(~n >> 8);
            p->crc = http_png_crc(p->crc, h, 5UL);
            wrote += 5UL;
            p->block_left = n;
        }

        take = (len < p->block_left) ? len : p->block_left;
        {
            unsigned char *d = o + wrote;
            unsigned long  i;

            for (i = 0; i < take; i++)
                d[i] = src[i];
            p->crc = http_png_crc(p->crc, d, take);
            png_adler(p, d, take);
        }

        wrote         += take;
        src           += take;
        len           -= take;
        p->block_left -= take;
        p->raw_left   -= take;
    }

    return wrote;
}

unsigned long http_png_row(HttpPng *p, const unsigned char *row,
                           unsigned char *out)
{
    static const unsigned char none = 0;   /* filter type 0               */
    unsigned long n;

    if (p->rows_done >= p->height)
        return 0UL;

    n  = png_put(p, out, &none, 1UL);
    n += png_put(p, out + n, row, p->row_bytes);
    p->rows_done++;

    return n;
}

unsigned long http_png_end(HttpPng *p, unsigned char *out)
{
    static const unsigned char iend[12] =
        { 0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82 };
    unsigned char *o = out;
    unsigned long  i;

    if (p->rows_done != p->height || p->raw_left != 0UL)
        return 0UL;

    o = png_be32(o, (p->adler_b << 16) | p->adler_a);
    p->crc = http_png_crc(p->crc, out, 4UL);
    o = png_be32(o, p->crc);

    for (i = 0; i < 12UL; i++)
        *o++ = iend[i];

    return (unsigned long)(o - out);
}
