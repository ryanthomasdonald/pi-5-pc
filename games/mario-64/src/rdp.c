/*
 * rdp.c - see rdp.h.
 *
 * Colors are smoothed between a triangle's corners, and textures between texels, in perspective; the color
 * combiner and the blender do what the N64's do, in steps of 1/255. Four pixels at a time,
 * with the compiler's vectors: NEON on the Pi, SSE on a PC, and the same picture from both.
 */
#include "rdp.h"

#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "pi.h"

typedef float v4f __attribute__((vector_size(16)));
typedef int32_t v4i __attribute__((vector_size(16)));
typedef uint32_t v4u __attribute__((vector_size(16)));
typedef int16_t v8s __attribute__((vector_size(16)));
typedef uint16_t v8u __attribute__((vector_size(16)));
typedef uint8_t v16b __attribute__((vector_size(16)));

#define INLINE static inline __attribute__((always_inline))

#if defined(__aarch64__)
#include <arm_neon.h>
/* (a * b * 2 + 0x8000) >> 16 */
INLINE v8s mulr(v8s a, v8s b) { return (v8s)vqrdmulhq_s16((int16x8_t)a, (int16x8_t)b); }
INLINE v16b narrow(v8s a, v8s b) { return (v16b)vcombine_u8(vqmovun_s16((int16x8_t)a), vqmovun_s16((int16x8_t)b)); }
INLINE v8s halve(v4i a, v4i b) { return (v8s)vcombine_s16(vmovn_s32((int32x4_t)a), vmovn_s32((int32x4_t)b)); }
INLINE v4i toint(v4f a) { return (v4i)vcvtq_s32_f32((float32x4_t)a); }
INLINE int any(v4i m) { return vmaxvq_u32((uint32x4_t)m) != 0; }
INLINE int all(v4i m) { return vminvq_u32((uint32x4_t)m) != 0; }
INLINE v4f least(v4f a, v4f b) { return (v4f)vminq_f32((float32x4_t)a, (float32x4_t)b); }
INLINE v4f most(v4f a, v4f b) { return (v4f)vmaxq_f32((float32x4_t)a, (float32x4_t)b); }
INLINE v4i leasti(v4i a, v4i b) { return (v4i)vminq_s32((int32x4_t)a, (int32x4_t)b); }
INLINE v4i mosti(v4i a, v4i b) { return (v4i)vmaxq_s32((int32x4_t)a, (int32x4_t)b); }
INLINE v8s most16(v8s a, v8s b) { return (v8s)vmaxq_s16((int16x8_t)a, (int16x8_t)b); }
/* to the nearest, within 16 bits */
INLINE v8s round16(v4f a, v4f b) { return (v8s)vqmovn_high_s32(vqmovn_s32(vcvtnq_s32_f32((float32x4_t)a)), vcvtnq_s32_f32((float32x4_t)b)); }
/* bytes times 128, and back: there is room for fractions then */
INLINE v8s low7(v16b a) { return (v8s)vshll_n_u8(vget_low_u8((uint8x16_t)a), 7); }
INLINE v8s high7(v16b a) { return (v8s)vshll_high_n_u8((uint8x16_t)a, 7); }
INLINE v16b narrow7(v8s a, v8s b) { return (v16b)vqrshrun_high_n_s16(vqrshrun_n_s16((int16x8_t)a, 7), (int16x8_t)b, 7); }
/* two texels, and the two below them, f of 128 of the way down */
#define DOWNWARD(x, pitch, f, i) ((v8s)vmlaq_laneq_s16(vreinterpretq_s16_u16(vshll_n_u8(vld1_u8((const uint8_t *)(x)), 7)), \
    vreinterpretq_s16_u16(vsubl_u8(vld1_u8((const uint8_t *)((x) + (pitch))), vld1_u8((const uint8_t *)(x)))), (int16x8_t)(f), i))
INLINE v8s firsts(v8s a, v8s b) { return (v8s)vtrn1q_s64((int64x2_t)a, (int64x2_t)b); }
INLINE v8s seconds(v8s a, v8s b) { return (v8s)vtrn2q_s64((int64x2_t)a, (int64x2_t)b); }
#elif defined(__SSE4_1__)
#include <smmintrin.h>
INLINE v8s mulr(v8s a, v8s b) { return (v8s)_mm_mulhrs_epi16((__m128i)a, (__m128i)b); }
INLINE v16b narrow(v8s a, v8s b) { return (v16b)_mm_packus_epi16((__m128i)a, (__m128i)b); }
INLINE v8s halve(v4i a, v4i b) { return (v8s)_mm_packs_epi32((__m128i)a, (__m128i)b); }
INLINE v4i toint(v4f a) { return (v4i)_mm_cvttps_epi32((__m128)a); }
INLINE int any(v4i m) { return _mm_movemask_ps((__m128)m) != 0; }
INLINE int all(v4i m) { return _mm_movemask_ps((__m128)m) == 15; }
INLINE v4f least(v4f a, v4f b) { return (v4f)_mm_min_ps((__m128)a, (__m128)b); }
INLINE v4f most(v4f a, v4f b) { return (v4f)_mm_max_ps((__m128)a, (__m128)b); }
INLINE v4i leasti(v4i a, v4i b) { return (v4i)_mm_min_epi32((__m128i)a, (__m128i)b); }
INLINE v4i mosti(v4i a, v4i b) { return (v4i)_mm_max_epi32((__m128i)a, (__m128i)b); }
INLINE v8s most16(v8s a, v8s b) { return (v8s)_mm_max_epi16((__m128i)a, (__m128i)b); }
INLINE v8s round16(v4f a, v4f b) { return (v8s)_mm_packs_epi32(_mm_cvtps_epi32((__m128)a), _mm_cvtps_epi32((__m128)b)); }
INLINE v8s low7(v16b a) { return (v8s)_mm_slli_epi16(_mm_unpacklo_epi8((__m128i)a, _mm_setzero_si128()), 7); }
INLINE v8s high7(v16b a) { return (v8s)_mm_slli_epi16(_mm_unpackhi_epi8((__m128i)a, _mm_setzero_si128()), 7); }
INLINE v16b narrow7(v8s a, v8s b)
{
    const __m128i half = _mm_set1_epi16(64);
    return (v16b)_mm_packus_epi16(_mm_srai_epi16(_mm_adds_epi16((__m128i)a, half), 7), _mm_srai_epi16(_mm_adds_epi16((__m128i)b, half), 7));
}
INLINE v8s downward(const uint32_t *x, int pitch, int f)
{
    const __m128i zero = _mm_setzero_si128();
    __m128i a = _mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i *)x), zero), b = _mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i *)(x + pitch)), zero);
    return (v8s)_mm_add_epi16(_mm_slli_epi16(a, 7), _mm_mullo_epi16(_mm_sub_epi16(b, a), _mm_set1_epi16((short)f)));
}
#define DOWNWARD(x, pitch, f, i) downward(x, pitch, (f)[i])
INLINE v8s firsts(v8s a, v8s b) { return (v8s)_mm_unpacklo_epi64((__m128i)a, (__m128i)b); }
INLINE v8s seconds(v8s a, v8s b) { return (v8s)_mm_unpackhi_epi64((__m128i)a, (__m128i)b); }
#else
#error "rdp.c needs NEON or SSE 4.1"
#endif

INLINE v4f all4f(float x) { return (v4f){ x, x, x, x }; }
INLINE v8s all8s(int x) { int16_t s = (int16_t)x; return (v8s){ s, s, s, s, s, s, s, s }; }
INLINE v8s low(v16b a) { return (v8s)__builtin_shuffle(a, (v16b){ 0 }, (v16b){ 0, 16, 1, 16, 2, 16, 3, 16, 4, 16, 5, 16, 6, 16, 7, 16 }); }
INLINE v8s high(v16b a) { return (v8s)__builtin_shuffle(a, (v16b){ 0 }, (v16b){ 8, 16, 9, 16, 10, 16, 11, 16, 12, 16, 13, 16, 14, 16, 15, 16 }); }

enum { TRIANGLE, FILL, CLEAR_DEPTH };

/* attributes that change evenly over the screen */
enum { Q, S, T, Z, PLANES };

typedef struct {
    int16_t kind, y0, y1;               /* lines [y0, y1) */
    int16_t x0, x1;                     /* FILL, CLEAR_DEPTH */
    uint32_t color;                     /* FILL; TRIANGLE: index of its paint */
    /* edges: from the top corner to the bottom one, and by way of the middle one */
    float ex[3], ey[3], slope[3], ymid;
    int long_left;
    /* value at pixel (0, 0)'s middle relative to the top corner, and steps right and down */
    float ox, oy;
    float v[PLANES], dx[PLANES], dy[PLANES];
    float c[4], cdx[4], cdy[4];
    float bias;
    uint8_t flat;                       /* see flat_line */
    uint8_t flat_factor[4];
    uint8_t soft;                       /* see the pile */
    float ybottom;
    uint8_t solid, how, kind_of;
    uint8_t even, even_shade[4];        /* the same shade at all corners */
    /* its rim (see rim): as far as that goes at all, lines and pixels; its edges; the nearest it may be */
    uint8_t has_rim;
    int16_t rim_y0, rim_y1;
    float rim_x0, rim_x1, rim_ex[3], rim_ey[3], rim_slope[3], near, back;
} prim;

#define MAX_THREADS 8
#define PILE 128

static struct {
    prim *prims;
    int n, room;
    rdp_paint *paints;
    int npaints, paints_room;
    /* of each strip, which prims touch it */
    struct strip { uint32_t *of; int n, room; } *strips;
    int nstrips, strips_room;
    uint32_t *to;
    int w, h;
    unsigned frame;
    float unit, depth;                  /* see rdp_lens */
    int rim;

    pthread_t thread[MAX_THREADS];
    int threads;
    pthread_mutex_t lock;
    pthread_cond_t go, done;
    unsigned round;
    int busy, stop;
    _Atomic int next;
    double waiting;
    struct own {
        uint32_t *color;
        float *depth;
        uint16_t *who;                  /* solid ones: who is in front, by its place in the strip's list; 0: none */
        int w, solid_x0, solid_x1, solid_y0, solid_y1;
        long pixels[RDP_KINDS], tried, piled;
        const prim *pile[PILE];
        int npile;
        double copying;
    } own[MAX_THREADS];
} R = { .lock = PTHREAD_MUTEX_INITIALIZER, .go = PTHREAD_COND_INITIALIZER, .done = PTHREAD_COND_INITIALIZER };

/* ------------------------------------------------------------ the pixels */

#define EDGE 80         /* cut out: what has less alpha than this isn't there */

/* two registers: four pixels, B G R A each */
typedef struct { v8s lo, hi; } quad;

INLINE quad alphas(quad q)
{
    const v8u m = { 3, 3, 3, 3, 7, 7, 7, 7 };
    return (quad){ __builtin_shuffle(q.lo, m), __builtin_shuffle(q.hi, m) };
}

INLINE quad constant(const uint8_t c[4])
{
    v8s v = { c[0], c[1], c[2], c[3], c[0], c[1], c[2], c[3] };
    return (quad){ v, v };
}

/* 0..255 as a factor: 255 is 1 */
INLINE v8s factor(v8s c)
{
    return (c << 7) + (c >> 1);
}

INLINE v8s clamp255(v8s v)
{
    v &= ~(v >> 15);
    v8s over = (v8s)(v > 255);
    return (v & ~over) | (all8s(255) & over);
}

INLINE quad combine(const quad *in, rdp_equation e)
{
    if (e.a == e.b || e.c == IN_ZERO)
        return in[e.d];
    quad out;
    v8s flo = factor(in[e.c].lo), fhi = factor(in[e.c].hi);
    if (e.b == IN_ZERO && e.d == IN_ZERO) {
        out.lo = mulr(in[e.a].lo, flo);
        out.hi = mulr(in[e.a].hi, fhi);
        return out;
    }
    out.lo = clamp255(mulr(in[e.a].lo - in[e.b].lo, flo) + in[e.d].lo);
    out.hi = clamp255(mulr(in[e.a].hi - in[e.b].hi, fhi) + in[e.d].hi);
    return out;
}

INLINE quad join_alpha(quad color, quad alpha)
{
    const v8s m = { 0, 0, 0, -1, 0, 0, 0, -1 };
    return (quad){ (color.lo & ~m) | (alpha.lo & m), (color.hi & ~m) | (alpha.hi & m) };
}

/* the limits of a texture's texels, for sample: 8 bits behind the point */
typedef struct { v4i first_s, last_s, first_t, last_t, mask_s, mask_t; } limits;

INLINE v4i all4i(int x) { return (v4i){ x, x, x, x }; }

INLINE limits limits_of(const rdp_paint *p)
{
    limits l;
    const int cut_s = p->clamp_s >= 0, cut_t = p->clamp_t >= 0;
    l.first_s = all4i(cut_s ? 0 : INT32_MIN);
    l.first_t = all4i(cut_t ? 0 : INT32_MIN);
    l.last_s = all4i(cut_s ? (int)(p->clamp_s * 256) : 1 << 30);
    l.last_t = all4i(cut_t ? (int)(p->clamp_t * 256) : 1 << 30);
    l.mask_s = all4i(p->tex.repeat_s ? p->tex.w - 1 : -1);
    l.mask_t = all4i(p->tex.repeat_t ? p->tex.h - 1 : -1);
    return l;
}

/* Four texels, times 128. Smooth: each from the four around the point. */
INLINE quad sample(const rdp_paint *p, v4f s, v4f t, const limits *l, int smooth)
{
    quad out;
    const v4i u = mosti(leasti(toint(s), l->last_s), l->first_s), v = mosti(leasti(toint(t), l->last_t), l->first_t);
    const int pitch = p->tex.pitch;
    const v4i at = ((v >> 8) & l->mask_t) * pitch + ((u >> 8) & l->mask_s);
    const uint32_t *texels = p->tex.texels;
    if (!smooth) {
        v4u four = { texels[at[0]], texels[at[1]], texels[at[2]], texels[at[3]] };
        out.lo = low7((v16b)four);
        out.hi = high7((v16b)four);
        return out;
    }
    /* (down: in 128ths; across: of 1 << 15) */
    const v8s f = halve((v >> 1) & 127, (u & 255) << 7);
    const uint32_t *x0 = texels + at[0], *x1 = texels + at[1], *x2 = texels + at[2], *x3 = texels + at[3];
    const v8s r0 = DOWNWARD(x0, pitch, f, 0), r1 = DOWNWARD(x1, pitch, f, 1), r2 = DOWNWARD(x2, pitch, f, 2), r3 = DOWNWARD(x3, pitch, f, 3);
    const v8s a = firsts(r0, r1), b = firsts(r2, r3);
    const v16b f01 = { 8, 9, 8, 9, 8, 9, 8, 9, 10, 11, 10, 11, 10, 11, 10, 11 }, f23 = { 12, 13, 12, 13, 12, 13, 12, 13, 14, 15, 14, 15, 14, 15, 14, 15 };
    out.lo = a + mulr(seconds(r0, r1) - a, (v8s)__builtin_shuffle((v16b)f, f01));
    out.hi = b + mulr(seconds(r2, r3) - b, (v8s)__builtin_shuffle((v16b)f, f23));
    return out;
}

/* 0 to 255 << 7, as a factor: all of it is 1 */
INLINE v8s factor7(v8s c)
{
    return c + (c >> 8);
}

/* What a pixel is made of. All but ANY: of texel, shade, or both multiplied, alpha too. (CUT_TEXEL: of the texel
 * alone; the shade is there for the fog.) */
enum { ANY, SOLID, SEEN_THROUGH, CUT_OUT, CUT_TEXEL };

/* One line of a triangle: pixels [x0, x1). The kinds that most of the game is made of get a copy
 * of their own (KNOWN below), where the compiler leaves out what isn't needed. even: its shade is the same all over. */
INLINE void line(const prim *t, const rdp_paint *p, int y, int x0, int x1, uint32_t *cb, float *zb,
                 int textured, int smooth, int shaded, int simple, int fog, int depth, int even, unsigned frame)
{
    const float fx = (float)x0 - t->ox, fy = (float)y - t->oy;
    const v4f ramp = { 0, 1, 2, 3 };
    v4f val[PLANES], step[PLANES];
    v4f c, cstep4, cdx;

    for (int i = 0; i < PLANES; i++) {
        float base = t->v[i] + t->dx[i] * fx + t->dy[i] * fy;
        val[i] = base + ramp * t->dx[i];
        step[i] = all4f(t->dx[i] * 4);
    }
    cdx = (v4f){ t->cdx[0], t->cdx[1], t->cdx[2], t->cdx[3] };
    c = (v4f){ t->c[0], t->c[1], t->c[2], t->c[3] } + cdx * fx + (v4f){ t->cdy[0], t->cdy[1], t->cdy[2], t->cdy[3] } * fy;
    cstep4 = cdx * 4;
    const v4f cdx2 = cdx * 2, cdx3 = cdx * 3;

    const int z_test = depth && p->z_test, z_write = depth && p->z_write;
    const v4f bias = all4f(t->bias);
    const int kill = simple == ANY && (p->edge || p->dither);
    const int need_alpha = simple == ANY && (p->blend || kill);

    const limits limit = limits_of(p);

    quad in[IN_COUNT];
    const quad zero = { { 0 }, { 0 } };
    in[IN_ZERO] = zero;
    in[IN_COMBINED] = zero;
    if (!simple) {
        in[IN_ONE] = (quad){ all8s(255), all8s(255) };
        in[IN_PRIM] = constant(p->prim);
        in[IN_ENV] = constant(p->env);
        in[IN_PRIM_A] = alphas(in[IN_PRIM]);
        in[IN_ENV_A] = alphas(in[IN_ENV]);
        in[IN_TEXEL] = in[IN_TEXEL_A] = in[IN_SHADE] = in[IN_SHADE_A] = zero;
        in[IN_COMBINED_A] = zero;
    }
    const quad fog_color = constant(p->fog_color);
    const v8s fog7 = fog_color.lo << 7;
    v8s same_factor = zero.lo;
    if (shaded && even) {
        in[IN_SHADE] = constant(t->even_shade);
        same_factor = factor(in[IN_SHADE].lo);
    }

    for (int x = x0; x < x1; x += 4) {
        v4i mask;
        v4f z = val[Z];
        v4f old = { 0 };

        if (x + 4 <= x1)
            mask = (v4i){ -1, -1, -1, -1 };
        else
            mask = (v4i){ 0, 1, 2, 3 } < (x1 - x);
        if (z_test || z_write)
            memcpy(&old, zb + x, 16);
        if (z_test) {
            mask &= (z - bias) <= old;
            if (!any(mask))
                goto next;
        }

        v4f w = textured || !even ? all4f(1) / val[Q] : val[Q];
        v4u px, there;
        quad out = zero;

        if (simple != ANY) {
            /* texel, shade, or both multiplied, times 128 */
            quad by = { same_factor, same_factor };
            if (shaded && !even) {
                /* (a little may be left over at the edges) */
                const v4f k = w * (32767 / 255.0f);
                by.lo = most16(round16(c * k[0], (c + cdx) * k[1]), zero.lo);
                by.hi = most16(round16((c + cdx2) * k[2], (c + cdx3) * k[3]), zero.lo);
            }
            if (textured) {
                out = sample(p, val[S] * w, val[T] * w, &limit, smooth);
                if (shaded && simple != CUT_TEXEL) {
                    out.lo = mulr(out.lo, by.lo);
                    out.hi = mulr(out.hi, by.hi);
                }
            } else {
                out.lo = by.lo - (by.lo >> 8);
                out.hi = by.hi - (by.hi >> 8);
            }
            if (simple == CUT_OUT || simple == CUT_TEXEL) {
                mask &= (v4i)((v4u)narrow7(out.lo, out.hi) >> 24) >= EDGE;
                if (!any(mask))
                    goto next;
            }
            if (fog) {
                const quad f = alphas(by);
                out.lo += mulr(fog7 - out.lo, f.lo);
                out.hi += mulr(fog7 - out.hi, f.hi);
            }
            memcpy(&there, cb + x, 16);
            if (simple == SEEN_THROUGH) {
                const quad much = alphas(out);
                const v8s lo = low7((v16b)there), hi = high7((v16b)there);
                out.lo = lo + mulr(out.lo - lo, factor7(much.lo));
                out.hi = hi + mulr(out.hi - hi, factor7(much.hi));
            }
            px = (v4u)narrow7(out.lo, out.hi);
        } else {
            quad a = zero;
            if (textured) {
                quad q = sample(p, val[S] * w, val[T] * w, &limit, smooth);
                in[IN_TEXEL].lo = (q.lo + 64) >> 7;
                in[IN_TEXEL].hi = (q.hi + 64) >> 7;
                in[IN_TEXEL_A] = alphas(in[IN_TEXEL]);
            }
            if (shaded) {
                if (!even) {
                    in[IN_SHADE].lo = clamp255(round16(c * w[0], (c + cdx) * w[1]));
                    in[IN_SHADE].hi = clamp255(round16((c + cdx2) * w[2], (c + cdx3) * w[3]));
                }
                in[IN_SHADE_A] = alphas(in[IN_SHADE]);
            }
            out = combine(in, p->color[0]);
            if (need_alpha || p->cycles > 1)
                out = join_alpha(out, combine(in, p->alpha[0]));
            if (p->cycles > 1) {
                in[IN_COMBINED] = out;
                in[IN_COMBINED_A] = alphas(out);
                out = combine(in, p->color[1]);
                if (need_alpha)
                    out = join_alpha(out, combine(in, p->alpha[1]));
            }
            if (need_alpha)
                a = alphas(out);
            if (kill) {
                v4i a32 = { a.lo[0], a.lo[4], a.hi[0], a.hi[4] };
                if (p->edge)
                    mask &= a32 >= EDGE;
                if (p->dither) {
                    v4u n = { (unsigned)x, (unsigned)x + 1, (unsigned)x + 2, (unsigned)x + 3 };
                    n = (n + (unsigned)y * 7919u + frame * 104729u) * 2654435761u;
                    n ^= n >> 15;
                    n *= 2246822519u;
                    mask &= a32 > (v4i)(n >> 24);
                }
                if (!any(mask))
                    goto next;
            }
            if (fog) {
                quad f = alphas(in[IN_SHADE]);
                f = (quad){ factor(f.lo), factor(f.hi) };
                out.lo += mulr(fog_color.lo - out.lo, f.lo);
                out.hi += mulr(fog_color.hi - out.hi, f.hi);
            }
            memcpy(&there, cb + x, 16);
            if (p->blend) {
                v8s dlo = low((v16b)there), dhi = high((v16b)there);
                out.lo = dlo + mulr(out.lo - dlo, factor(a.lo));
                out.hi = dhi + mulr(out.hi - dhi, factor(a.hi));
            }
            px = (v4u)narrow(out.lo, out.hi);
        }
        px = (px & (v4u)mask) | (there & ~(v4u)mask);
        memcpy(cb + x, &px, 16);
        if (z_write) {
            v4f nz = (v4f)(((v4i)z & mask) | ((v4i)old & ~mask));
            memcpy(zb + x, &nz, 16);
        }
next:
        for (int i = 0; i < PLANES; i++)
            val[i] += step[i];
        c += cstep4;
    }
}

typedef void line_fn(const prim *t, const rdp_paint *p, int y, int x0, int x1, uint32_t *cb, float *zb, unsigned frame);

#define KNOWN(name, textured, smooth, shaded, simple, fog, depth) \
    static void name(const prim *t, const rdp_paint *p, int y, int x0, int x1, uint32_t *cb, float *zb, unsigned frame) \
    { line(t, p, y, x0, x1, cb, zb, textured, smooth, shaded, simple, fog, depth, 0, frame); } \
    static void name##_even(const prim *t, const rdp_paint *p, int y, int x0, int x1, uint32_t *cb, float *zb, unsigned frame) \
    { line(t, p, y, x0, x1, cb, zb, textured, smooth, shaded, simple, fog, depth, 1, frame); }
/* (the solid kinds: who is in front is known by then, see draw_strip) */
KNOWN(line_shade, 0, 0, 1, SOLID, 0, 0)
KNOWN(line_texture, 1, 1, 0, SOLID, 0, 0)
KNOWN(line_both, 1, 1, 1, SOLID, 0, 0)
KNOWN(line_shade_fog, 0, 0, 1, SOLID, 1, 0)
KNOWN(line_both_fog, 1, 1, 1, SOLID, 1, 0)
KNOWN(line_solid, p->textured, p->smooth_tex, p->shaded, ANY, p->fog, 0)
KNOWN(line_veil, 0, 0, 1, SEEN_THROUGH, 0, 1)
KNOWN(line_water, 1, 1, 1, SEEN_THROUGH, 0, 1)
KNOWN(line_cut, 1, 1, 0, CUT_OUT, 0, 1)
KNOWN(line_cut_fog, 1, 1, 1, CUT_TEXEL, 1, 1)
KNOWN(line_cut_both, 1, 1, 1, CUT_OUT, 0, 1)
KNOWN(line_mixed_smooth, 1, 1, 1, ANY, p->fog, 1)
KNOWN(line_mixed, p->textured, p->smooth_tex, p->shaded, ANY, p->fog, 1)

/* Nothing behind it shows through: no blending, no holes. */
static int is_solid(const rdp_paint *p)
{
    return !p->blend && !p->edge && !p->dither;
}

static int is(rdp_equation e, int a, int b, int c, int d)
{
    return e.a == a && e.b == b && e.c == c && e.d == d;
}

#define BOTH_WAYS(name) name, name##_even
enum { HOW_SHADE, HOW_TEXTURE, HOW_BOTH, HOW_SHADE_FOG, HOW_BOTH_FOG, HOW_SOLID, HOW_VEIL, HOW_WATER, HOW_CUT, HOW_CUT_FOG,
       HOW_CUT_BOTH, HOW_MIXED_SMOOTH, HOW_MIXED };
static line_fn *const lines[] = {       /* (twice the HOW, + 1 if the shade is even) */
    BOTH_WAYS(line_shade), BOTH_WAYS(line_texture), BOTH_WAYS(line_both), BOTH_WAYS(line_shade_fog), BOTH_WAYS(line_both_fog),
    BOTH_WAYS(line_solid), BOTH_WAYS(line_veil), BOTH_WAYS(line_water), BOTH_WAYS(line_cut), BOTH_WAYS(line_cut_fog),
    BOTH_WAYS(line_cut_both), BOTH_WAYS(line_mixed_smooth), BOTH_WAYS(line_mixed)
};

static int choose(const rdp_paint *p)
{
    const rdp_equation c = p->color[0], a = p->alpha[0];
    const int smooth = p->textured && p->smooth_tex;
    const int is_texel = smooth && (c.a == c.b || c.c == IN_ZERO) && c.d == IN_TEXEL, is_shade = (c.a == c.b || c.c == IN_ZERO) && c.d == IN_SHADE;
    const int is_both = smooth && p->shaded && is(c, IN_TEXEL, IN_ZERO, IN_SHADE, IN_ZERO);

    if (p->cycles == 1 && is_solid(p)) {
        if (is_both)
            return p->fog ? HOW_BOTH_FOG : HOW_BOTH;
        if (is_shade)
            return p->fog ? HOW_SHADE_FOG : HOW_SHADE;
        if (is_texel && !p->fog)
            return HOW_TEXTURE;
    } else if (p->cycles == 1 && !p->dither && p->blend != p->edge) {
        const int alpha_both = is(a, IN_TEXEL_A, IN_ZERO, IN_SHADE_A, IN_ZERO), alpha_plain = a.a == a.b || a.c == IN_ZERO;
        if (p->blend && !p->fog && is_both && alpha_both)
            return HOW_WATER;
        if (p->blend && !p->fog && is_shade && p->shaded && alpha_plain && a.d == IN_SHADE_A)
            return HOW_VEIL;
        if (p->edge && is_texel && alpha_plain && a.d == IN_TEXEL_A && (!p->fog || p->shaded))
            return p->fog ? HOW_CUT_FOG : HOW_CUT;
        if (p->edge && !p->fog && is_both && alpha_both)
            return HOW_CUT_BOTH;
    }
    return is_solid(p) ? HOW_SOLID : smooth ? HOW_MIXED_SMOOTH : HOW_MIXED;
}

/* ------------------------------------------------------------ flat ones */

/* Smoke, sky, trees, coins, letters: a picture that faces the camera. All of it is equally far away, so nothing
 * is in perspective; its lines are the screen's, so one line of the screen needs one line of the texture (smoothed
 * from two, once, not for each pixel); and the color is one for the whole triangle. Twenty puffs of smoke before the camera,
 * as when King Bob-omb ends, are 11 times the whole screen. */

enum { FLAT_NO, FLAT_SOLID, FLAT_BLEND, FLAT_EDGE };

/* a color equation that is the texture times something constant: what that is */
static int times_constant(rdp_equation e, int alpha, const rdp_paint *p, const float shade[4], uint8_t to[4])
{
    const int texel = alpha ? IN_TEXEL_A : IN_TEXEL;
    int from = alpha ? 3 : 0, end = alpha ? 4 : 3, by;

    if (e.c == IN_ZERO && e.d == texel)
        by = IN_ONE;
    else if (e.a == texel && e.b == IN_ZERO && e.d == IN_ZERO)
        by = e.c;
    else
        return 0;
    for (int i = from; i < end; i++) {
        if (by == IN_ONE)
            to[i] = 255;
        else if (by == (alpha ? IN_PRIM_A : IN_PRIM))
            to[i] = p->prim[i];
        else if (by == (alpha ? IN_ENV_A : IN_ENV))
            to[i] = p->env[i];
        else if (by == (alpha ? IN_SHADE_A : IN_SHADE) && shade)
            to[i] = (uint8_t)(shade[i] + 0.5f);
        else
            return 0;
    }
    return 1;
}

#define ROW 512

INLINE void flat_pixels(const prim *t, const rdp_paint *p, int y, int x0, int x1, uint32_t *cb, float *zb,
                        const uint16_t (*row)[4], int base, v4f s, v4f step_s, int kind)
{
    const int z_test = kind != FLAT_SOLID && p->z_test, z_write = kind != FLAT_SOLID && p->z_write;
    const float z0 = t->v[Z] + t->dx[Z] * ((float)x0 - t->ox) + t->dy[Z] * ((float)y - t->oy);
    const v4f ramp = { 0, 1, 2, 3 }, step_z = all4f(t->dx[Z] * 4), bias = all4f(t->bias);
    const v4i first = { base, base, base, base };
    const quad f = constant(t->flat_factor);
    const v8s by = factor(f.lo);
    v4f z = z0 + ramp * t->dx[Z];

    for (int x = x0; x < x1; x += 4, z += step_z, s += step_s) {
        v4i mask = { -1, -1, -1, -1 };
        v4f old = { 0 };
        if (x + 4 > x1)
            mask = (v4i){ 0, 1, 2, 3 } < (x1 - x);
        if (z_test || z_write)
            memcpy(&old, zb + x, 16);
        if (z_test) {
            mask &= (z - bias) <= old;
            if (!any(mask))
                continue;
        }
        v4i u = toint(s), at = (u >> 8) - first, fu = u & 255;
        v8u pair[4];
        /* (what is left out by the mask may be anywhere) */
        at &= ~(at < 0);
        at &= at < ROW;
        for (int i = 0; i < 4; i++)
            memcpy(&pair[i], row[at[i]], 16);
        const v8u firsts = { 0, 1, 2, 3, 8, 9, 10, 11 }, seconds = { 4, 5, 6, 7, 12, 13, 14, 15 };
        v8u f16 = (v8u)halve(fu, fu);
        v8u flo = __builtin_shuffle(f16, (v8u){ 0, 0, 0, 0, 1, 1, 1, 1 });
        v8u fhi = __builtin_shuffle(f16, (v8u){ 2, 2, 2, 2, 3, 3, 3, 3 });
        quad out;
        out.lo = (v8s)((__builtin_shuffle(pair[0], pair[1], firsts) * (256 - flo) + __builtin_shuffle(pair[0], pair[1], seconds) * flo) >> 8);
        out.hi = (v8s)((__builtin_shuffle(pair[2], pair[3], firsts) * (256 - fhi) + __builtin_shuffle(pair[2], pair[3], seconds) * fhi) >> 8);
        out.lo = mulr(out.lo, by);
        out.hi = mulr(out.hi, by);

        if (kind == FLAT_EDGE) {
            v4i a = { out.lo[3], out.lo[7], out.hi[3], out.hi[7] };
            mask &= a >= EDGE;
            if (!any(mask))
                continue;
        }
        v4u there;
        memcpy(&there, cb + x, 16);
        if (kind == FLAT_BLEND) {
            quad a = alphas(out);
            v8s dlo = low((v16b)there), dhi = high((v16b)there);
            out.lo = dlo + mulr(out.lo - dlo, factor(a.lo));
            out.hi = dhi + mulr(out.hi - dhi, factor(a.hi));
        }
        v4u px = (v4u)narrow(out.lo, out.hi);
        px = (px & (v4u)mask) | (there & ~(v4u)mask);
        memcpy(cb + x, &px, 16);
        if (z_write) {
            v4f nz = (v4f)(((v4i)z & mask) | ((v4i)old & ~mask));
            memcpy(zb + x, &nz, 16);
        }
    }
}

/* 0: not worth it, or not possible: the usual way then */
static int flat_line(const prim *t, const rdp_paint *p, int y, int x0, int x1, uint32_t *cb, float *zb)
{
    const float w = 1 / t->v[Q], fx = (float)x0 - t->ox, fy = (float)y - t->oy;
    const float ds = t->dx[S] * w, s0 = (t->v[S] + t->dx[S] * fx + t->dy[S] * fy) * w, s1 = s0 + ds * (float)(x1 - 1 - x0);
    const float least_s = s0 < s1 ? s0 : s1, most_s = s0 < s1 ? s1 : s0;
    uint16_t row[ROW + 2][4];

    if (!(least_s > -1e6f && most_s < 1e6f))
        return 0;
    const int base = ((int)least_s >> 8) - 1, n = ((int)most_s >> 8) - base + 3;
    if (n > ROW || n * 2 > x1 - x0)
        return 0;

    /* this line of the texture */
    int v = (int)((t->v[T] + t->dx[T] * (fx + (float)(x1 - x0) / 2) + t->dy[T] * fy) * w);
    if (p->clamp_t >= 0) {
        int last = (int)(p->clamp_t * 256);
        v = v > last ? last : v < 0 ? 0 : v;
    }
    const int line = p->tex.repeat_t ? (v >> 8) & (p->tex.h - 1) : v >> 8, last_s = p->clamp_s >= 0 ? (int)p->clamp_s : -1;
    const uint32_t *a = p->tex.texels + line * p->tex.pitch, *b = a + p->tex.pitch;
    const uint16_t fv = (uint16_t)(v & 255);
    for (int k = 0; k < n; k++) {
        int c = base + k;
        if (last_s >= 0)
            c = c > last_s ? last_s : c < 0 ? 0 : c;
        if (p->tex.repeat_s)
            c &= p->tex.w - 1;
        for (int i = 0; i < 4; i++) {
            uint16_t up = (uint16_t)(a[c] >> 8 * i & 255), down = (uint16_t)(b[c] >> 8 * i & 255);
            row[k][i] = (uint16_t)((up * (256 - fv) + down * fv) >> 8);
        }
    }
    for (int i = 0; i < 4; i++)         /* (read, but not used, past the end) */
        row[n][i] = row[n + 1][i] = 0;

    const v4f ramp = { 0, 1, 2, 3 };
    const v4f s = s0 + ramp * ds, step = all4f(ds * 4);
    if (t->flat == FLAT_BLEND)
        flat_pixels(t, p, y, x0, x1, cb, zb, (const uint16_t (*)[4])row, base, s, step, FLAT_BLEND);
    else if (t->flat == FLAT_EDGE)
        flat_pixels(t, p, y, x0, x1, cb, zb, (const uint16_t (*)[4])row, base, s, step, FLAT_EDGE);
    else
        flat_pixels(t, p, y, x0, x1, cb, zb, (const uint16_t (*)[4])row, base, s, step, FLAT_SOLID);
    return 1;
}

/* One color over everything: the pause, and when it gets dark between two places. */
static void curtain(const prim *t, int x0, int x1, uint32_t *cb)
{
    const quad c = constant(t->even_shade);
    const v8s much = all8s(factor(all8s(t->even_shade[3]))[0]);

    for (int x = x0; x < x1; x += 4) {
        v4u there;
        memcpy(&there, cb + x, 16);
        v8s lo = low((v16b)there), hi = high((v16b)there);
        v4u px = (v4u)narrow(lo + mulr(c.lo - lo, much), hi + mulr(c.hi - hi, much));
        if (x + 4 > x1) {
            v4u mask = (v4u)((v4i){ 0, 1, 2, 3 } < (x1 - x));
            px = (px & mask) | (there & ~mask);
        }
        memcpy(cb + x, &px, 16);
    }
}

/* ------------------------------------------------------------ the strips */

/* Where a triangle is on a line: pixels [x0, x1). (A pixel belongs to who covers its middle: none twice, none
 * left out between neighbours.) */
INLINE int span(const prim *t, const rdp_paint *p, int y, int *x0, int *x1)
{
    float yc = (float)y + 0.5f;
    int lower = yc >= t->ymid;
    float xa = t->ex[0] + (yc - t->ey[0]) * t->slope[0];
    float xb = t->ex[1 + lower] + (yc - t->ey[1 + lower]) * t->slope[1 + lower];
    float l = t->long_left ? xa : xb, r = t->long_left ? xb : xa;
    l = l < p->x0 ? p->x0 : l > p->x1 ? p->x1 : l;
    r = r < p->x0 ? p->x0 : r > p->x1 ? p->x1 : r;
    *x0 = (int)ceilf(l - 0.5f);
    *x1 = (int)ceilf(r - 0.5f);
    return *x0 < *x1;
}

/* One line of a solid triangle, but only its depth, and its number where it is in front. */
static void cover(const prim *t, const rdp_paint *p, int y, int x0, int x1, float *zb, uint16_t *who, uint16_t id)
{
    if (!p->z_test && !p->z_write) {
        for (int x = x0; x < x1; x++)
            who[x] = id;
        return;
    }
    const v4f ramp = { 0, 1, 2, 3 }, step4 = all4f(t->dx[Z] * 4), bias = all4f(t->bias);
    const v8s count = { 0, 1, 2, 3, 4, 5, 6, 7 }, me = all8s(id);
    const v4i always = p->z_test ? (v4i){ 0 } : (v4i){ -1, -1, -1, -1 };
    v4f z = t->v[Z] + t->dx[Z] * ((float)x0 - t->ox) + t->dy[Z] * ((float)y - t->oy) + ramp * t->dx[Z];

    for (int x = x0; x < x1; x += 8) {
        v4f za = z, zc = z + step4, a, c;
        z = zc + step4;
        v8s old;
        memcpy(&a, zb + x, 16);
        memcpy(&c, zb + x + 4, 16);
        memcpy(&old, who + x, 16);
        v4i ma = ((za - bias) <= a) | always, mc = ((zc - bias) <= c) | always;
        if (x + 8 > x1) {
            v8s in = count < all8s(x1 - x);
            ma &= (v4i)__builtin_shuffle(in, (v8s){ 0, 0, 1, 1, 2, 2, 3, 3 });
            mc &= (v4i)__builtin_shuffle(in, (v8s){ 4, 4, 5, 5, 6, 6, 7, 7 });
        }
        v8s m = halve(ma, mc);
        old = (old & ~m) | (me & m);
        memcpy(who + x, &old, 16);
        if (p->z_write) {
            a = (v4f)(((v4i)za & ma) | ((v4i)a & ~ma));
            c = (v4f)(((v4i)zc & mc) | ((v4i)c & ~mc));
            memcpy(zb + x, &a, 16);
            memcpy(zb + x + 4, &c, 16);
        }
    }
}

/* The levels are not quite tight: where the corner of one triangle lies on the long edge of another, that corner was
 * rounded to whole units, and a unit, here and there two, is open between them (5000 places in all levels). The N64 drew each
 * pixel that a triangle as much as touched, and had few of them. Here one would see the sky through it. So a
 * solid triangle has a rim around it, one and a half units wide, and a little farther away than it is: whatever is really there, next
 * to it, is in front of its rim; what shines through from far behind is not. */
#define RIM 1.5f                /* units; but not more than so many pixels */
#define RIM_MOST 8.0f
#define BEHIND 50.0f            /* units */

INLINE void rim_part(const prim *t, int y, int x0, int x1, float *zb, uint16_t *who, uint16_t id)
{
    const float fx = (float)x0 - t->ox, fy = (float)y - t->oy;
    float z = t->v[Z] + t->dx[Z] * fx + t->dy[Z] * fy, q = t->v[Q] + t->dx[Q] * fx + t->dy[Q] * fy;

    for (int x = x0; x < x1; x++, z += t->dx[Z], q += t->dx[Q]) {
        if (q <= 0)
            continue;
        float back = (z < t->near ? t->near : z) + t->back * q * q / (1 + BEHIND * q);
        if (back <= zb[x]) {
            zb[x] = back;
            who[x] = id;
        }
    }
}

/* One line of it: what the triangle with its rim has, but it alone (pixels [x0, x1)) has not. */
static void rim(const prim *t, const rdp_paint *p, int y, int x0, int x1, struct own *o, float *zb, uint16_t *who, uint16_t id)
{
    const float yc = (float)y + 0.5f;
    float l = t->rim_x0, r = t->rim_x1;

    for (int i = 0; i < 3; i++) {
        if (isinf(t->rim_slope[i]))     /* (level: where it ends above and below is enough) */
            continue;
        float x = t->rim_ex[i] + (yc - t->rim_ey[i]) * t->rim_slope[i];
        if ((i == 0) == (t->long_left != 0))
            l = x > l ? x : l;
        else
            r = x < r ? x : r;
    }
    l = l < p->x0 ? p->x0 : l > p->x1 ? p->x1 : l;
    r = r < p->x0 ? p->x0 : r > p->x1 ? p->x1 : r;
    int from = (int)ceilf(l - 0.5f), to = (int)ceilf(r - 0.5f);
    if (x0 >= x1)
        x0 = x1 = to;
    if (from < x0)
        rim_part(t, y, from, x0 < to ? x0 : to, zb, who, id);
    if (x1 < to)
        rim_part(t, y, x1 > from ? x1 : from, to, zb, who, id);
    o->solid_x0 = from < o->solid_x0 ? from : o->solid_x0;
    o->solid_x1 = to > o->solid_x1 ? to : o->solid_x1;
}

/* The solid ones so far, painted: each pixel once, by the one that is in front. */
static void paint_solid(struct own *o, const struct strip *s, int top, int pitch)
{
    for (int y = o->solid_y0; y < o->solid_y1; y++) {
        uint16_t *who = o->who + (y - top) * pitch;
        uint32_t *cb = o->color + (y - top) * pitch;
        int x = o->solid_x0;
        const int end = o->solid_x1;
        while (x < end) {
            const uint16_t id = who[x];
            int from = x;
            /* (as far as it is the same one: eight at a time) */
            const v8s me = all8s(id);
            for (x++; x + 8 <= end; x += 8) {
                v8s eight;
                memcpy(&eight, who + x, 16);
                if (!all((v4i)(eight == me) == -1))     /* (two 16-bit answers in each of the four) */
                    break;
            }
            while (x < end && who[x] == id)
                x++;
            if (!id)
                continue;
            const prim *t = &R.prims[s->of[id - 1]];
            const rdp_paint *p = &R.paints[t->color];
            o->pixels[t->kind_of] += x - from;
            if (!t->flat || !flat_line(t, p, y, from, x, cb, NULL))
                lines[t->how * 2 + t->even](t, p, y, from, x, cb, NULL, R.frame);
        }
        memset(who + o->solid_x0, 0, (size_t)(end - o->solid_x0) * 2);
    }
    o->solid_y0 = o->solid_x0 = 1 << 20;
    o->solid_y1 = o->solid_x1 = 0;
}

/* ------------------------------------------------------------ the pile */

/* When a boss ends, twenty puffs of smoke hang before the camera, each as large as the screen: 19 times the whole screen
 * to mix. But each is a picture of 32x32, drawn so large that one of its texels is 30 pixels or more. So what such puffs do
 * to a piece of the screen is found out for every fourth pixel of every fourth line only, for all that lie one on
 * the other: how much light they add, and how much of what is behind them they let through. In between that changes evenly, and is
 * put on the screen once. Where the ground or Mario is in front of a part of a puff, that puff is drawn there as
 * ever, in its turn. */

#define GRID 4
#define PIECE 28                /* pixels across: 8 points, two times four, with 7 steps between them */
#define ACROSS (PIECE / GRID + 1)
#define DOWN (RDP_STRIP / GRID + 1)
typedef struct { quad p[DOWN][ACROSS / 4]; int used; } soft;    /* B, G, R added, and what is let through, times 128 */

static void soft_begin(soft *a)
{
    const v8s nothing = { 0, 0, 0, 255 << 7, 0, 0, 0, 255 << 7 };
    for (int j = 0; j < DOWN; j++)
        for (int i = 0; i < ACROSS / 4; i++)
            a->p[j][i] = (quad){ nothing, nothing };
    a->used = 0;
}

/* One more puff: at the points [from, to) of each line. */
static void soft_add(soft *a, const prim *t, const rdp_paint *p, int x, int y, const int from[DOWN], const int to[DOWN])
{
    const float w = 1 / t->v[Q], fx = (float)x - t->ox, fy = (float)y - t->oy;
    const float ds = t->dx[S] * w * GRID, dt = t->dx[T] * w * GRID, es = t->dy[S] * w * GRID, et = t->dy[T] * w * GRID;
    const float s0 = (t->v[S] + t->dx[S] * fx + t->dy[S] * fy) * w, t0 = (t->v[T] + t->dx[T] * fx + t->dy[T] * fy) * w;
    const limits limit = limits_of(p);
    const v8s by = factor(constant(t->flat_factor).lo);
    const v8s light = { -1, -1, -1, 0, -1, -1, -1, 0 };
    const v4f ramp = { 0, 1, 2, 3 };

    a->used = 1;
    for (int j = 0; j < DOWN; j++) {
        if (from[j] >= to[j])
            continue;
        for (int i = from[j] / 4; i < ACROSS / 4 && i * 4 < to[j]; i++) {
            const v4f k = ramp + (float)(i * 4);
            quad c = sample(p, s0 + es * (float)j + k * ds, t0 + et * (float)j + k * dt, &limit, 1);
            c.lo = mulr(c.lo, by);
            c.hi = mulr(c.hi, by);
            quad much = alphas(c);
            const v8s n = all8s(0) + (v8s){ 0, 0, 0, 0, 1, 1, 1, 1 } + (int16_t)(i * 4);
            much.lo = factor7(much.lo) & (n >= (int16_t)from[j]) & (n < (int16_t)to[j]);
            much.hi = factor7(much.hi) & (n + 2 >= (int16_t)from[j]) & (n + 2 < (int16_t)to[j]);
            quad *at = &a->p[j][i];
            at->lo += mulr((c.lo & light) - at->lo, much.lo);
            at->hi += mulr((c.hi & light) - at->hi, much.hi);
        }
    }
}

/* Onto the screen: w x h pixels at cb. (Up to three more across, which stay as they are: nothing is added to them.) */
static void soft_end(soft *a, uint32_t *cb, int pitch, int w, int h)
{
    if (!a->used)
        return;
    const v8s light = { -1, -1, -1, 0, -1, -1, -1, 0 };
    for (int y = 0; y < h; y++) {
        const int j = y / GRID;
        const int16_t f = (int16_t)(y % GRID * (32768 / GRID));
        v8s line[ACROSS / 2];
        for (int i = 0; i < ACROSS / 4; i++) {
            line[i * 2] = a->p[j][i].lo + mulr(a->p[j + 1][i].lo - a->p[j][i].lo, all8s(f));
            line[i * 2 + 1] = a->p[j][i].hi + mulr(a->p[j + 1][i].hi - a->p[j][i].hi, all8s(f));
        }
        uint32_t *to = cb + y * pitch;
        for (int x = 0; x < w; x += 4) {
            const int i = x / GRID;
            const v8s here = line[i / 2], after = line[(i + 1) / 2];
            const v8s p0 = i & 1 ? __builtin_shuffle(here, (v8s){ 4, 5, 6, 7, 4, 5, 6, 7 }) : __builtin_shuffle(here, (v8s){ 0, 1, 2, 3, 0, 1, 2, 3 });
            const v8s p1 = i & 1 ? __builtin_shuffle(after, (v8s){ 0, 1, 2, 3, 0, 1, 2, 3 }) : __builtin_shuffle(after, (v8s){ 4, 5, 6, 7, 4, 5, 6, 7 });
            const v8s step = p1 - p0;
            quad add = { p0 + mulr(step, (v8s){ 0, 0, 0, 0, 8192, 8192, 8192, 8192 }), p0 + mulr(step, (v8s){ 16384, 16384, 16384, 16384, 24576, 24576, 24576, 24576 }) };
            /* (255 << 7 is all of it: a little is missing to 1, as in factor) */
            quad through = alphas(add);
            v4u there;
            memcpy(&there, to + x, 16);
            quad out = { mulr(low7((v16b)there), factor7(through.lo)) + (add.lo & light), mulr(high7((v16b)there), factor7(through.hi)) + (add.hi & light) };
            v4u px = (v4u)narrow7(out.lo, out.hi) | 0xff000000u;
            memcpy(to + x, &px, 16);
        }
    }
    soft_begin(a);
}

/* Where it is on the line through the middle of pixel y: as in span, but without the picture's limits. */
INLINE void soft_span(const prim *t, int y, int *from, int *to)
{
    const float yc = (float)y + 0.5f;
    *from = *to = 0;
    if (yc < t->ey[0] || yc >= t->ybottom)
        return;
    int lower = yc >= t->ymid;
    float xa = t->ex[0] + (yc - t->ey[0]) * t->slope[0], xb = t->ex[1 + lower] + (yc - t->ey[1 + lower]) * t->slope[1 + lower];
    float l = t->long_left ? xa : xb, r = t->long_left ? xb : xa;
    l = l < -1e5f ? -1e5f : l > 1e5f ? 1e5f : l;
    r = r < -1e5f ? -1e5f : r > 1e5f ? 1e5f : r;
    *from = (int)ceilf(l - 0.5f);
    *to = (int)ceilf(r - 0.5f);
}

static void paint_pile(struct own *o, int top, int bottom, int pitch)
{
    const int n = o->npile, h = bottom - top;
    int l[PILE][DOWN], r[PILE][DOWN], first = R.w, last = 0;

    for (int k = 0; k < n; k++)
        for (int j = 0; j < DOWN; j++) {
            soft_span(o->pile[k], top + j * GRID, &l[k][j], &r[k][j]);
            if (l[k][j] < r[k][j]) {
                first = l[k][j] < first ? l[k][j] : first;
                last = r[k][j] > last ? r[k][j] : last;
            }
        }
    o->npile = 0;
    last = last > R.w ? R.w : last;
    first = first < 0 ? 0 : first;
    for (int x = first / PIECE * PIECE; x < last; x += PIECE) {
        const int w = x + PIECE < R.w ? PIECE : R.w - x;
        uint32_t *cb = o->color + x;
        float lo = 2, hi = -2;
        soft a;

        soft_begin(&a);
        for (int k = 0; k < n; k++) {
            const prim *t = o->pile[k];
            const rdp_paint *p = &R.paints[t->color];
            int from[DOWN], to[DOWN], some = 0;
            for (int j = 0; j < DOWN; j++) {
                from[j] = l[k][j] <= x ? 0 : (l[k][j] - x + GRID - 1) / GRID;
                to[j] = r[k][j] <= x ? 0 : (r[k][j] - x + GRID - 1) / GRID;
                to[j] = to[j] > ACROSS ? ACROSS : to[j];
                some |= from[j] < to[j];
            }
            if (!some)
                continue;
            int exact = p->x0 > x || p->x1 < x + w || p->y0 > top || p->y1 < bottom;
            if (p->z_test && !exact) {
                if (hi < lo) {          /* (the nearest and the farthest there is) */
                    v4f near = all4f(2), far = all4f(-2);
                    for (int y = 0; y < h; y++)
                        for (int i = 0; i < w; i += 4) {
                            v4f z;
                            memcpy(&z, o->depth + y * pitch + x + i, 16);
                            /* (past the screen's edge there is nothing) */
                            const v4i in = (v4i){ 0, 1, 2, 3 } < w - i;
                            near = least(near, (v4f)(((v4i)z & in) | ((v4i)all4f(2) & ~in)));
                            far = most(far, (v4f)(((v4i)z & in) | ((v4i)all4f(-2) & ~in)));
                        }
                    near = least(near, __builtin_shuffle(near, (v4i){ 2, 3, 0, 1 }));
                    far = most(far, __builtin_shuffle(far, (v4i){ 2, 3, 0, 1 }));
                    lo = near[0] < near[1] ? near[0] : near[1];
                    hi = far[0] > far[1] ? far[0] : far[1];
                }
                const float z = t->v[Z] - t->bias;
                if (z > hi)
                    continue;
                exact = z > lo;
            }
            if (!exact) {
                soft_add(&a, t, p, x, top, from, to);
                o->piled += w * h;
                continue;
            }
            soft_end(&a, cb, pitch, w, h);
            for (int y = t->y0 > top ? t->y0 : top; y < bottom && y < t->y1; y++) {
                int x0, x1;
                if (!span(t, p, y, &x0, &x1))
                    continue;
                x0 = x0 < x ? x : x0;
                x1 = x1 > x + w ? x + w : x1;
                if (x0 >= x1)
                    continue;
                o->pixels[RDP_MIXED] += x1 - x0;
                lines[t->how * 2 + t->even](t, p, y, x0, x1, o->color + (y - top) * pitch, o->depth + (y - top) * pitch, R.frame);
            }
        }
        soft_end(&a, cb, pitch, w, h);
    }
}

/* First who is in front, then the colors, as long as all is solid: then hills and walls that others hide cost
 * next to nothing. What one can see through comes in its turn, over what is there. */
static void draw_strip(int index, struct own *o)
{
    const int top = index * RDP_STRIP, bottom = top + RDP_STRIP < R.h ? top + RDP_STRIP : R.h;
    const int pitch = o->w;
    const struct strip *s = &R.strips[index];

    /* (black to begin with, unless the game fills all of it first, as it nearly always does) */
    int filled = 0;
    for (int k = 0; k < s->n && !filled; k++) {
        const prim *t = &R.prims[s->of[k]];
        if (t->kind == TRIANGLE)
            break;
        filled = t->kind == FILL && t->x0 <= 0 && t->x1 >= R.w && t->y0 <= top && t->y1 >= bottom;
    }
    if (!filled)
        for (int i = 0; i < pitch * (bottom - top); i++)
            o->color[i] = 0xff000000u;
    o->solid_y0 = o->solid_x0 = 1 << 20;
    o->solid_y1 = o->solid_x1 = 0;
    for (int k = 0; k < s->n; k++) {
        const prim *t = &R.prims[s->of[k]];
        int y0 = t->y0 > top ? t->y0 : top, y1 = t->y1 < bottom ? t->y1 : bottom, x0, x1;

        if (t->kind != TRIANGLE) {
            paint_solid(o, s, top, pitch);
            if (o->npile)
                paint_pile(o, top, bottom, pitch);
            for (int y = y0; y < y1; y++) {
                uint32_t *cb = o->color + (y - top) * pitch;
                float *zb = o->depth + (y - top) * pitch;
                if (t->kind == FILL)
                    for (int x = t->x0; x < t->x1; x++)
                        cb[x] = t->color;
                else
                    for (int x = t->x0; x < t->x1; x++)
                        zb[x] = 1;
            }
            continue;
        }

        const rdp_paint *p = &R.paints[t->color];
        if (t->solid && k < 65535) {
            if (o->npile)
                paint_pile(o, top, bottom, pitch);
            if (t->has_rim) {
                y0 = t->rim_y0 > top ? t->rim_y0 : top;
                y1 = t->rim_y1 < bottom ? t->rim_y1 : bottom;
            }
            for (int y = y0; y < y1; y++) {
                x0 = x1 = 0;
                if (y >= t->y0 && y < t->y1 && span(t, p, y, &x0, &x1)) {
                    o->tried += x1 - x0;
                    cover(t, p, y, x0, x1, o->depth + (y - top) * pitch, o->who + (y - top) * pitch, (uint16_t)(k + 1));
                    o->solid_x0 = x0 < o->solid_x0 ? x0 : o->solid_x0;
                    o->solid_x1 = x1 > o->solid_x1 ? x1 : o->solid_x1;
                }
                if (t->has_rim)
                    rim(t, p, y, x0, x1, o, o->depth + (y - top) * pitch, o->who + (y - top) * pitch, (uint16_t)(k + 1));
            }
            o->solid_y0 = y0 < o->solid_y0 ? y0 : o->solid_y0;
            o->solid_y1 = y1 > o->solid_y1 ? y1 : o->solid_y1;
            continue;
        }
        paint_solid(o, s, top, pitch);
        if (t->soft) {
            if (o->npile == PILE)
                paint_pile(o, top, bottom, pitch);
            o->pile[o->npile++] = t;
            continue;
        }
        if (o->npile)
            paint_pile(o, top, bottom, pitch);
        for (int y = y0; y < y1; y++)
            if (span(t, p, y, &x0, &x1)) {
                uint32_t *cb = o->color + (y - top) * pitch;
                float *zb = o->depth + (y - top) * pitch;
                o->pixels[t->kind_of] += x1 - x0;
                if (t->how == HOW_VEIL && t->even && !p->z_test && !p->z_write)
                    curtain(t, x0, x1, cb);
                else if (!t->flat || !flat_line(t, p, y, x0, x1, cb, zb))
                    lines[t->how * 2 + t->even](t, p, y, x0, x1, cb, zb, R.frame);
            }
    }
    paint_solid(o, s, top, pitch);
    if (o->npile)
        paint_pile(o, top, bottom, pitch);
    double t0 = pi_now();
    for (int y = top; y < bottom; y++)
        memcpy(R.to + (size_t)y * (size_t)R.w, o->color + (y - top) * pitch, (size_t)R.w * 4);
    o->copying += pi_now() - t0;
}

static void work(struct own *o)
{
    int pitch = (R.w + 15) & ~7;        /* (up to eight pixels are written at a time) */
    if (o->w != pitch) {
        free(o->color);
        free(o->depth);
        free(o->who);
        o->color = aligned_alloc(64, (size_t)(pitch * RDP_STRIP * 4 + 63) & ~63u);
        o->depth = aligned_alloc(64, (size_t)(pitch * RDP_STRIP * 4 + 63) & ~63u);
        o->who = aligned_alloc(64, (size_t)(pitch * RDP_STRIP * 2 + 63) & ~63u);
        if (!o->color || !o->depth || !o->who)
            abort();
        memset(o->who, 0, (size_t)(pitch * RDP_STRIP) * 2);
        o->w = pitch;
    }
    memset(o->pixels, 0, sizeof(o->pixels));
    o->copying = 0;
    o->tried = o->piled = 0;
    o->npile = 0;
    for (int i; (i = atomic_fetch_add(&R.next, 1)) < R.nstrips;)
        draw_strip(i, o);
}

static void *helper(void *arg)
{
    struct own *o = arg;
    unsigned seen = 0;

    pthread_mutex_lock(&R.lock);
    for (;;) {
        while (R.round == seen && !R.stop)
            pthread_cond_wait(&R.go, &R.lock);
        if (R.stop)
            break;
        seen = R.round;
        pthread_mutex_unlock(&R.lock);
        work(o);
        pthread_mutex_lock(&R.lock);
        if (--R.busy == 0)
            pthread_cond_signal(&R.done);
    }
    pthread_mutex_unlock(&R.lock);
    return NULL;
}

void rdp_start(void)
{
    int n = pi_setting("RM64_THREADS", 0);
    if (n <= 0)
        n = (int)sysconf(_SC_NPROCESSORS_ONLN);
    n = n < 1 ? 1 : n > MAX_THREADS ? MAX_THREADS : n;
    R.threads = 1;
    while (R.threads < n && pthread_create(&R.thread[R.threads], NULL, helper, &R.own[R.threads]) == 0)
        R.threads++;
    printf("picture: drawn by %d core%s\n", R.threads, R.threads == 1 ? "" : "s");
}

void rdp_stop(void)
{
    pthread_mutex_lock(&R.lock);
    R.stop = 1;
    pthread_cond_broadcast(&R.go);
    pthread_mutex_unlock(&R.lock);
    for (int i = 1; i < R.threads; i++)
        pthread_join(R.thread[i], NULL);
    R.threads = 0;
}

/* ------------------------------------------------------------ the list */

static void *grow(void *p, int need, int *room, size_t size)
{
    if (need <= *room)
        return p;
    *room = need + need / 2 + 64;
    p = realloc(p, (size_t)*room * size);
    if (!p) {
        fprintf(stderr, "picture: no memory\n");
        abort();
    }
    return p;
}

void rdp_begin(uint32_t *to, int w, int h)
{
    R.to = to;
    R.w = w;
    R.h = h;
    R.n = R.npaints = 0;
    R.nstrips = (h + RDP_STRIP - 1) / RDP_STRIP;
    if (R.nstrips > R.strips_room) {
        int before = R.strips_room;
        R.strips = grow(R.strips, R.nstrips, &R.strips_room, sizeof(*R.strips));
        memset(R.strips + before, 0, (size_t)(R.strips_room - before) * sizeof(*R.strips));
    }
    for (int i = 0; i < R.nstrips; i++)
        R.strips[i].n = 0;
}

static void add(void)
{
    const prim *t = &R.prims[R.n];
    const int y0 = t->kind == TRIANGLE && t->has_rim ? t->rim_y0 : t->y0, y1 = t->kind == TRIANGLE && t->has_rim ? t->rim_y1 : t->y1;
    for (int i = y0 / RDP_STRIP; i <= (y1 - 1) / RDP_STRIP; i++) {
        struct strip *s = &R.strips[i];
        s->of = grow(s->of, s->n + 1, &s->room, sizeof(*s->of));
        s->of[s->n++] = (uint32_t)R.n;
    }
    R.n++;
}

static void box(int kind, int x0, int y0, int x1, int y1, uint32_t color)
{
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > R.w ? R.w : x1;
    y1 = y1 > R.h ? R.h : y1;
    if (x0 >= x1 || y0 >= y1)
        return;
    R.prims = grow(R.prims, R.n + 1, &R.room, sizeof(*R.prims));
    prim *t = &R.prims[R.n];
    t->kind = (int16_t)kind;
    t->x0 = (int16_t)x0;
    t->x1 = (int16_t)x1;
    t->y0 = (int16_t)y0;
    t->y1 = (int16_t)y1;
    t->color = color;
    add();
}

void rdp_fill(int x0, int y0, int x1, int y1, uint32_t color)
{
    box(FILL, x0, y0, x1, y1, color | 0xff000000u);
}

void rdp_clear_depth(int x0, int y0, int x1, int y1)
{
    box(CLEAR_DEPTH, x0, y0, x1, y1, 0);
}

/* What lies on a surface is a little nearer, or the two would flicker. By so many units that it may really be under it (the game
 * knows the ground in whole units only), seen from any side: as many pixels farther down the slope; and two pixels more. */
#define ABOVE_IT 1.25f

void rdp_lens(float unit, float depth, int rim)
{
    R.unit = unit;
    R.depth = depth;
    R.rim = rim;
}

/* The edges of its rim: each as far outside as its width is there, which is less where it is farther away. */
static void add_rim(prim *t, const rdp_paint *p, const rdp_vertex *const v[3])
{
    static const int ends[3][2] = { { 0, 2 }, { 0, 1 }, { 1, 2 } };
    float wide[3], x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;

    for (int i = 0; i < 3; i++) {
        wide[i] = RIM * R.unit * v[i]->q + 0.02f;
        wide[i] = wide[i] > RIM_MOST ? RIM_MOST : wide[i];
        x0 = fminf(x0, v[i]->x - wide[i]);
        x1 = fmaxf(x1, v[i]->x + wide[i]);
        y0 = fminf(y0, v[i]->y - wide[i]);
        y1 = fmaxf(y1, v[i]->y + wide[i]);
    }
    for (int i = 0; i < 3; i++) {
        const rdp_vertex *a = v[ends[i][0]], *b = v[ends[i][1]];
        float dx = b->x - a->x, dy = b->y - a->y, n = sqrtf(dx * dx + dy * dy);
        float side = (i == 0) == (t->long_left != 0) ? -1 : 1;
        t->rim_slope[i] = INFINITY;
        if (n < 1e-6f)
            continue;
        float nx = side * dy / n, ny = -side * dx / n, wa = wide[ends[i][0]], wb = wide[ends[i][1]];
        float ax = a->x + nx * wa, ay = a->y + ny * wa, bx = b->x + nx * wb, by = b->y + ny * wb;
        if (by - ay > 1e-3f) {
            t->rim_ex[i] = ax;
            t->rim_ey[i] = ay;
            t->rim_slope[i] = (bx - ax) / (by - ay);
        }
    }
    y0 = y0 < p->y0 ? p->y0 : y0 > p->y1 ? p->y1 : y0;
    y1 = y1 < p->y0 ? p->y0 : y1 > p->y1 ? p->y1 : y1;
    t->rim_x0 = x0;
    t->rim_x1 = x1;
    t->rim_y0 = (int16_t)ceilf(y0 - 0.5f);
    t->rim_y1 = (int16_t)ceilf(y1 - 0.5f);
    t->near = fminf(v[0]->z, fminf(v[1]->z, v[2]->z));
    t->back = R.depth * BEHIND;
    t->has_rim = t->rim_y0 < t->rim_y1;
}

void rdp_triangle(const rdp_paint *p, int changed, const rdp_vertex *a, const rdp_vertex *b, const rdp_vertex *c)
{
    const rdp_vertex *v[3] = { a, b, c }, *x;

    /* by height; two that share an edge must see it the same way round */
#define ABOVE(p, q) ((p)->y < (q)->y || ((p)->y == (q)->y && (p)->x < (q)->x))
    if (ABOVE(v[1], v[0]))
        x = v[0], v[0] = v[1], v[1] = x;
    if (ABOVE(v[2], v[1]))
        x = v[1], v[1] = v[2], v[2] = x;
    if (ABOVE(v[1], v[0]))
        x = v[0], v[0] = v[1], v[1] = x;

    if (changed || !R.npaints) {
        R.paints = grow(R.paints, R.npaints + 1, &R.paints_room, sizeof(*R.paints));
        R.paints[R.npaints++] = *p;
    }

    float top = v[0]->y, bottom = v[2]->y;
    top = top < p->y0 ? p->y0 : top > p->y1 ? p->y1 : top;
    bottom = bottom < p->y0 ? p->y0 : bottom > p->y1 ? p->y1 : bottom;
    int y0 = (int)ceilf(top - 0.5f), y1 = (int)ceilf(bottom - 0.5f);
    const int with_rim = R.rim && is_solid(p) && p->z_test && p->z_write && !p->decal;
    if (y0 >= y1 && !with_rim)
        return;
    float left = fminf(a->x, fminf(b->x, c->x)), right = fmaxf(a->x, fmaxf(b->x, c->x));
    if (right <= (float)p->x0 || left >= (float)p->x1)
        return;

    float ax = v[1]->x - v[0]->x, ay = v[1]->y - v[0]->y, bx = v[2]->x - v[0]->x, by = v[2]->y - v[0]->y;
    float area = ax * by - bx * ay;
    if (area == 0 || !isfinite(area))
        return;

    R.prims = grow(R.prims, R.n + 1, &R.room, sizeof(*R.prims));
    prim *t = &R.prims[R.n];
    t->kind = TRIANGLE;
    t->y0 = (int16_t)y0;
    t->y1 = (int16_t)y1;
    t->color = (uint32_t)(R.npaints - 1);
    t->long_left = area > 0;            /* (the middle corner is right of the long edge) */
    t->ymid = v[1]->y;
    t->ex[0] = v[0]->x, t->ey[0] = v[0]->y, t->slope[0] = bx / by;
    t->ex[1] = v[0]->x, t->ey[1] = v[0]->y, t->slope[1] = ay > 0 ? ax / ay : 0;
    float cy = v[2]->y - v[1]->y;
    t->ex[2] = v[1]->x, t->ey[2] = v[1]->y, t->slope[2] = cy > 0 ? (v[2]->x - v[1]->x) / cy : 0;
    t->ox = v[0]->x - 0.5f;
    t->oy = v[0]->y - 0.5f;

    float k = 1 / area;
    float at[3][PLANES + 4];
    for (int i = 0; i < 3; i++) {
        float q = v[i]->q;
        at[i][Q] = q;
        at[i][S] = v[i]->s * q * 256;
        at[i][T] = v[i]->t * q * 256;
        at[i][Z] = v[i]->z;
        for (int j = 0; j < 4; j++)
            at[i][PLANES + j] = v[i]->c[j] * q;
    }
    float dx[PLANES + 4], dy[PLANES + 4];
    for (int i = 0; i < PLANES + 4; i++) {
        float d1 = at[1][i] - at[0][i], d2 = at[2][i] - at[0][i];
        dx[i] = (d1 * by - d2 * ay) * k;
        dy[i] = (d2 * ax - d1 * bx) * k;
    }
    memcpy(t->v, at[0], sizeof(t->v));
    memcpy(t->dx, dx, sizeof(t->dx));
    memcpy(t->dy, dy, sizeof(t->dy));
    memcpy(t->c, at[0] + PLANES, sizeof(t->c));
    memcpy(t->cdx, dx + PLANES, sizeof(t->cdx));
    memcpy(t->cdy, dy + PLANES, sizeof(t->cdy));
    t->flat = FLAT_NO;
    t->soft = 0;
    t->ybottom = v[2]->y;
    if (p->textured && p->smooth_tex && p->cycles == 1 && !p->fog && !p->dither && a->q == b->q && b->q == c->q) {
        const float *shade = !memcmp(a->c, b->c, sizeof(a->c)) && !memcmp(b->c, c->c, sizeof(a->c)) ? a->c : NULL;
        int alpha = p->blend || p->edge;
        t->flat_factor[3] = 255;
        if (times_constant(p->color[0], 0, p, shade, t->flat_factor) && (!alpha || times_constant(p->alpha[0], 1, p, shade, t->flat_factor)))
            t->flat = p->blend ? p->edge ? FLAT_NO : FLAT_BLEND : p->edge ? FLAT_EDGE : FLAT_SOLID;
        /* (a texel is six pixels at least) */
        t->soft = t->flat == FLAT_BLEND && !p->z_write && a->z == b->z && b->z == c->z
                  && fmaxf(fabsf(dx[S]) + fabsf(dy[S]), fabsf(dx[T]) + fabsf(dy[T])) / a->q < 256 / 6.0f;
        if (fabsf(dx[T]) / a->q * (right - left) >= 2)  /* (turned: its lines are not the screen's) */
            t->flat = FLAT_NO;
    }
    t->even = 1;
    for (int i = 0; i < 4; i++) {
        t->even &= fabsf(a->c[i] - b->c[i]) < 0.02f && fabsf(a->c[i] - c->c[i]) < 0.02f;
        t->even_shade[i] = (uint8_t)(a->c[i] < 0 ? 0 : a->c[i] > 255 ? 255 : a->c[i] + 0.5f);
    }
    t->solid = (uint8_t)is_solid(p);
    t->how = (uint8_t)choose(p);
    t->kind_of = t->how == HOW_BOTH || t->how == HOW_BOTH_FOG ? RDP_BOTH : t->how == HOW_SHADE || t->how == HOW_SHADE_FOG ? RDP_SHADED
               : t->how == HOW_TEXTURE ? RDP_TEXTURED : RDP_MIXED;
    const float q = fmaxf(a->q, fmaxf(b->q, c->q));
    t->bias = p->decal ? (2 + ABOVE_IT * R.unit * q) * (fabsf(dx[Z]) + fabsf(dy[Z])) + 4e-6f + R.depth * q * q * ABOVE_IT : 0;
    t->has_rim = 0;
    if (with_rim)
        add_rim(t, p, v);
    if (y0 < y1 || t->has_rim)
        add();
}

void rdp_draw(void)
{
    R.frame++;
    atomic_store(&R.next, 0);
    pthread_mutex_lock(&R.lock);
    R.round++;
    R.busy = R.threads - 1;
    pthread_cond_broadcast(&R.go);
    pthread_mutex_unlock(&R.lock);
    work(&R.own[0]);
    double t0 = pi_now();
    pthread_mutex_lock(&R.lock);
    while (R.busy > 0)
        pthread_cond_wait(&R.done, &R.lock);
    pthread_mutex_unlock(&R.lock);
    R.waiting = pi_now() - t0;
}

void rdp_get_stats(rdp_stats *s)
{
    memset(s, 0, sizeof(*s));
    s->triangles = R.n;
    s->paints = R.npaints;
    s->threads = R.threads;
    s->waiting = R.waiting;
    for (int i = 0; i < R.threads; i++) {
        for (int k = 0; k < RDP_KINDS; k++)
            s->of_kind[k] += (double)R.own[i].pixels[k] / R.w / R.h;
        s->copying += R.own[i].copying / R.threads;
        s->piled += (double)R.own[i].piled / R.w / R.h;
        s->tried += (double)R.own[i].tried / R.w / R.h;
    }
    for (int k = 0; k < RDP_KINDS; k++)
        s->overdraw += s->of_kind[k];
}
