/* Tests for httppng.c, the PNG writer behind /screen.png.
 *
 * A tiny indexed image is compared byte for byte with the file Python's
 * zlib.compress(raw, 0) and binascii CRCs make.  Larger images, RGB and
 * indexed, cross the 65,535-byte stored-block limit and are taken apart
 * again here: every chunk CRC by a bitwise CRC-32, every stored block's
 * LEN/NLEN, the Adler-32 by a plain sum, the pixels against what went in,
 * and the length against http_png_size(), which is the Content-Length.
 *
 * SPDX-License-Identifier: MIT
 */

#include "httppng.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        checks++;                                                            \
        if (!(cond)) {                                                       \
            failures++;                                                      \
            printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
        }                                                                    \
    } while (0)

/* Made with Python: 3x2, 2 bits a pixel, four colours. */
static const unsigned char tiny_png[] =
{
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x02,
    0x02, 0x03, 0x00, 0x00, 0x00, 0xe0, 0x1a, 0x8e, 0x89, 0x00, 0x00, 0x00,
    0x0c, 0x50, 0x4c, 0x54, 0x45, 0x00, 0x00, 0x00, 0xff, 0x00, 0x00, 0x00,
    0xff, 0x00, 0x00, 0x00, 0xff, 0x9b, 0xc0, 0x13, 0xdc, 0x00, 0x00, 0x00,
    0x0f, 0x49, 0x44, 0x41, 0x54, 0x78, 0x01, 0x01, 0x04, 0x00, 0xfb, 0xff,
    0x00, 0x1b, 0x00, 0xe4, 0x01, 0x39, 0x01, 0x00, 0x27, 0xd7, 0x7a, 0x3a,
    0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82
};

static unsigned long be32(const unsigned char *p)
{
    return ((unsigned long)p[0] << 24) | ((unsigned long)p[1] << 16) |
           ((unsigned long)p[2] << 8) | (unsigned long)p[3];
}

/* The textbook bit-at-a-time CRC, independent of the table in httppng.c. */
static unsigned long crc_bitwise(const unsigned char *p, unsigned long n)
{
    unsigned long c = 0xffffffffUL;
    int           k;

    while (n-- != 0UL)
    {
        c ^= *p++;
        for (k = 0; k < 8; k++)
            c = (c & 1UL) ? (c >> 1) ^ 0xedb88320UL : (c >> 1);
    }

    return c ^ 0xffffffffUL;
}

/* Write a whole image through the API into one buffer. */
static unsigned long encode(unsigned char *out, unsigned long w,
                            unsigned long h, unsigned int type,
                            unsigned int bits, const unsigned char *pal,
                            unsigned long colours, const unsigned char *pix)
{
    HttpPng       p;
    unsigned long n = http_png_begin(&p, w, h, type, bits, pal, colours, out);
    unsigned long y;

    CHECK(n > 0UL && n <= HTTP_PNG_HEAD_MAX);
    for (y = 0; y < h; y++)
    {
        unsigned long r = http_png_row(&p, pix + y * p.row_bytes, out + n);

        CHECK(r <= http_png_row_max(&p));
        n += r;
    }
    CHECK(http_png_row(&p, pix, out + n) == 0UL);   /* no row past the end */
    n += http_png_end(&p, out + n);

    return n;
}

/* Take a file apart and check it.  Returns the raw scanlines in `raw`. */
static void verify(const unsigned char *f, unsigned long len,
                   unsigned long w, unsigned long h, unsigned char *raw,
                   unsigned long raw_len)
{
    unsigned long at = 8;
    unsigned long got = 0;
    int           seen_iend = 0;

    CHECK(memcmp(f, "\x89PNG\r\n\x1a\n", 8) == 0);

    while (at + 12UL <= len)
    {
        unsigned long n = be32(f + at);
        const unsigned char *type = f + at + 4;

        CHECK(at + 12UL + n <= len);
        CHECK(crc_bitwise(type, n + 4UL) == be32(f + at + 8 + n));

        if (memcmp(type, "IHDR", 4) == 0)
        {
            CHECK(be32(type + 4) == w);
            CHECK(be32(type + 8) == h);
        }
        else if (memcmp(type, "IDAT", 4) == 0)
        {
            const unsigned char *z = type + 4;
            unsigned long zi = 2;
            unsigned long a = 1, b = 0, i;
            int final = 0;

            CHECK(z[0] == 0x78 && ((z[0] << 8) | z[1]) % 31 == 0);
            while (!final && zi + 5UL <= n)
            {
                unsigned long bl = (unsigned long)z[zi + 1] | ((unsigned long)z[zi + 2] << 8);
                unsigned long nl = (unsigned long)z[zi + 3] | ((unsigned long)z[zi + 4] << 8);

                final = z[zi] & 1;
                CHECK((z[zi] & 6) == 0);            /* stored */
                CHECK((bl ^ 0xffffUL) == nl);
                CHECK(got + bl <= raw_len);
                if (got + bl > raw_len)
                    return;
                memcpy(raw + got, z + zi + 5, bl);
                got += bl;
                zi += 5UL + bl;
            }
            CHECK(final);
            CHECK(got == raw_len);
            for (i = 0; i < got; i++)
            {
                a = (a + raw[i]) % 65521UL;
                b = (b + a) % 65521UL;
            }
            CHECK(zi + 4UL == n);
            CHECK(be32(z + zi) == ((b << 16) | a));
        }
        else if (memcmp(type, "IEND", 4) == 0)
        {
            seen_iend = 1;
        }

        at += 12UL + n;
    }

    CHECK(seen_iend);
    CHECK(at == len);
}

static void test_tiny(void)
{
    static const unsigned char pal[12] =
        { 0, 0, 0, 255, 0, 0, 0, 255, 0, 0, 0, 255 };
    static const unsigned char pix[2] = { 0x1b, 0xe4 };
    unsigned char out[256];
    unsigned long n;

    CHECK(http_png_bits_for(2) == 1 && http_png_bits_for(4) == 2);
    CHECK(http_png_bits_for(16) == 4 && http_png_bits_for(64) == 8);
    CHECK(http_png_bits_for(256) == 8);

    n = encode(out, 3, 2, HTTP_PNG_INDEXED, 2, pal, 4, pix);
    CHECK(n == sizeof(tiny_png));
    CHECK(n == http_png_size(3, 2, HTTP_PNG_INDEXED, 2, 4));
    CHECK(memcmp(out, tiny_png, sizeof(tiny_png)) == 0);
}

static void test_big(unsigned long w, unsigned long h, unsigned int type,
                     unsigned int bits, unsigned long colours)
{
    unsigned long  rb = (type == HTTP_PNG_RGB) ? w * 3UL : (w * bits + 7UL) / 8UL;
    unsigned long  size = http_png_size(w, h, type, bits, colours);
    unsigned long  raw_len = (rb + 1UL) * h;
    unsigned char *pix = malloc(rb * h);
    unsigned char *out = malloc(size + 64UL);
    unsigned char *raw = malloc(raw_len);
    unsigned char  pal[768];
    unsigned long  i, y, n;

    if (pix == NULL || out == NULL || raw == NULL)
    {
        CHECK(0);
        return;
    }

    for (i = 0; i < rb * h; i++)
        pix[i] = (unsigned char)(i * 7U + (i >> 9));
    for (i = 0; i < sizeof(pal); i++)
        pal[i] = (unsigned char)i;

    n = encode(out, w, h, type, bits, pal, colours, pix);
    CHECK(size != 0UL);
    CHECK(n == size);
    verify(out, n, w, h, raw, raw_len);

    for (y = 0; y < h; y++)
    {
        CHECK(raw[y * (rb + 1UL)] == 0);
        if (memcmp(raw + y * (rb + 1UL) + 1, pix + y * rb, rb) != 0)
        {
            CHECK(0);
            break;
        }
    }

    free(pix);
    free(out);
    free(raw);
}

static void test_refusals(void)
{
    HttpPng       p;
    unsigned char out[HTTP_PNG_HEAD_MAX];

    CHECK(http_png_size(0, 10, HTTP_PNG_RGB, 8, 0) == 0UL);
    CHECK(http_png_size(10, 0, HTTP_PNG_RGB, 8, 0) == 0UL);
    CHECK(http_png_size(10, 10, HTTP_PNG_RGB, 4, 0) == 0UL);
    CHECK(http_png_size(10, 10, HTTP_PNG_INDEXED, 3, 8) == 0UL);
    CHECK(http_png_size(10, 10, HTTP_PNG_INDEXED, 8, 0) == 0UL);
    CHECK(http_png_size(10, 10, HTTP_PNG_INDEXED, 8, 257) == 0UL);
    CHECK(http_png_begin(&p, 10, 10, 1, 8, NULL, 0, out) == 0UL);

    /* An end before every row is refused rather than writing a short file. */
    CHECK(http_png_begin(&p, 2, 2, HTTP_PNG_RGB, 8, NULL, 0, out) > 0UL);
    CHECK(http_png_end(&p, out) == 0UL);
}

int main(void)
{
    CHECK(http_png_crc(0, (const unsigned char *)"123456789", 9) == 0xcbf43926UL);
    CHECK(http_png_crc(http_png_crc(0, (const unsigned char *)"1234", 4),
                       (const unsigned char *)"56789", 5) == 0xcbf43926UL);

    test_tiny();
    test_refusals();
    /* One block and many: 640x256 at 4 bits is 82,176 bytes of payload. */
    test_big(640, 256, HTTP_PNG_INDEXED, 4, 16);
    test_big(640, 512, HTTP_PNG_INDEXED, 8, 256);
    test_big(321, 77, HTTP_PNG_INDEXED, 1, 2);
    test_big(800, 600, HTTP_PNG_RGB, 8, 0);
    /* A row wider than a stored block: 1 + 3 * 30000 bytes. */
    test_big(30000, 3, HTTP_PNG_RGB, 8, 0);

    printf("\n%d checks, %d failure(s)\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
