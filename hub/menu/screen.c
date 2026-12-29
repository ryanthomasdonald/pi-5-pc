/* screen.c - see screen.h. */
#include "screen.h"
#include "font.h"
#include "font_typed.h"
#include "video.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

const rgb DARK = { 11, 12, 15 }, GREY = { 74, 77, 86 }, LIGHT = { 176, 180, 190 },
          WHITE = { 235, 235, 235 }, RED = { 255, 70, 50 };
uint32_t *fb;
int W, H;

double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

rgb mix(rgb a, rgb b, float t)
{
    return (rgb){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

void blend(int x, int y, rgb c, float a)
{
    if (x < 0 || y < 0 || x >= W || y >= H)
        return;
    uint32_t p = fb[y * W + x];
    float r = p >> 16 & 255, g = p >> 8 & 255, b = p & 255;
    fb[y * W + x] = 0xff000000u | (uint32_t)(r + (c.r - r) * a + 0.5f) << 16 |
                    (uint32_t)(g + (c.g - g) * a + 0.5f) << 8 | (uint32_t)(b + (c.b - b) * a + 0.5f);
}

int text_at(int x, int y, int sc, const char *s, rgb c, float a)
{
    for (; *s; s++) {
        const uint8_t *g = font_glyph(*s);
        for (int j = 0; j < 5 * sc; j++)
            for (int i = 0; i < 5 * sc; i++)
                if (g[j / sc] & (0x80 >> (i / sc)))
                    blend(x + i, y + j, c, a);
        x += (font_glyph_width(*s) + 1) * sc;
    }
    return x;
}

void text(int cx, int y, int sc, const char *s, rgb c, float a)
{
    text_at(cx - font_width(s) * sc / 2, y, sc, s, c, a);
}

int typed_at(int x, int y, int sc, const char *s, rgb c, float a)
{
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        const uint8_t *g = typed_glyph(ch);
        if (typed_part(ch))
            continue;
        for (int j = 0; j < TYPED_H * sc; j++)
            for (int i = 0; i < 5 * sc; i++)
                if (g[j / sc] & (0x80 >> (i / sc)))
                    blend(x + i, y + j, c, a);
        x += (typed_glyph_width(ch) + 1) * sc;
    }
    return x;
}

/* A soft light behind the chosen title. The steps between such dark shades would show as
 * bands: a pattern of dots hides them. */
void glow(int cy, int half, rgb c, float a)
{
    static const uint8_t bayer[4][4] = {
        { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    for (int y = cy - half; y <= cy + half; y++) {
        if (y < 0 || y >= H)
            continue;
        float v = 1 - (float)abs(y - cy) / half;
        for (int x = 0; x < W; x++) {
            float u = 1 - (float)abs(2 * x - W) / W, k = a * 0.20f * v * v * u * (2 - u);
            float d = (bayer[y & 3][x & 3] + 0.5f) / 16;
            uint32_t p = fb[y * W + x];
            uint32_t r = (uint32_t)((p >> 16 & 255) + c.r * k + d);
            uint32_t g = (uint32_t)((p >> 8 & 255) + c.g * k + d);
            uint32_t b = (uint32_t)((p & 255) + c.b * k + d);
            fb[y * W + x] = 0xff000000u | r << 16 | g << 8 | b;
        }
    }
}

void clear(void)
{
    uint32_t dark = 0xff000000u | (uint32_t)DARK.r << 16 | (uint32_t)DARK.g << 8 | (uint32_t)DARK.b;
    for (int i = 0; i < W * H; i++)
        fb[i] = dark;
}

void box(int x, int y, int w, int h, rgb c, float a)
{
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            blend(x + i, y + j, c, a);
}

void fade(float bright)
{
    if (bright < 1)
        for (int i = 0; i < W * H; i++) {
            uint32_t p = fb[i], k = (uint32_t)(bright * 256);
            fb[i] = 0xff000000u | ((p & 0xff00ff) * k >> 8 & 0xff00ff) |
                    ((p & 0x00ff00) * k >> 8 & 0x00ff00);
        }
}

/* A picture of about 540 to 600 lines, an exact number of times smaller than the screen. */
int open_screen(void)
{
    rv_config cfg;
    rv_info in;
    rv_default_config(&cfg, 960, 600);
    cfg.true_colour = 1;
    if (rv_init(&cfg))
        return -1;
    rv_get_info(&in);
    int k = (in.log_h + 280) / 560;
    k = k < 1 ? 1 : k;
    W = in.log_w / k;
    H = in.log_h / k;
    if (W < 700 || H < 480 || rv_resize(W, H, RS_FIT_ASPECT)) {
        W = 960;    /* (a small screen, or an odd one: this, made to fit) */
        H = 600;
        if (rv_resize(W, H, RS_FIT_ASPECT))
            return -1;
    }
    fprintf(stderr, "menu: %dx%d on %dx%d\n", W, H, in.log_w, in.log_h);
    fb = malloc((size_t)W * H * 4);
    return fb ? 0 : -1;
}
