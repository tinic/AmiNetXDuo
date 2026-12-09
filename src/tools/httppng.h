/*
 * A PNG writer for /screen.png that never holds the picture.
 *
 * The image goes out a row at a time into the caller's buffer.  The deflate
 * stream is made of stored blocks, so the whole file length is known before
 * the first byte (http_png_size()) and the answer carries a Content-Length.
 * A compressor was measured against this: on a 68000 the per-byte cost of
 * the CRC and the Adler sum is the same either way, and a compressor adds
 * its own pass and a length nobody knows until the end.
 *
 * Nothing here calls AmigaOS, so test/test_httppng.c runs this exact code.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AMINETXDUO_HTTPPNG_H
#define AMINETXDUO_HTTPPNG_H

/* Colour types, as the IHDR byte says them. */
#define HTTP_PNG_RGB        2U      /* 8 bits a channel, 3 bytes a pixel   */
#define HTTP_PNG_INDEXED    3U      /* 1, 2, 4 or 8 bits a pixel, a PLTE   */

/* Signature, IHDR, the largest PLTE, the IDAT head and the zlib head. */
#define HTTP_PNG_HEAD_MAX   (8UL + 25UL + 12UL + 768UL + 8UL + 2UL)
/* The Adler sum, the IDAT CRC and the IEND chunk. */
#define HTTP_PNG_TAIL       (4UL + 4UL + 12UL)

typedef struct HttpPng
{
    unsigned long width;
    unsigned long height;
    unsigned long row_bytes;    /* packed pixels, without the filter byte  */
    unsigned long raw_left;     /* bytes of the zlib payload still to come */
    unsigned long block_left;   /* of the stored block being written       */
    unsigned long crc;          /* the IDAT chunk's, running               */
    unsigned long adler_a;
    unsigned long adler_b;
    unsigned long rows_done;
    unsigned char type;
    unsigned char bits;
    unsigned short colours;
} HttpPng;

/* Bits a pixel for an indexed image of `colours` entries: 1, 2, 4 or 8. */
unsigned char http_png_bits_for(unsigned long colours);

/* The size of the whole file.  0 when the shape is not one this writes. */
unsigned long http_png_size(unsigned long width, unsigned long height,
                            unsigned int type, unsigned int bits,
                            unsigned long colours);

/* Signature through the zlib header into `out`, which holds at least
   HTTP_PNG_HEAD_MAX.  `pal` is 3 * colours bytes of R, G, B for an indexed
   image and ignored for RGB.  Returns the bytes written, 0 on a bad shape. */
unsigned long http_png_begin(HttpPng *p, unsigned long width,
                             unsigned long height, unsigned int type,
                             unsigned int bits, const unsigned char *pal,
                             unsigned long colours, unsigned char *out);

/* The most one http_png_row() can write: the filter byte, the row and the
   stored-block heads it can cross. */
unsigned long http_png_row_max(const HttpPng *p);

/* One row of `row_bytes` packed pixels.  Returns the bytes written. */
unsigned long http_png_row(HttpPng *p, const unsigned char *row,
                           unsigned char *out);

/* After the last row: the Adler sum, the CRC and IEND, HTTP_PNG_TAIL bytes.
   0 when rows are still owed. */
unsigned long http_png_end(HttpPng *p, unsigned char *out);

/* Exposed for the test: the reflected CRC-32 PNG uses, continued from `crc`
   (start with 0). */
unsigned long http_png_crc(unsigned long crc, const unsigned char *buf,
                           unsigned long len);

#endif /* AMINETXDUO_HTTPPNG_H */
