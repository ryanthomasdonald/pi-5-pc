/* frame.c - see frame.h. */
#include "frame.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* "Bespoke 5x5", from Raspberry DOOM's src/platform/stats.c: ASCII 32..90,
 * 5 bytes a glyph (one per row, top to bottom), the 5 columns in bits 7..3.
 * Narrow marks are left-aligned in their cell. */
static const uint8_t FONT[59 * 5] = {
    0x00, 0x00, 0x00, 0x00, 0x00,  /* ' ' */
    0x80, 0x80, 0x80, 0x00, 0x80,  /* '!' */
    0xA0, 0xA0, 0x00, 0x00, 0x00,  /* '"' */
    0x50, 0xF8, 0x50, 0xF8, 0x50,  /* '#' */
    0x20, 0x78, 0x20, 0x1E, 0x04,  /* '$' (unused here) */
    0x88, 0x10, 0x20, 0x40, 0x88,  /* '%' (rebuilt) */
    0x60, 0x90, 0x60, 0x90, 0x68,  /* '&' */
    0x80, 0x80, 0x00, 0x00, 0x00,  /* ''' */
    0x40, 0x80, 0x80, 0x80, 0x40,  /* '(' */
    0x80, 0x40, 0x40, 0x40, 0x80,  /* ')' */
    0x50, 0x20, 0x50, 0x00, 0x00,  /* '*' */
    0x00, 0x20, 0x70, 0x20, 0x00,  /* '+' */
    0x00, 0x00, 0x00, 0x80, 0x80,  /* ',' */
    0x00, 0x00, 0xF8, 0x00, 0x00,  /* '-' */
    0x00, 0x00, 0x00, 0x00, 0x80,  /* '.' */
    0x08, 0x10, 0x20, 0x40, 0x80,  /* '/' */
    0xF8, 0x88, 0x88, 0x88, 0xF8,  /* '0' */
    0x20, 0xE0, 0x20, 0x20, 0xF8,  /* '1' */
    0xF8, 0x08, 0xF8, 0x80, 0xF8,  /* '2' */
    0xF8, 0x08, 0xF8, 0x08, 0xF8,  /* '3' */
    0x88, 0x88, 0xF8, 0x08, 0x08,  /* '4' */
    0xF8, 0x80, 0xF8, 0x08, 0xF8,  /* '5' */
    0xF8, 0x80, 0xF8, 0x88, 0xF8,  /* '6' */
    0xF8, 0x08, 0x10, 0x20, 0x20,  /* '7' */
    0xF8, 0x88, 0xF8, 0x88, 0xF8,  /* '8' */
    0xF8, 0x88, 0xF8, 0x08, 0xF8,  /* '9' */
    0x00, 0x80, 0x00, 0x80, 0x00,  /* ':' */
    0x00, 0x80, 0x00, 0x80, 0x80,  /* ';' */
    0x20, 0x40, 0x80, 0x40, 0x20,  /* '<' */
    0x00, 0xF8, 0x00, 0xF8, 0x00,  /* '=' */
    0x80, 0x40, 0x20, 0x40, 0x80,  /* '>' */
    0x70, 0x88, 0x30, 0x00, 0x20,  /* '?' */
    0x70, 0x88, 0xB8, 0x80, 0x70,  /* '@' */
    0xF8, 0x88, 0xF8, 0x88, 0x88,  /* 'A' */
    0xF0, 0x88, 0xF0, 0x88, 0xF0,  /* 'B' */
    0xF8, 0x80, 0x80, 0x80, 0xF8,  /* 'C' */
    0xF0, 0x88, 0x88, 0x88, 0xF0,  /* 'D' */
    0xF8, 0x80, 0xF8, 0x80, 0xF8,  /* 'E' */
    0xF8, 0x80, 0xF0, 0x80, 0x80,  /* 'F' */
    0xF8, 0x80, 0xB8, 0x88, 0xF8,  /* 'G' */
    0x88, 0x88, 0xF8, 0x88, 0x88,  /* 'H' */
    0xF8, 0x20, 0x20, 0x20, 0xF8,  /* 'I' */
    0x18, 0x08, 0x08, 0x88, 0xF8,  /* 'J' */
    0x88, 0x90, 0xE0, 0x90, 0x88,  /* 'K' */
    0x80, 0x80, 0x80, 0x80, 0xF8,  /* 'L' */
    0x88, 0xD8, 0xA8, 0x88, 0x88,  /* 'M' */
    0x88, 0xC8, 0xA8, 0x98, 0x88,  /* 'N' */
    0x70, 0x88, 0x88, 0x88, 0x70,  /* 'O' */
    0xF8, 0x88, 0xF8, 0x80, 0x80,  /* 'P' */
    0x70, 0x88, 0x88, 0x98, 0x78,  /* 'Q' */
    0xF8, 0x88, 0xF8, 0x90, 0x88,  /* 'R' */
    0x78, 0x80, 0x70, 0x08, 0xF0,  /* 'S' */
    0xF8, 0x20, 0x20, 0x20, 0x20,  /* 'T' */
    0x88, 0x88, 0x88, 0x88, 0x70,  /* 'U' */
    0x88, 0x88, 0x88, 0x50, 0x20,  /* 'V' */
    0x88, 0x88, 0xA8, 0xD8, 0x88,  /* 'W' */
    0x88, 0x50, 0x20, 0x50, 0x88,  /* 'X' */
    0x88, 0x50, 0x20, 0x20, 0x20,  /* 'Y' */
    0xF8, 0x10, 0x20, 0x40, 0xF8,  /* 'Z' */
};

static const uint8_t DEGREE[5] = { 0x40, 0xA0, 0x40, 0x00, 0x00 };

static const uint8_t *glyph(char ch)
{
    int c = toupper((unsigned char)ch);
    if (ch == DEG[0])
        return DEGREE;
    return &FONT[(c >= 32 && c <= 90 ? c - 32 : '?' - 32) * 5];
}

static int glyph_width(char c)
{
    const uint8_t *g = glyph(c);
    int all = g[0] | g[1] | g[2] | g[3] | g[4], w = 5;
    if (!all)
        return 3; /* a space */
    while (!(all & (0x80 >> (w - 1))))
        w--;
    return w;
}

void fr_clear(frame *f) { memset(f, 0, sizeof(*f)); }

void fr_set(frame *f, int x, int y, int on)
{
    if (x >= 0 && x < FW && y >= 0 && y < FH)
        f->px[y][x] = on != 0;
}

void fr_fill(frame *f, int x, int y, int w, int h, int on)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            fr_set(f, x + i, y + j, on);
}

void fr_box(frame *f, int x, int y, int w, int h)
{
    fr_fill(f, x, y, w, 1, 1);
    fr_fill(f, x, y + h - 1, w, 1, 1);
    fr_fill(f, x, y, 1, h, 1);
    fr_fill(f, x + w - 1, y, 1, h, 1);
}

void fr_line(frame *f, int x0, int y0, int x1, int y1)
{
    int dx = abs(x1 - x0), dy = -abs(y1 - y0), e = dx + dy;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    for (;;) {
        fr_set(f, x0, y0, 1);
        if (x0 == x1 && y0 == y1)
            return;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}

void fr_ring(frame *f, int cx, int cy, int r, int thick)
{
    int in = r - thick;
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++) {
            int d = x * x + y * y;
            if (d <= r * r + r && d > in * in + in)
                fr_set(f, cx + x, cy + y, 1);
        }
}

void fr_bar(frame *f, int x, int y, int w, int h, int percent)
{
    int p = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    fr_box(f, x, y, w, h);
    fr_fill(f, x + 2, y + 2, (w - 4) * p / 100, h - 4, 1);
}

/* The picture at a place between its pixels, in 1/256ths: smooth when enlarged. */
static int sample(const uint8_t *g, int w, int h, int fx, int fy)
{
    int x = fx < 0 ? 0 : fx >> 8, y = fy < 0 ? 0 : fy >> 8;
    int ax = fx < 0 ? 0 : fx & 255, ay = fy < 0 ? 0 : fy & 255;
    int x1 = x + 1 < w ? x + 1 : x, y1 = y + 1 < h ? y + 1 : y;
    int top = g[y * w + x] * (256 - ax) + g[y * w + x1] * ax;
    int low = g[y1 * w + x] * (256 - ax) + g[y1 * w + x1] * ax;
    return (top * (256 - ay) + low * ay) >> 16;
}

void fr_grey(frame *f, int x, int y, int w, int h, int sc, const uint8_t *grey,
             const uint8_t *alpha)
{
    /* Atkinson's way (the first Macintosh's): what a dot gets wrong is passed on to
     * its neighbours, but only 6/8 of it, which keeps the dark parts clean */
    int err[3][FW + 4] = { { 0 } };
    for (int j = 0; j < h * sc; j++) {
        int *e0 = err[j % 3], *e1 = err[(j + 1) % 3], *e2 = err[(j + 2) % 3];
        for (int i = 0; i < w * sc && i < FW; i++) {
            if (alpha && !alpha[(j / sc) * w + i / sc])
                continue;
            int v = sample(grey, w, h, (i * 2 + 1) * 128 / sc - 128, (j * 2 + 1) * 128 / sc - 128);
            v += e0[i + 1];
            int on = v >= 128, e = (v - (on ? 255 : 0)) / 8;
            fr_set(f, x + i, y + j, on);
            e0[i + 2] += e;
            e0[i + 3] += e;
            e1[i] += e;
            e1[i + 1] += e;
            e1[i + 2] += e;
            e2[i + 1] += e;
        }
        memset(e0, 0, sizeof(err[0]));
    }
}

int fr_text_width(int sc, const char *s)
{
    int w = 0;
    for (; *s; s++)
        w += (glyph_width(*s) + 1) * sc;
    return w ? w - sc : 0;
}

int fr_text(frame *f, int x, int y, int sc, const char *s, int on)
{
    for (; *s; s++) {
        const uint8_t *g = glyph(*s);
        for (int r = 0; r < 5; r++)
            for (int c = 0; c < 5; c++)
                if (g[r] & (0x80 >> c))
                    fr_fill(f, x + c * sc, y + r * sc, sc, sc, on);
        x += (glyph_width(*s) + 1) * sc;
    }
    return x;
}

void fr_text_right(frame *f, int x1, int y, int sc, const char *s)
{
    fr_text(f, x1 - fr_text_width(sc, s), y, sc, s, 1);
}

void fr_text_centre(frame *f, int cx, int y, int sc, const char *s)
{
    fr_text(f, cx - fr_text_width(sc, s) / 2, y, sc, s, 1);
}

void fr_pack(const frame *f, uint8_t out[FH / 8][FW])
{
    memset(out, 0, FH / 8 * FW);
    for (int y = 0; y < FH; y++)
        for (int x = 0; x < FW; x++)
            if (f->px[y][x])
                out[y / 8][x] |= 1 << (y % 8);
}

int fr_write_pgm(const frame *f, const char *path)
{
    FILE *o = fopen(path, "wb");
    if (!o)
        return -1;
    fprintf(o, "P5\n%d %d\n1\n", FW, FH);
    fwrite(f->px, 1, sizeof(f->px), o);
    return fclose(o);
}
