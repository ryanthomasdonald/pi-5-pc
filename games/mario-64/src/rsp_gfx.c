/*
 * rsp_gfx.c - the N64's graphics microcode (Fast3D EX 2), in C.
 *
 * The game describes each picture as a list of commands: load this matrix, these corners, this
 * texture, paint like so, a triangle. This goes through the list, moves and lights the corners,
 * cuts off what is behind the camera, unpacks textures, and hands the triangles to rdp.c.
 *
 * The game thinks in 320x240. Here that is the middle of the screen, as high as the screen: what
 * lies left and right of it on a wide one has x below 0 and above 320.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include "sm64.h"
#include "pi.h"
#include "rdp.h"

#define VERTICES 64
#define STACK 32

typedef struct {
    float x, y, z, w;
    float s, t;                 /* texels, before the tile's own shift and start */
    float c[4];
} corner;

typedef struct {
    uint8_t fmt, siz, palette, cms, cmt, masks, maskt, shifts, shiftt;
    uint16_t line, tmem;        /* in 8 bytes */
    uint16_t uls, ult, lrs, lrt;
} tile;

static struct {
    /* the signal processor */
    float mv[STACK][4][4], proj[4][4], mvp[4][4];
    int depth;
    int mvp_old, lights_old;
    corner v[VERTICES];
    uint32_t geometry;
    float scale_s, scale_t;
    int texture_on, texture_tile;
    int lights;                 /* without the ambient one, which is behind them */
    struct { float color[3], dir[3], model[3]; } light[9];
    struct { float dir[3], model[3]; } look[2];
    float fog_mul, fog_add;
    float vp_x, vp_y, vp_sx, vp_sy;

    /* the display processor */
    uint32_t mode_h, mode_l, comb_hi, comb_lo;
    uint8_t prim[4], env[4], fog[4];
    uint32_t fill;
    uintptr_t cimg, zimg;
    uintptr_t timg;
    int timg_siz, timg_w;
    tile tiles[8];
    struct { const uint8_t *from; uint32_t bytes, line; } tmem[512];
    const uint8_t *palette;
    int sx0, sy0, sx1, sy1;     /* pixels */

    /* this screen */
    int w, h;
    float scale, mid;           /* pixels to one of the game's; the middle, across */
    rdp_paint paint;
    int paint_old, paint_sent;
    uint32_t unknown[8];
    int is_level;               /* the model's matrix is one of the level: no gaps between its triangles, please */
    int between;                /* drawing the picture halfway from the step before */
} G;

/* ------------------------------------------------------------ textures */

/* Unpacked ones are kept: the game's own are in its program, and never change. */
typedef struct entry {
    struct entry *next;
    struct key {
        const uint8_t *from, *palette;
        uint32_t stride, bytes;
        uint16_t w, h;
        uint8_t fmt, siz, mirror_s, mirror_t;
    } key;
    rdp_texture t;
} entry;
static entry *table[1024];

static uint32_t rgba(unsigned r, unsigned g, unsigned b, unsigned a)
{
    return a << 24 | r << 16 | g << 8 | b;
}

static uint32_t from5551(unsigned c)
{
    unsigned r = c >> 11 & 31, g = c >> 6 & 31, b = c >> 1 & 31;
    return rgba(r << 3 | r >> 2, g << 3 | g >> 2, b << 3 | b >> 2, c & 1 ? 255 : 0);
}

static uint32_t texel(const struct key *k, unsigned x, unsigned y)
{
    uint32_t at = y * k->stride + (x << k->siz >> 1);
    const uint8_t *p;
    unsigned i, a;

    if (at >= k->bytes)         /* (more than was loaded: from the start again) */
        at %= k->bytes;
    p = k->from + at;
    unsigned nibble = x & 1 ? p[0] & 15 : p[0] >> 4;
    switch (k->fmt) {
    case G_IM_FMT_RGBA:
        if (k->siz == G_IM_SIZ_32b)
            return rgba(p[0], p[1], p[2], p[3]);
        return from5551((unsigned)p[0] << 8 | p[1]);
    case G_IM_FMT_CI:
        i = k->siz == G_IM_SIZ_4b ? nibble : p[0];
        return k->palette ? from5551((unsigned)k->palette[2 * i] << 8 | k->palette[2 * i + 1]) : 0xffff00ff;
    case G_IM_FMT_IA:
        if (k->siz == G_IM_SIZ_16b)
            i = p[0], a = p[1];
        else if (k->siz == G_IM_SIZ_8b)
            i = (p[0] >> 4) * 17, a = (p[0] & 15) * 17;
        else
            i = (nibble >> 1) * 255 / 7, a = nibble & 1 ? 255 : 0;
        return rgba(i, i, i, a);
    default:                    /* G_IM_FMT_I */
        i = k->siz == G_IM_SIZ_4b ? nibble * 17 : p[0];
        return rgba(i, i, i, i);
    }
}

static const rdp_texture *unpacked(const struct key *k)
{
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < sizeof(*k); i++)
        hash = (hash ^ ((const uint8_t *)k)[i]) * 16777619u;
    entry **slot = &table[(hash ^ hash >> 12) % 1024], *e;
    for (e = *slot; e; e = e->next)
        if (!memcmp(&e->key, k, sizeof(*k)))
            return &e->t;

    /* A mirrored one is stored twice, the second time the other way round: then it just repeats. */
    int w = k->mirror_s ? k->w * 2 : k->w, h = k->mirror_t ? k->h * 2 : k->h, pitch = w + 1;
    uint32_t *t = malloc((size_t)pitch * (size_t)(h + 1) * 4 + 8);
    e = calloc(1, sizeof(*e));
    if (!t || !e)
        abort();
    for (int y = 0; y <= h; y++)
        for (int x = 0; x <= w; x++) {
            int sx = x % w, sy = y % h;
            sx = sx >= k->w ? 2 * k->w - 1 - sx : sx;
            sy = sy >= k->h ? 2 * k->h - 1 - sy : sy;
            t[y * pitch + x] = texel(k, (unsigned)sx, (unsigned)sy);
        }
    e->key = *k;
    e->t = (rdp_texture){ .texels = t, .w = w, .h = h, .pitch = pitch };
    e->next = *slot;
    *slot = e;
    return &e->t;
}

static int set_texture(rdp_paint *p)
{
    const tile *t = &G.tiles[G.texture_tile & 7];
    struct key k;
    int wide = ((t->lrs - t->uls) >> 2) + 1, high = ((t->lrt - t->ult) >> 2) + 1;

    memset(&k, 0, sizeof(k));
    k.from = G.tmem[t->tmem & 511].from;
    k.bytes = G.tmem[t->tmem & 511].bytes;
    if (!k.from || !k.bytes || wide <= 0 || high <= 0)
        return 0;
    k.fmt = t->fmt;
    k.siz = t->siz;
    if (k.fmt == G_IM_FMT_CI)
        k.palette = G.palette ? G.palette + (k.siz == G_IM_SIZ_4b ? t->palette * 32 : 0) : NULL;
    /* what was loaded as one block has no lines of its own: the tile says how long they are */
    k.stride = G.tmem[t->tmem & 511].line;
    if (!k.stride)
        k.stride = (uint32_t)t->line * (k.siz == G_IM_SIZ_32b ? 16 : 8);
    k.w = (uint16_t)(t->masks ? 1 << t->masks : wide);
    k.h = (uint16_t)(t->maskt ? 1 << t->maskt : high);
    k.mirror_s = t->masks && (t->cms & G_TX_MIRROR);
    k.mirror_t = t->maskt && (t->cmt & G_TX_MIRROR);
    p->tex = *unpacked(&k);
    p->tex.repeat_s = t->masks != 0;
    p->tex.repeat_t = t->maskt != 0;
    p->clamp_s = (t->cms & G_TX_CLAMP) || !t->masks ? (float)(wide - 1) : -1;
    p->clamp_t = (t->cmt & G_TX_CLAMP) || !t->maskt ? (float)(high - 1) : -1;
    return 1;
}

/* ------------------------------------------------------------ how to paint */

static uint8_t color_input(unsigned x, int slot)
{
    static const uint8_t common[6] = { IN_COMBINED, IN_TEXEL, IN_TEXEL, IN_PRIM, IN_SHADE, IN_ENV };
    static const uint8_t factors[6] = { IN_COMBINED_A, IN_TEXEL_A, IN_TEXEL_A, IN_PRIM_A, IN_SHADE_A, IN_ENV_A };
    if (x < 6)
        return common[x];
    if (slot == 2)
        return x >= 7 && x < 13 ? factors[x - 7] : IN_ZERO;
    return x == 6 && slot != 1 ? IN_ONE : IN_ZERO;
}

static uint8_t alpha_input(unsigned x, int slot)
{
    static const uint8_t in[8] = { IN_COMBINED_A, IN_TEXEL_A, IN_TEXEL_A, IN_PRIM_A, IN_SHADE_A, IN_ENV_A, IN_ONE, IN_ZERO };
    return slot == 2 && (x == 0 || x == 6) ? IN_ZERO : in[x & 7];
}

/* Equations that always give the same are written one way: rdp.c looks for some of them. */
static rdp_equation tidy(rdp_equation e)
{
    if (e.c == IN_ZERO || e.a == e.b)
        e = (rdp_equation){ IN_ZERO, IN_ZERO, IN_ZERO, e.d };
    return e;
}

static int uses(rdp_equation e, int in)
{
    return e.a == in || e.b == in || e.c == in || e.d == in;
}

static void set_paint(void)
{
    rdp_paint p;
    memset(&p, 0, sizeof(p));
    const uint32_t hi = G.comb_hi, lo = G.comb_lo, mode = G.mode_l;
    const int cycle = G.mode_h >> G_MDSFT_CYCLETYPE & 3;

    p.x0 = (int16_t)G.sx0, p.y0 = (int16_t)G.sy0, p.x1 = (int16_t)G.sx1, p.y1 = (int16_t)G.sy1;
    memcpy(p.prim, G.prim, 4);
    memcpy(p.env, G.env, 4);
    memcpy(p.fog_color, G.fog, 4);

    p.color[0] = tidy((rdp_equation){ color_input(hi >> 20 & 15, 0), color_input(lo >> 28 & 15, 1),
                                      color_input(hi >> 15 & 31, 2), color_input(lo >> 15 & 7, 3) });
    p.alpha[0] = tidy((rdp_equation){ alpha_input(hi >> 12 & 7, 0), alpha_input(lo >> 12 & 7, 1),
                                      alpha_input(hi >> 9 & 7, 2), alpha_input(lo >> 9 & 7, 3) });
    p.color[1] = tidy((rdp_equation){ color_input(hi >> 5 & 15, 0), color_input(lo >> 24 & 15, 1),
                                      color_input(hi & 31, 2), color_input(lo >> 6 & 7, 3) });
    p.alpha[1] = tidy((rdp_equation){ alpha_input(lo >> 21 & 7, 0), alpha_input(lo >> 3 & 7, 1),
                                      alpha_input(lo >> 18 & 7, 2), alpha_input(lo & 7, 3) });
    p.cycles = 1;
    if (cycle == G_CYC_2CYCLE >> G_MDSFT_CYCLETYPE) {
        const rdp_equation c = p.color[1], a = p.alpha[1];
        int passes = c.a == IN_ZERO && c.b == IN_ZERO && c.d == IN_COMBINED && a.a == IN_ZERO && a.b == IN_ZERO
                     && a.d == IN_COMBINED_A;
        if (!passes && !uses(c, IN_COMBINED) && !uses(c, IN_COMBINED_A) && !uses(a, IN_COMBINED_A)) {
            p.color[0] = c;     /* (the first step's result is thrown away) */
            p.alpha[0] = a;
        } else if (!passes)
            p.cycles = 2;
        /* fog: the blender's first step mixes its color in, by the shade's alpha */
        p.fog = (mode >> 30 & 3) == G_BL_CLR_FOG && (mode >> 26 & 3) == G_BL_A_SHADE;
    }

    if (cycle == G_CYC_COPY >> G_MDSFT_CYCLETYPE) {
        p.cycles = 1;
        p.color[0] = (rdp_equation){ IN_ZERO, IN_ZERO, IN_ZERO, IN_TEXEL };
        p.alpha[0] = (rdp_equation){ IN_ZERO, IN_ZERO, IN_ZERO, IN_TEXEL_A };
        p.edge = (mode & 3) != 0;
    } else {
        /* (in the last step: this color by its alpha, what is there by the rest) */
        int last = cycle == G_CYC_2CYCLE >> G_MDSFT_CYCLETYPE ? 0 : 2;
        int mem = (mode >> (20 + last) & 3) == G_BL_CLR_MEM, rest = (mode >> (16 + last) & 3) == G_BL_1MA;
        int by_alpha = (mode >> (24 + last) & 3) == G_BL_A_IN;
        p.blend = (mode & FORCE_BL) && mem && rest && by_alpha;
        p.edge = (mode & CVG_X_ALPHA) != 0 && !p.blend;
        p.dither = (mode & 3) == G_AC_DITHER;
        if ((mode & 3) == G_AC_THRESHOLD && !p.blend)
            p.edge = 1;
        if (G.geometry & G_ZBUFFER) {
            p.z_test = (mode & Z_CMP) != 0;
            p.z_write = (mode & Z_UPD) != 0;
            p.decal = (mode & ZMODE_DEC) == ZMODE_DEC;
        }
    }

    int alpha = p.blend || p.edge || p.dither || p.cycles > 1;
    for (int i = 0; i < p.cycles; i++) {
        p.textured |= uses(p.color[i], IN_TEXEL) || uses(p.color[i], IN_TEXEL_A) || (alpha && uses(p.alpha[i], IN_TEXEL_A));
        p.shaded |= uses(p.color[i], IN_SHADE) || uses(p.color[i], IN_SHADE_A) || (alpha && uses(p.alpha[i], IN_SHADE_A));
    }
    p.shaded |= p.fog;
    p.smooth_tex = cycle < 2 && (G.mode_h >> G_MDSFT_TEXTFILT & 3) != G_TF_POINT >> G_MDSFT_TEXTFILT;
    p.clamp_s = p.clamp_t = -1;
    if (p.textured)
        p.textured = (uint8_t)set_texture(&p);

    if (memcmp(&p, &G.paint, sizeof(p)) || !G.paint_sent) {
        G.paint = p;
        G.paint_sent = 0;
    }
    G.paint_old = 0;
}

/* ------------------------------------------------------------ corners */

static void multiply(float to[4][4], const float a[4][4], const float b[4][4])
{
    float r[4][4];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            r[i][j] = a[i][0] * b[0][j] + a[i][1] * b[1][j] + a[i][2] * b[2][j] + a[i][3] * b[3][j];
    memcpy(to, r, sizeof(r));
}

/* A direction of the camera's space (lights have theirs there), seen from the model: then the
 * model's normals need not be turned. */
static void into_model(const float dir[3], float to[3])
{
    const float (*m)[4] = G.mv[G.depth];
    float n = 0;
    for (int i = 0; i < 3; i++) {
        to[i] = m[i][0] * dir[0] + m[i][1] * dir[1] + m[i][2] * dir[2];
        n += to[i] * to[i];
    }
    n = n > 0 ? 1 / sqrtf(n) : 0;
    for (int i = 0; i < 3; i++)
        to[i] *= n;
}

static void load_corners(const Vtx *v, int first, int n)
{
    if (first < 0 || first + n > VERTICES)
        return;
    if (G.mvp_old) {
        multiply(G.mvp, G.mv[G.depth], G.proj);
        G.mvp_old = 0;
        G.lights_old = 1;
    }
    if (G.lights_old && (G.geometry & G_LIGHTING)) {
        for (int i = 0; i < G.lights; i++)
            into_model(G.light[i].dir, G.light[i].model);
        into_model(G.look[0].dir, G.look[0].model);
        into_model(G.look[1].dir, G.look[1].model);
        G.lights_old = 0;
    }
    /* in perspective, one unit is so many pixels (times q) */
    if (G.proj[2][3] < 0)
        rdp_lens(hypotf(G.proj[1][0] * G.vp_sx, G.proj[1][1] * G.vp_sy) * G.scale, fabsf(G.proj[3][2]) / 2, G.is_level);
    else
        rdp_lens(0, 0, 0);
    for (int i = 0; i < n; i++, v++) {
        corner *c = &G.v[first + i];
        const float x = v->v.ob[0], y = v->v.ob[1], z = v->v.ob[2];
        const float (*m)[4] = G.mvp;
        float s = v->v.tc[0] * G.scale_s, t = v->v.tc[1] * G.scale_t;

        c->x = x * m[0][0] + y * m[1][0] + z * m[2][0] + m[3][0];
        c->y = x * m[0][1] + y * m[1][1] + z * m[2][1] + m[3][1];
        c->z = x * m[0][2] + y * m[1][2] + z * m[2][2] + m[3][2];
        c->w = x * m[0][3] + y * m[1][3] + z * m[2][3] + m[3][3];

        if (G.geometry & G_LIGHTING) {
            const float nx = v->n.n[0] / 127.0f, ny = v->n.n[1] / 127.0f, nz = v->n.n[2] / 127.0f;
            float r = G.light[G.lights].color[0], g = G.light[G.lights].color[1], b = G.light[G.lights].color[2];
            for (int k = 0; k < G.lights; k++) {
                const float *d = G.light[k].model;
                float much = nx * d[0] + ny * d[1] + nz * d[2];
                if (much > 0) {
                    r += much * G.light[k].color[0];
                    g += much * G.light[k].color[1];
                    b += much * G.light[k].color[2];
                }
            }
            c->c[2] = fminf(r, 255);
            c->c[1] = fminf(g, 255);
            c->c[0] = fminf(b, 255);
            if (G.geometry & G_TEXTURE_GEN) {   /* shiny: the texture is what is mirrored */
                const float *lx = G.look[0].model, *ly = G.look[1].model;
                float dx = nx * lx[0] + ny * lx[1] + nz * lx[2], dy = nx * ly[0] + ny * ly[1] + nz * ly[2];
                dx = dx < -1 ? -1 : dx > 1 ? 1 : dx;
                dy = dy < -1 ? -1 : dy > 1 ? 1 : dy;
                if (G.geometry & G_TEXTURE_GEN_LINEAR) {
                    dx = acosf(-dx) * (float)(2 / M_PI) - 1;
                    dy = acosf(-dy) * (float)(2 / M_PI) - 1;
                }
                s = (dx + 1) / 4 * 65536 * G.scale_s;
                t = (dy + 1) / 4 * 65536 * G.scale_t;
            }
        } else {
            c->c[2] = v->v.cn[0];
            c->c[1] = v->v.cn[1];
            c->c[0] = v->v.cn[2];
        }
        c->c[3] = v->v.cn[3];
        if (G.geometry & G_FOG) {
            float f = c->w > 0.001f ? c->z / c->w * G.fog_mul + G.fog_add : 0;
            c->c[3] = f < 0 ? 0 : f > 255 ? 255 : f;
        }
        c->s = s;
        c->t = t;
    }
}

/* ------------------------------------------------------------ triangles */

static void send(const corner *const in[3])
{
    rdp_vertex v[3];
    const tile *t = &G.tiles[G.texture_tile & 7];
    const float ks = t->shifts > 10 ? (float)(1 << (16 - t->shifts)) : 1 / (float)(1 << t->shifts);
    const float kt = t->shiftt > 10 ? (float)(1 << (16 - t->shiftt)) : 1 / (float)(1 << t->shiftt);

    for (int i = 0; i < 3; i++) {
        const corner *c = in[i];
        float q = 1 / c->w;
        v[i].x = G.mid + (G.vp_x - SCREEN_WIDTH / 2 + c->x * q * G.vp_sx) * G.scale;
        v[i].y = (G.vp_y - c->y * q * G.vp_sy) * G.scale;
        v[i].z = c->z * q * 0.5f + 0.5f;
        v[i].q = q;
        v[i].s = c->s * ks - t->uls * 0.25f;
        v[i].t = c->t * kt - t->ult * 0.25f;
        memcpy(v[i].c, c->c, sizeof(v[i].c));
    }
    rdp_triangle(&G.paint, !G.paint_sent, &v[0], &v[1], &v[2]);
    G.paint_sent = 1;
}

static corner between(const corner *a, const corner *b, float da, float db)
{
    corner c;
    float k = da / (da - db);
    const float *x = (const float *)a, *y = (const float *)b;
    float *to = (float *)&c;
    for (size_t i = 0; i < sizeof(corner) / sizeof(float); i++)
        to[i] = x[i] + (y[i] - x[i]) * k;
    return c;
}

static void triangle(unsigned i0, unsigned i1, unsigned i2)
{
    if (i0 >= VERTICES || i1 >= VERTICES || i2 >= VERTICES)
        return;
    const corner *v[3] = { &G.v[i0], &G.v[i1], &G.v[i2] };
    corner flat[3];

    /* which side is it seen from? (without dividing: some may be behind the camera) */
    if (G.geometry & G_CULL_BOTH) {
        float side = v[0]->x * (v[1]->y * v[2]->w - v[2]->y * v[1]->w)
                   - v[0]->y * (v[1]->x * v[2]->w - v[2]->x * v[1]->w)
                   + v[0]->w * (v[1]->x * v[2]->y - v[2]->x * v[1]->y);
        if ((side < 0 && (G.geometry & G_CULL_BACK)) || (side > 0 && (G.geometry & G_CULL_FRONT)) || side == 0)
            return;
    }
    if (G.paint_old)
        set_paint();
    if (!(G.geometry & G_SHADING_SMOOTH)) {
        for (int i = 0; i < 3; i++) {
            flat[i] = *v[i];
            memcpy(flat[i].c, v[0]->c, sizeof(flat[i].c));
            if (G.geometry & G_FOG)     /* (that stays smooth) */
                flat[i].c[3] = v[i]->c[3];
            v[i] = &flat[i];
        }
    }

    float d[3];
    int inside = 0;
    for (int i = 0; i < 3; i++) {
        d[i] = v[i]->z + v[i]->w;
        inside += d[i] > 0;
    }
    if (inside == 0)
        return;
    if (inside < 3) {
        corner cut[4];
        const corner *out[4];
        int n = 0;
        for (int i = 0; i < 3; i++) {
            int k = (i + 1) % 3;
            if (d[i] > 0)
                cut[n++] = *v[i];
            /* (from the visible one to the hidden one, always: neighbours get the same corner) */
            if (d[i] > 0 && d[k] <= 0)
                cut[n++] = between(v[i], v[k], d[i], d[k]);
            else if (d[i] <= 0 && d[k] > 0)
                cut[n++] = between(v[k], v[i], d[k], d[i]);
        }
        for (int i = 0; i < n; i++) {
            if (cut[i].w <= 1e-6f)
                return;
            out[i] = &cut[i];
        }
        for (int i = 2; i < n; i++)
            send((const corner *const[3]){ out[0], out[i - 1], out[i] });
        return;
    }
    if (v[0]->w > 0 && v[1]->w > 0 && v[2]->w > 0)
        send(v);
}

/* ------------------------------------------------------------ rectangles */

/* 10.2 bits. What is left of the 4:3 picture has wrapped around: nothing else is that far right. */
static float rect_x(unsigned x)
{
    return G.mid + ((x >= 0xc00 ? (float)x - 4096 : (float)x) / 4 - SCREEN_WIDTH / 2) * G.scale;
}

static void rectangle(unsigned xl, unsigned yl, unsigned xh, unsigned yh, float s, float t, float dsdx, float dtdy, int flip)
{
    float x0 = rect_x(xl), x1 = rect_x(xh), y0 = (float)yl / 4 * G.scale, y1 = (float)yh / 4 * G.scale;
    float w = (x1 - x0) / G.scale, h = (y1 - y0) / G.scale;
    rdp_vertex v[4];

    set_paint();
    rdp_lens(0, 0, 0);
    G.paint_old = 1;
    rdp_paint p = G.paint;
    p.z_test = p.z_write = 0;
    for (int i = 0; i < 4; i++) {
        int right = i & 1, down = i >> 1;
        float along = flip ? (float)down * h : (float)right * w, across = flip ? (float)right * w : (float)down * h;
        v[i] = (rdp_vertex){ .x = right ? x1 : x0, .y = down ? y1 : y0, .z = 0, .q = 1,
                             .s = s + along * dsdx, .t = t + across * dtdy, .c = { 255, 255, 255, 255 } };
    }
    rdp_triangle(&p, 1, &v[0], &v[1], &v[2]);
    rdp_triangle(&p, 0, &v[1], &v[3], &v[2]);
    G.paint_sent = 0;
}

static void texture_rectangle(const uint32_t w0, const uint32_t w1, uint32_t st, uint32_t steps, int flip)
{
    unsigned xh = w0 >> 12 & 0xfff, yh = w0 & 0xfff, xl = w1 >> 12 & 0xfff, yl = w1 & 0xfff;
    float dsdx = (float)(int16_t)(steps >> 16) / 1024, dtdy = (float)(int16_t)steps / 1024;
    const int tile_before = G.texture_tile, copy = (G.mode_h >> G_MDSFT_CYCLETYPE & 3) == G_CYC_COPY >> G_MDSFT_CYCLETYPE;

    G.texture_tile = w1 >> 24 & 7;
    const tile *t = &G.tiles[G.texture_tile];
    if (copy) {                         /* (four pixels at a time; the last one counts too) */
        dsdx /= 4;
        xh += 4;
        yh += 4;
    }
    rectangle(xl, yl, xh, yh, (float)(int16_t)(st >> 16) / 32 - t->uls * 0.25f, (float)(int16_t)st / 32 - t->ult * 0.25f,
              dsdx, dtdy, flip);
    G.texture_tile = tile_before;
}

static void fill_rectangle(uint32_t w0, uint32_t w1)
{
    unsigned xh = w0 >> 12 & 0xfff, yh = w0 & 0xfff, xl = w1 >> 12 & 0xfff, yl = w1 & 0xfff;
    int cycle = G.mode_h >> G_MDSFT_CYCLETYPE & 3;

    if (cycle < 2) {
        rectangle(xl, yl, xh, yh, 0, 0, 0, 0, 0);
        return;
    }
    int x0 = (int)lroundf(rect_x(xl)), x1 = (int)lroundf(rect_x((xh + 4) & 0xfff));
    int y0 = (int)lroundf((float)yl / 4 * G.scale), y1 = (int)lroundf((float)(yh + 4) / 4 * G.scale);
    if (G.cimg == G.zimg) {
        /* (the depth of the whole screen, always: also what is beside 320x240) */
        rdp_clear_depth(0, y0, G.w, y1);
        return;
    }
    x0 = x0 < G.sx0 ? G.sx0 : x0;
    y0 = y0 < G.sy0 ? G.sy0 : y0;
    x1 = x1 > G.sx1 ? G.sx1 : x1;
    y1 = y1 > G.sy1 ? G.sy1 : y1;
    rdp_fill(x0, y0, x1, y1, from5551(G.fill >> 16));
}

static void scissor(uint32_t w0, uint32_t w1)
{
    unsigned x0 = w0 >> 12 & 0xfff, y0 = w0 & 0xfff, x1 = w1 >> 12 & 0xfff, y1 = w1 & 0xfff;

    /* the whole width is the whole width here too */
    G.sx0 = x0 == 0 ? 0 : (int)lroundf(rect_x(x0));
    G.sx1 = x1 >= SCREEN_WIDTH * 4 && x1 < 0xc00 ? G.w : (int)lroundf(rect_x(x1));
    G.sy0 = (int)lroundf((float)y0 / 4 * G.scale);
    G.sy1 = (int)lroundf((float)y1 / 4 * G.scale);
    G.sx0 = G.sx0 < 0 ? 0 : G.sx0;
    G.sy0 = G.sy0 < 0 ? 0 : G.sy0;
    G.sx1 = G.sx1 > G.w ? G.w : G.sx1;
    G.sy1 = G.sy1 > G.h ? G.h : G.sy1;
}

/* ------------------------------------------------------------ the list */

static void set_color(uint8_t to[4], uint32_t c)
{
    to[2] = (uint8_t)(c >> 24);
    to[1] = (uint8_t)(c >> 16);
    to[0] = (uint8_t)(c >> 8);
    to[3] = (uint8_t)c;
}

static void move_memory(uint32_t w0, const void *from)
{
    unsigned at = (w0 >> 8 & 0xff) * 8;

    switch (w0 & 0xff) {
    case G_MV_VIEWPORT: {
        const Vp_t *v = from;
        G.vp_sx = v->vscale[0] / 4.0f;
        G.vp_sy = v->vscale[1] / 4.0f;
        G.vp_x = v->vtrans[0] / 4.0f;
        G.vp_y = v->vtrans[1] / 4.0f;
        break;
    }
    case G_MV_LIGHT: {
        const Light_t *l = from;
        unsigned i = at / 24;
        if (i < 2)
            for (int k = 0; k < 3; k++)
                G.look[i].dir[k] = l->dir[k];
        else if (i - 2 < 9)
            for (int k = 0; k < 3; k++) {
                G.light[i - 2].color[k] = l->col[k];
                G.light[i - 2].dir[k] = l->dir[k];
            }
        G.lights_old = 1;
        break;
    }
    }
}

static void move_word(uint32_t w0, uint32_t w1)
{
    unsigned at = w0 & 0xffff;

    switch (w0 >> 16 & 0xff) {
    case G_MW_NUMLIGHT:
        G.lights = (int)(w1 / 24) < 8 ? (int)(w1 / 24) : 8;
        G.lights_old = 1;
        break;
    case G_MW_FOG:
        G.fog_mul = (int16_t)(w1 >> 16);
        G.fog_add = (int16_t)w1;
        break;
    case G_MW_LIGHTCOL:
        if (at % 24 == 0 && at / 24 < 9)
            for (int k = 0; k < 3; k++)
                G.light[at / 24].color[k] = (float)(w1 >> (24 - 8 * k) & 0xff);
        break;
    }
}

static void matrix(uint32_t how, const Mtx *m)
{
    const float (*middle)[4] = G.between ? pi_tween_of(m) : NULL;
    if ((how & G_MTX_LOAD) && !(how & G_MTX_PROJECTION))
        G.is_level = pi_tween_is_level(m);
    if (middle)
        m = (const Mtx *)middle;
    how = (how & 0xff) ^ G_MTX_PUSH;
    if (how & G_MTX_PROJECTION) {
        if (how & G_MTX_LOAD)
            memcpy(G.proj, m, sizeof(G.proj));
        else
            multiply(G.proj, (const float (*)[4])m, G.proj);
    } else {
        if ((how & G_MTX_PUSH) && G.depth < STACK - 1) {
            G.depth++;
            memcpy(G.mv[G.depth], G.mv[G.depth - 1], sizeof(G.mv[0]));
        }
        if (how & G_MTX_LOAD)
            memcpy(G.mv[G.depth], m, sizeof(G.mv[0]));
        else
            multiply(G.mv[G.depth], (const float (*)[4])m, G.mv[G.depth]);
    }
    G.mvp_old = 1;
}

/* Particles between where they were and where they are. Three corners are one; what is suddenly somewhere else is a new one. */
static const Vtx *halfway(const Vtx *v, const Vtx *before, int n, Vtx *to)
{
    for (int i = 0; i < n; i++) {
        const int first = i - i % 3;
        float far = 0;
        for (int k = 0; k < 3; k++)
            far = fmaxf(far, fabsf(v[first].v.ob[k] - before[first].v.ob[k]));
        to[i] = v[i];
        for (int k = 0; k < 3 && far < 200; k++)
            to[i].v.ob[k] = (v[i].v.ob[k] + before[i].v.ob[k]) / 2;
    }
    return to;
}

static void run(const Gfx *g)
{
    const Gfx *back[32];
    int deep = 0;
    /* particles, in between: their list of the step before, command by command beside this one */
    const Gfx *twin = NULL;
    int twin_deep = 0;
    _Static_assert(sizeof(Mtx) == 64, "matrices are floats (GBI_FLOATS)");

    for (;; g++) {
        const uint32_t w0 = (uint32_t)g->words.w0, w1 = (uint32_t)g->words.w1;
        void *const ram = (void *)g->words.w1;
        const unsigned op = w0 >> 24;

        if (twin && deep == twin_deep)
            twin++;
        if (twin && deep == twin_deep && ((uint32_t)twin->words.w0 != w0 || op == G_ENDDL))
            twin = NULL;            /* (it was shorter, or this is the end) */
        switch (op) {
        case G_VTX: {
            int n = w0 >> 12 & 0xff;
            Vtx middle[VERTICES];
            const Vtx *v = ram;
            if (twin && deep == twin_deep && n <= VERTICES)
                v = halfway(v, (const Vtx *)twin->words.w1, n, middle);
            load_corners(v, (int)(w0 >> 1 & 0x7f) - n, n);
            break;
        }
        case G_TRI1:
            triangle(w0 >> 17 & 0x7f, w0 >> 9 & 0x7f, w0 >> 1 & 0x7f);
            break;
        case G_TRI2:
        case G_QUAD:
            triangle(w0 >> 17 & 0x7f, w0 >> 9 & 0x7f, w0 >> 1 & 0x7f);
            triangle(w1 >> 17 & 0x7f, w1 >> 9 & 0x7f, w1 >> 1 & 0x7f);
            break;
        case G_DL:
            if (!(w0 >> 16 & 0xff)) {
                if (deep == 32)
                    return;
                back[deep++] = g;
            }
            if (G.between && !twin && (twin = pi_tween_twin(ram)) != NULL) {
                twin_deep = deep;
                twin--;
            }
            g = (const Gfx *)(G.between ? pi_tween_list(ram) : ram) - 1;
            break;
        case G_ENDDL:
            if (deep == 0)
                return;
            g = back[--deep];
            break;
        case G_MTX:
            matrix(w0, ram);
            break;
        case G_POPMTX:
            G.depth -= (int)(w1 / 64);
            G.depth = G.depth < 0 ? 0 : G.depth;
            G.mvp_old = 1;
            break;
        case G_GEOMETRYMODE: {
            uint32_t now = (G.geometry & w0 & 0xffffff) | w1;
            if (now != G.geometry) {
                G.geometry = now;
                G.paint_old = 1;
            }
            break;
        }
        case G_TEXTURE:
            G.texture_on = w0 >> 1 & 0x7f;
            G.texture_tile = w0 >> 8 & 7;
            G.scale_s = (float)(w1 >> 16) / 65536 / 32;
            G.scale_t = (float)(w1 & 0xffff) / 65536 / 32;
            G.paint_old = 1;
            break;
        case G_MOVEMEM:
            move_memory(w0, ram);
            break;
        case G_MOVEWORD:
            move_word(w0, w1);
            break;
        case G_SETOTHERMODE_H:
        case G_SETOTHERMODE_L: {
            unsigned len = (w0 & 0xff) + 1, shift = 32 - len - (w0 >> 8 & 0xff);
            uint32_t mask = (len >= 32 ? 0xffffffffu : (1u << len) - 1) << shift;
            uint32_t *m = op == G_SETOTHERMODE_H ? &G.mode_h : &G.mode_l;
            *m = (*m & ~mask) | (w1 & mask);
            G.paint_old = 1;
            break;
        }
        case G_RDPSETOTHERMODE:
            G.mode_h = w0 & 0xffffff;
            G.mode_l = w1;
            G.paint_old = 1;
            break;
        case G_SETCOMBINE:
            G.comb_hi = w0 & 0xffffff;
            G.comb_lo = w1;
            G.paint_old = 1;
            break;
        case G_SETENVCOLOR:
            set_color(G.env, w1);
            G.paint_old = 1;
            break;
        case G_SETPRIMCOLOR:
            set_color(G.prim, w1);
            G.paint_old = 1;
            break;
        case G_SETFOGCOLOR:
            set_color(G.fog, w1);
            G.paint_old = 1;
            break;
        case G_SETFILLCOLOR:
            G.fill = w1;
            break;
        case G_SETCIMG:
            G.cimg = g->words.w1;
            break;
        case G_SETZIMG:
            G.zimg = g->words.w1;
            break;
        case G_SETTIMG:
            G.timg = g->words.w1;
            G.timg_siz = w0 >> 19 & 3;
            G.timg_w = (int)(w0 & 0xfff) + 1;
            break;
        case G_SETTILE: {
            tile *t = &G.tiles[w1 >> 24 & 7];
            t->fmt = w0 >> 21 & 7;
            t->siz = w0 >> 19 & 3;
            t->line = w0 >> 9 & 511;
            t->tmem = w0 & 511;
            t->palette = w1 >> 20 & 15;
            t->cmt = w1 >> 18 & 3;
            t->maskt = w1 >> 14 & 15;
            t->shiftt = w1 >> 10 & 15;
            t->cms = w1 >> 8 & 3;
            t->masks = w1 >> 4 & 15;
            t->shifts = w1 & 15;
            G.paint_old = 1;
            break;
        }
        case G_SETTILESIZE: {
            tile *t = &G.tiles[w1 >> 24 & 7];
            t->uls = w0 >> 12 & 0xfff;
            t->ult = w0 & 0xfff;
            t->lrs = w1 >> 12 & 0xfff;
            t->lrt = w1 & 0xfff;
            G.paint_old = 1;
            break;
        }
        case G_LOADBLOCK: {
            unsigned to = G.tiles[w1 >> 24 & 7].tmem;
            G.tmem[to].from = (const uint8_t *)G.timg;
            G.tmem[to].bytes = (((w1 >> 12 & 0xfff) + 1) << G.timg_siz) >> 1;
            G.tmem[to].line = 0;
            G.paint_old = 1;
            break;
        }
        case G_LOADTILE: {
            unsigned to = G.tiles[w1 >> 24 & 7].tmem;
            unsigned x = (w0 >> 12 & 0xfff) >> 2, y = (w0 & 0xfff) >> 2, lines = ((w1 & 0xfff) >> 2) - y + 1;
            uint32_t line = (uint32_t)(G.timg_w << G.timg_siz) >> 1;
            G.tmem[to].from = (const uint8_t *)G.timg + y * line + (x << G.timg_siz >> 1);
            G.tmem[to].bytes = lines * line - (x << G.timg_siz >> 1);
            G.tmem[to].line = line;
            G.paint_old = 1;
            break;
        }
        case G_LOADTLUT:
            G.palette = (const uint8_t *)G.timg;
            G.paint_old = 1;
            break;
        case G_SETSCISSOR:
            scissor(w0, w1);
            G.paint_old = 1;
            break;
        case G_TEXRECT:
        case G_TEXRECTFLIP:
            texture_rectangle(w0, w1, (uint32_t)g[1].words.w1, (uint32_t)g[2].words.w1, op == G_TEXRECTFLIP);
            g += 2;
            break;
        case G_FILLRECT:
            fill_rectangle(w0, w1);
            break;
        case G_NOOP:
        case G_SPNOOP:
        case G_CULLDL:                  /* (only saves work) */
        case G_RDPHALF_1:
        case G_RDPHALF_2:
        case G_RDPFULLSYNC:
        case G_RDPTILESYNC:
        case G_RDPPIPESYNC:
        case G_RDPLOADSYNC:
        case G_SETBLENDCOLOR:
        case G_SETPRIMDEPTH:
        case G_SETCONVERT:
        case G_SETKEYR:
        case G_SETKEYGB:
            break;
        default:                        /* (each one is told once) */
            if (!(G.unknown[op / 32] >> op % 32 & 1))
                fprintf(stderr, "picture: unknown command %02x\n", op);
            G.unknown[op / 32] |= 1u << op % 32;
            break;
        }
    }
}

void pi_gfx_start(void)
{
    rdp_start();
}

void pi_gfx_run(const void *list, uint32_t *to, int w, int h, int between)
{
    G.between = between;
    G.w = w;
    G.h = h;
    G.scale = (float)h / SCREEN_HEIGHT;
    G.mid = (float)w / 2;
    G.depth = 0;
    G.geometry = 0;
    G.sx0 = G.sy0 = 0;
    G.sx1 = w;
    G.sy1 = h;
    G.look[0].dir[0] = G.look[1].dir[1] = 127;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            G.mv[0][i][j] = G.proj[i][j] = i == j;
    G.mvp_old = G.paint_old = 1;
    G.paint_sent = G.is_level = 0;
    rdp_begin(to, w, h);
    run(list);
}
