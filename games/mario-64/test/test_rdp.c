/*
 * test_rdp.c - the rasterizer alone, with scenes that no one would draw: hills with rims, cut out trees, water and smoke,
 * one before the other, anywhere and of any size, on screens of odd sizes. Prints a number for what it painted: the
 * same one on every kind of processor. With the sanitizers (make test) it also says what is out of bounds.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pi.h"
#include "rdp.h"

double pi_now(void) { return 0; }
int pi_setting(const char *name, int other) { return !strcmp(name, "RM64_THREADS") ? 2 : other; }

static uint32_t seed = 1, texels[33 * 33];
static float any(float from, float to)
{
    seed = seed * 1664525u + 1013904223u;
    return from + (to - from) * (float)(seed >> 8) / (float)(1 << 24);
}

int main(void)
{
    static const int sizes[][2] = { { 1920, 1200 }, { 1366, 768 }, { 853, 477 }, { 320, 240 }, { 61, 35 } };
    uint32_t sum = 2166136261u;
    double smoke = 0;

    for (int i = 0; i < 33 * 33; i++) {
        float x = (float)(i % 33) - 16, y = (float)(i / 33) - 16, r = sqrtf(x * x + y * y);
        texels[i] = (uint32_t)(r < 16 ? 255 - r * 16 : 0) << 24 | 0xc0a0ffu;
    }
    rdp_start();
    for (int turn = 0; turn < 40; turn++) {
        const int w = sizes[turn % 5][0], h = sizes[turn % 5][1];
        uint32_t *to = malloc((size_t)(w * h) * 4);
        rdp_begin(to, w, h);
        rdp_clear_depth(0, 0, w, h);
        for (int i = 0; i < 150; i++) {
            const int kind = turn % 3 ? i < 60 ? 0 : (int)any(0, 4.99f) : i < 4 ? 0 : 3;    /* solid; cut out, water, smoke, smoke */
            rdp_paint p = { .tex = { texels, 32, 32, 33, kind < 3, kind < 3 }, .clamp_s = kind < 3 ? -1 : 31, .clamp_t = kind < 3 ? -1 : 31,
                            .textured = 1, .smooth_tex = 1, .shaded = 1, .cycles = 1, .z_test = 1, .z_write = kind < 2,
                            .blend = kind > 1, .edge = kind == 1, .decal = kind == 2 && i % 3 == 0, .x1 = (int16_t)w, .y1 = (int16_t)h };
            p.color[0] = (rdp_equation){ IN_TEXEL, IN_ZERO, IN_SHADE, IN_ZERO };
            p.alpha[0] = (rdp_equation){ IN_TEXEL_A, IN_ZERO, IN_SHADE_A, IN_ZERO };
            if (i % 50 == 49)
                p.y1 = (int16_t)(h / 2 + 3);
            rdp_lens((float)h * 1.2f, 100, kind == 0);
            const float far = any(150, 4000), size = kind > 2 ? any(20, 2000) : any(50, 1500), turned = any(-3, 3);
            const float x = any(-0.3f, 1.3f) * (float)w, y = any(-0.3f, 1.3f) * (float)h, k = (float)h * 1.2f / far * size / 2;
            rdp_vertex v[4];
            for (int c = 0; c < 4; c++) {
                const float r = c == 1 || c == 2 ? 1 : -1, d = c > 1 ? 1 : -1, z = kind > 2 ? far : far * any(0.6f, 1.6f);
                v[c] = (rdp_vertex){ .x = x + (r * cosf(turned) - d * sinf(turned)) * k, .y = y + (r * sinf(turned) + d * cosf(turned)) * k,
                                     .z = 1.005f - 100 / z, .q = 1 / z, .s = (r + 1) * 15.5f, .t = (d + 1) * 15.5f,
                                     .c = { 255, 200, 180, kind > 2 ? 150 : any(60, 255) } };
            }
            rdp_triangle(&p, 1, &v[0], &v[1], &v[2]);
            rdp_triangle(&p, 0, &v[0], &v[2], &v[3]);
        }
        rdp_draw();
        rdp_stats s;
        rdp_get_stats(&s);
        smoke += s.piled;
        for (int i = 0; i < w * h; i++)
            sum = (sum ^ (to[i] & 0xffffff)) * 16777619u;
        free(to);
    }
    rdp_stop();
    printf("pictures: %08x, smoke %.0f times the screen\n", sum, smoke);
    return 0;
}
