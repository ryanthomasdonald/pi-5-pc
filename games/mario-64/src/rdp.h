/*
 * rdp.h - the drawing (rdp.c): triangles into pixels, in strips, on all cores.
 *
 * rsp_gfx.c hands over a picture's triangles one after the other, with how each is to be painted;
 * nothing is drawn yet. rdp_draw then works through the screen in strips of RDP_STRIP lines:
 * each core takes the next strip and draws all that touches it, in order, in memory of its own that
 * fits its cache, and copies the finished lines to the picture. So the depth buffer never
 * leaves the caches, and the picture is the same however many cores there are.
 */
#ifndef RDP_H
#define RDP_H

#include <stdint.h>

#define RDP_STRIP 16

/* A texture, ready to sample: 32 bits a texel (B, G, R, A in memory), with a line and a column more
 * than it has (the first ones again), so that smoothing never has to look where it wraps. */
typedef struct {
    const uint32_t *texels;
    int w, h, pitch;            /* pitch: texels from one line to the next */
    int repeat_s, repeat_t;     /* w, h are powers of two, and it goes on and on */
} rdp_texture;

/* What the color combiner can choose from. Each: (a - b) * c + d, color and alpha on their own. */
enum { IN_COMBINED, IN_TEXEL, IN_PRIM, IN_SHADE, IN_ENV, IN_ONE, IN_ZERO,
       IN_COMBINED_A, IN_TEXEL_A, IN_PRIM_A, IN_SHADE_A, IN_ENV_A, IN_COUNT };
typedef struct { uint8_t a, b, c, d; } rdp_equation;

/* How to paint: everything that stays the same from triangle to triangle. */
typedef struct {
    rdp_texture tex;
    float clamp_s, clamp_t;     /* the last texel that may be used; < 0: no limit */
    uint8_t textured, smooth_tex, shaded;
    uint8_t cycles;
    rdp_equation color[2], alpha[2];
    uint8_t z_test, z_write, decal;
    uint8_t blend;              /* mix with what is there, by alpha */
    uint8_t edge;               /* cut out by the texture's alpha */
    uint8_t dither;             /* leave out pixels at random, the more the lower the alpha */
    uint8_t fog;                /* towards fog_color, by the shade's alpha */
    uint8_t prim[4], env[4], fog_color[4];      /* B, G, R, A */
    int16_t x0, y0, x1, y1;     /* the scissor, in pixels */
} rdp_paint;

typedef struct {
    float x, y, z;              /* pixels; depth 0 (near) to 1 */
    float q;                    /* 1 / w */
    float s, t;                 /* texels */
    float c[4];                 /* the shade: B, G, R, A, 0 to 255 */
} rdp_vertex;

void rdp_start(void);
void rdp_stop(void);

void rdp_begin(uint32_t *to, int w, int h);
/* (only looked at when `changed`; the same one goes on otherwise) */
void rdp_triangle(const rdp_paint *p, int changed, const rdp_vertex *a, const rdp_vertex *b, const rdp_vertex *c);
/* For what comes: one unit of the world is so many pixels, times q; depth changes so much with q. (0, 0: nothing in perspective.)
 * rim: solid triangles get a rim against gaps between them (rdp.c). */
void rdp_lens(float unit, float depth, int rim);
void rdp_fill(int x0, int y0, int x1, int y1, uint32_t color);
void rdp_clear_depth(int x0, int y0, int x1, int y1);
void rdp_draw(void);

/* of the last picture */
enum { RDP_SHADED, RDP_TEXTURED, RDP_BOTH, RDP_MIXED, RDP_KINDS };  /* MIXED: blended, cut out, ... */
typedef struct {
    int triangles, paints, threads;
    double overdraw;            /* how often each pixel was painted */
    double tried;               /* how many solid things it had before or behind each other */
    double of_kind[RDP_KINDS];  /* the same, by kind */
    double piled;               /* smoke before smoke, found out for every 16th pixel only: not in the others */
    double copying;             /* seconds: into the picture, one core's share */
    double waiting;             /* seconds: the first core for the last one */
} rdp_stats;
void rdp_get_stats(rdp_stats *s);

#endif
