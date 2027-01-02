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
#elif defined(__SSSE3__)
#include <tmmintrin.h>
INLINE v8s mulr(v8s a, v8s b) { return (v8s)_mm_mulhrs_epi16((__m128i)a, (__m128i)b); }
INLINE v16b narrow(v8s a, v8s b) { return (v16b)_mm_packus_epi16((__m128i)a, (__m128i)b); }
INLINE v8s halve(v4i a, v4i b) { return (v8s)_mm_packs_epi32((__m128i)a, (__m128i)b); }
INLINE v4i toint(v4f a) { return (v4i)_mm_cvttps_epi32((__m128)a); }
INLINE int any(v4i m) { return _mm_movemask_ps((__m128)m) != 0; }
INLINE int all(v4i m) { return _mm_movemask_ps((__m128)m) == 15; }
INLINE v4f least(v4f a, v4f b) { return (v4f)_mm_min_ps((__m128)a, (__m128)b); }
INLINE v4f most(v4f a, v4f b) { return (v4f)_mm_max_ps((__m128)a, (__m128)b); }
#else
#error "rdp.c needs NEON or SSSE3"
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
    uint8_t solid, how, kind_of;
    uint8_t even, even_shade[4];        /* the same shade at all corners */
} prim;

#define MAX_THREADS 8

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
        long pixels[RDP_KINDS], tried;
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

INLINE v8s widen64(uint64_t x)
{
#if defined(__aarch64__)
    return (v8s)vmovl_u8(vcreate_u8(x));
#else
    return (v8s)_mm_unpacklo_epi8(_mm_cvtsi64_si128((long long)x), _mm_setzero_si128());
#endif
}

INLINE uint64_t load64(const uint32_t *p)
{
    uint64_t x;
    memcpy(&x, p, 8);
    return x;
}

INLINE quad sample(const rdp_paint *p, v4f s, v4f t, v4i last_s, v4i last_t, v4i mask_s, v4i mask_t, int smooth)
{
    quad out;
    /* texels, with 8 bits behind the point. (Without smoothing: the one it is in.) */
    v4i u = toint(s), v = toint(t);
    v4i over;

    /* (limits first: what repeats has none, 1 << 30) */
    over = u > last_s;
    u = (u & ~over) | (last_s & over);
    u &= ~((u < 0) & (last_s < (1 << 29)));
    over = v > last_t;
    v = (v & ~over) | (last_t & over);
    v &= ~((v < 0) & (last_t < (1 << 29)));

    const int pitch = p->tex.pitch;
    v4i at = ((v >> 8) & mask_t) * pitch + ((u >> 8) & mask_s);
    const uint32_t *texels = p->tex.texels;
    if (!smooth) {
        v4u four = { texels[at[0]], texels[at[1]], texels[at[2]], texels[at[3]] };
        out.lo = low((v16b)four);
        out.hi = high((v16b)four);
        return out;
    }
    v4i fu = u & 255, fv = v & 255;
    v8u r[4];
    for (int i = 0; i < 4; i++) {
        const uint32_t *x = texels + at[i];
        v8u a = (v8u)widen64(load64(x)), b = (v8u)widen64(load64(x + pitch));
        uint16_t f = (uint16_t)fv[i];
        r[i] = (a * (uint16_t)(256 - f) + b * f) >> 8;
    }
    const v8u firsts = { 0, 1, 2, 3, 8, 9, 10, 11 }, seconds = { 4, 5, 6, 7, 12, 13, 14, 15 };
    v8u f16 = (v8u)halve(fu, fu);
    v8u flo = __builtin_shuffle(f16, (v8u){ 0, 0, 0, 0, 1, 1, 1, 1 });
    v8u fhi = __builtin_shuffle(f16, (v8u){ 2, 2, 2, 2, 3, 3, 3, 3 });
    out.lo = (v8s)((__builtin_shuffle(r[0], r[1], firsts) * (256 - flo) + __builtin_shuffle(r[0], r[1], seconds) * flo) >> 8);
    out.hi = (v8s)((__builtin_shuffle(r[2], r[3], firsts) * (256 - fhi) + __builtin_shuffle(r[2], r[3], seconds) * fhi) >> 8);
    return out;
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

    const int z_test = depth && p->z_test, z_write = depth && p->z_write;
    const v4f bias = all4f(t->bias);
    const int kill = simple == ANY && (p->edge || p->dither);
    const int need_alpha = simple == ANY && (p->blend || kill);

    const int big = 1 << 30;
    const int ls = p->clamp_s >= 0 ? (int)(p->clamp_s * 256) : big, lt = p->clamp_t >= 0 ? (int)(p->clamp_t * 256) : big;
    const v4i last_s = { ls, ls, ls, ls }, last_t = { lt, lt, lt, lt };
    const int ms = p->tex.repeat_s ? p->tex.w - 1 : -1, mt = p->tex.repeat_t ? p->tex.h - 1 : -1;
    const v4i mask_s = { ms, ms, ms, ms }, mask_t = { mt, mt, mt, mt };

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
    if (shaded && even) {
        uint8_t same[4];
        for (int i = 0; i < 4; i++)
            same[i] = t->even_shade[i];
        in[IN_SHADE] = constant(same);
    }
    const v8s same_factor = shaded && even ? factor(in[IN_SHADE].lo) : zero.lo;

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
        quad out;
        if (textured)
            in[IN_TEXEL] = sample(p, val[S] * w, val[T] * w, last_s, last_t, mask_s, mask_t, smooth);
        if (shaded && !even) {
            /* (a little may be left over at the edges) */
            v4f k0 = c * w[0], k1 = (c + cdx) * w[1], k2 = (c + cdx * 2) * w[2], k3 = (c + cdx * 3) * w[3];
            in[IN_SHADE].lo = clamp255(halve(toint(k0 + 0.5f), toint(k1 + 0.5f)));
            in[IN_SHADE].hi = clamp255(halve(toint(k2 + 0.5f), toint(k3 + 0.5f)));
        }

        if (simple) {
            /* the color alone counts: shade, texel, or both multiplied */
            if (textured && shaded && simple != CUT_TEXEL) {
                out.lo = mulr(in[IN_TEXEL].lo, even ? same_factor : factor(in[IN_SHADE].lo));
                out.hi = mulr(in[IN_TEXEL].hi, even ? same_factor : factor(in[IN_SHADE].hi));
            } else
                out = textured ? in[IN_TEXEL] : in[IN_SHADE];
            if (simple == CUT_OUT || simple == CUT_TEXEL) {
                mask &= (v4i)((v4u)narrow(out.lo, out.hi) >> 24) >= EDGE;
                if (!any(mask))
                    goto next;
            }
        } else {
            if (textured)
                in[IN_TEXEL_A] = alphas(in[IN_TEXEL]);
            if (shaded)
                in[IN_SHADE_A] = alphas(in[IN_SHADE]);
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
        }

        quad a = zero;
        if (need_alpha || simple == SEEN_THROUGH)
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

        v4u there;
        memcpy(&there, cb + x, 16);
        if (simple == SEEN_THROUGH || (simple == ANY && p->blend)) {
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
            for (int y = y0; y < y1; y++)
                if (span(t, p, y, &x0, &x1)) {
                    o->tried += x1 - x0;
                    cover(t, p, y, x0, x1, o->depth + (y - top) * pitch, o->who + (y - top) * pitch, (uint16_t)(k + 1));
                    o->solid_x0 = x0 < o->solid_x0 ? x0 : o->solid_x0;
                    o->solid_x1 = x1 > o->solid_x1 ? x1 : o->solid_x1;
                }
            o->solid_y0 = y0 < o->solid_y0 ? y0 : o->solid_y0;
            o->solid_y1 = y1 > o->solid_y1 ? y1 : o->solid_y1;
            continue;
        }
        paint_solid(o, s, top, pitch);
        for (int y = y0; y < y1; y++)
            if (span(t, p, y, &x0, &x1)) {
                uint32_t *cb = o->color + (y - top) * pitch;
                float *zb = o->depth + (y - top) * pitch;
                o->pixels[t->kind_of] += x1 - x0;
                if (!t->flat || !flat_line(t, p, y, x0, x1, cb, zb))
                    lines[t->how * 2 + t->even](t, p, y, x0, x1, cb, zb, R.frame);
            }
    }
    paint_solid(o, s, top, pitch);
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
    o->tried = 0;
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
    for (int i = t->y0 / RDP_STRIP; i <= (t->y1 - 1) / RDP_STRIP; i++) {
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
    if (y0 >= y1)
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
    /* (what lies on a surface is a little nearer, or the two would flicker) */
    t->flat = FLAT_NO;
    if (p->textured && p->smooth_tex && p->cycles == 1 && !p->fog && !p->dither && a->q == b->q && b->q == c->q
        && fabsf(dx[T]) / a->q * (right - left) < 2) {
        const float *shade = !memcmp(a->c, b->c, sizeof(a->c)) && !memcmp(b->c, c->c, sizeof(a->c)) ? a->c : NULL;
        int alpha = p->blend || p->edge;
        t->flat_factor[3] = 255;
        if (times_constant(p->color[0], 0, p, shade, t->flat_factor) && (!alpha || times_constant(p->alpha[0], 1, p, shade, t->flat_factor)))
            t->flat = p->blend ? p->edge ? FLAT_NO : FLAT_BLEND : p->edge ? FLAT_EDGE : FLAT_SOLID;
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
    t->bias = p->decal ? 2 * (fabsf(dx[Z]) + fabsf(dy[Z])) + 4e-6f : 0;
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
        s->tried += (double)R.own[i].tried / R.w / R.h;
    }
    for (int k = 0; k < RDP_KINDS; k++)
        s->overdraw += s->of_kind[k];
}
