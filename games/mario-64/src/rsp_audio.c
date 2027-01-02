/*
 * rsp_audio.c - the N64's audio microcode, in C.
 *
 * The game's synthesizer writes a list of commands for each 1/60 s of sound: decode these
 * notes, bring them to their pitch, mix them left and right. On the N64 the signal processor
 * (RSP) works through that list, in its 4 KB of memory; here this does. Each command does
 * what the decompiled microcode does (rsp/audio.s), down to the rounding; only the notes' common volume is
 * a little lower (A_SETVOL).
 *
 * Samples are in this processor's own byte order everywhere; ADPCM is bytes anyway.
 */
#include <stdint.h>
#include <string.h>
#include <ultra64.h>
#include "pi.h"

static const int16_t resample_table[64 * 4] = {
#include "resample_table.inc.c"     /* taken from rsp/audio.s by the Makefile */
};

static struct {
    union {
        uint8_t b[0x1000 + 0x200];      /* (commands round up: room behind) */
        int16_t s[(0x1000 + 0x200) / 2];
    } mem __attribute__((aligned(16)));
    int16_t book[16 * 2][8];            /* ADPCM: two rows for each predictor */
    int in, out, count;
    int dry_right, wet_left, wet_right;
    int16_t vol[2], target[2], dry_gain, wet_gain;
    int32_t rate[2];
    const int16_t *loop;
} A;

static inline int16_t sat(int32_t x)
{
    return x > 32767 ? 32767 : x < -32768 ? -32768 : (int16_t)x;
}

/* the processor's "vmulf": a fraction of 1.15 bits, rounded */
static inline int32_t mulf(int32_t a, int32_t b)
{
    return (a * b + 0x4000) >> 15;
}

static inline int16_t *at(int addr)
{
    return &A.mem.s[(addr & 0xfff) / 2];
}

static void adpcm(int flags, int16_t *state)
{
    const uint8_t *in = &A.mem.b[A.in & 0xfff];
    int16_t *out = at(A.out);

    if (flags & A_INIT)
        memset(out, 0, 32);
    else
        memcpy(out, flags & A_LOOP ? A.loop : state, 32);
    out += 16;
    for (int n = A.count; n > 0; n -= 32) {
        int shift = in[0] >> 4;
        const int16_t *b0 = A.book[(in[0] & 15) * 2], *b1 = b0 + 8;
        in++;
        for (int half = 0; half < 2; half++, out += 8) {
            int32_t x[8], before = out[-2], last = out[-1];
            for (int i = 0; i < 8; i++) {
                int nibble = i & 1 ? in[i / 2] & 15 : in[i / 2] >> 4;
                x[i] = (int16_t)(nibble << 12) >> (shift < 12 ? 12 - shift : 0);
            }
            in += 4;
            for (int i = 0; i < 8; i++) {
                int64_t acc = (int64_t)b0[i] * before + (int64_t)b1[i] * last + ((int64_t)x[i] << 11);
                for (int j = 0; j < i; j++)
                    acc += b1[i - 1 - j] * x[j];
                acc >>= 11;
                out[i] = acc > 32767 ? 32767 : acc < -32768 ? -32768 : (int16_t)acc;
            }
        }
    }
    memcpy(state, out - 16, 32);
}

static void resample(int flags, uint32_t pitch, int16_t *state)
{
    int16_t *const start = at(A.in), *in = start, *out = at(A.out);
    int16_t last[16] = { 0 };
    uint32_t frac;

    if (!(flags & A_INIT))
        memcpy(last, state, 32);
    if (flags & A_OUT) {                /* go on where the last block ended, in its samples */
        memcpy(in - 8, last + 8, 16);
        in -= last[5] / 2;
    }
    in -= 4;
    memcpy(in, last, 8);
    frac = (uint16_t)last[4];
    for (int n = (A.count + 15) & ~15; n > 0; n -= 2) {
        const int16_t *t = &resample_table[(frac >> 10) * 4];
        *out++ = sat(sat(mulf(in[0], t[0]) + mulf(in[1], t[1])) + sat(mulf(in[2], t[2]) + mulf(in[3], t[3])));
        frac += pitch << 1;
        in += frac >> 16;
        frac &= 0xffff;
    }
    state[4] = (int16_t)frac;
    memcpy(state, in, 8);
    in += 4;
    int over = (int)(in - start) & 7;
    state[5] = over ? (int16_t)((8 - over) * 2) : 0;
    memcpy(state + 8, in - over, 16);
}

/* One of the two sides: the volume of 8 samples at a time goes towards its target, each by
 * the rate (a factor, 16.16 bits). */
static inline void ramp(int32_t v[8], int32_t rate, int32_t target)
{
    for (int i = 0; i < 8; i++) {
        int32_t hi = v[i] >> 16;
        if (rate >> 16 > 0 ? hi > target : hi < target)
            v[i] = (int32_t)((uint32_t)target << 16 | (v[i] & 0xffff));
    }
}

static inline void louder(int32_t v[8], int32_t rate)
{
    for (int i = 0; i < 8; i++) {
        int64_t x = ((int64_t)v[i] * rate) >> 16;
        v[i] = x > INT32_MAX ? INT32_MAX : x < INT32_MIN ? INT32_MIN : (int32_t)x;
    }
}

static inline void mix8(int16_t *out, const int16_t *in, const int32_t v[8], int gain)
{
    for (int i = 0; i < 8; i++) {
        int32_t g = mulf(v[i] >> 16, gain);
        out[i] = sat((int32_t)(((int64_t)out[i] * 0x7fff + (int64_t)in[i] * g + 0x4000) >> 15));
    }
}

static void envmixer(int flags, int16_t *state)
{
    struct {
        int32_t v[2][8];
        int16_t target[2], dry, wet;
        int32_t rate[2];
    } e;
    _Static_assert(sizeof(e) == 80, "it has to fit into ENVMIX_STATE");

    if (flags & A_INIT) {
        for (int c = 0; c < 2; c++) {
            e.target[c] = A.target[c];
            e.rate[c] = A.rate[c];
            /* (the first 8 are on their way to one step further) */
            int64_t from = (int64_t)A.vol[c] << 16, step = A.vol[c] * (int64_t)A.rate[c] - from;
            for (int i = 0; i < 8; i++) {
                int64_t x = from + step * (i + 1) / 8;
                e.v[c][i] = x > INT32_MAX ? INT32_MAX : x < INT32_MIN ? INT32_MIN : (int32_t)x;
            }
        }
        e.dry = A.dry_gain;
        e.wet = A.wet_gain;
    } else
        memcpy(&e, state, sizeof(e));

    const int16_t *in = at(A.in);
    int16_t *dry[2] = { at(A.out), at(A.dry_right) }, *wet[2] = { at(A.wet_left), at(A.wet_right) };
    for (int n = A.count; n > 0; n -= 16, in += 8) {
        for (int c = 0; c < 2; c++) {
            ramp(e.v[c], e.rate[c], e.target[c]);
            mix8(dry[c], in, e.v[c], e.dry);
            dry[c] += 8;
            if (flags & A_AUX) {
                mix8(wet[c], in, e.v[c], e.wet);
                wet[c] += 8;
            }
            louder(e.v[c], e.rate[c]);
        }
    }
    memcpy(state, &e, sizeof(e));
}

static void mixer(int gain, const int16_t *in, int16_t *out)
{
    gain = (int16_t)gain;
    for (int n = (A.count + 31) & ~31; n > 0; n -= 2, in++, out++)
        *out = sat((int32_t)(((int64_t)*out * 0x7fff + (int64_t)*in * gain + 0x4000) >> 15));
}

void pi_audio_list(const void *list, size_t commands)
{
    const Acmd *c = list;

    for (; commands-- > 0; c++) {
        uint32_t w0 = (uint32_t)c->words.w0, w1 = (uint32_t)c->words.w1;
        void *ram = (void *)c->words.w1;
        int flags = w0 >> 16 & 0xff;

        switch (w0 >> 24) {
        case A_ADPCM:
            adpcm(flags, ram);
            break;
        case A_CLEARBUFF:
            memset(at(w0 & 0xffff), 0, (w1 + 15) & 0xfff0);
            break;
        case A_ENVMIXER:
            envmixer(flags, ram);
            break;
        case A_LOADBUFF:
            memcpy(at(A.in), ram, (A.count + 7) & ~7);
            break;
        case A_RESAMPLE:
            resample(flags, w0 & 0xffff, ram);
            break;
        case A_SAVEBUFF:
            memcpy(ram, at(A.out), (A.count + 7) & ~7);
            break;
        case A_SETBUFF:
            if (flags & A_AUX) {
                A.dry_right = w0 & 0xffff;
                A.wet_left = w1 >> 16;
                A.wet_right = w1 & 0xffff;
            } else {
                A.in = w0 & 0xffff;
                A.out = w1 >> 16;
                A.count = w1 & 0xffff;
            }
            break;
        case A_SETVOL: {
            int side = !(flags & A_LEFT);
            if (flags & A_AUX) {
                /* (the one thing that isn't as on the N64: all notes get a quarter less. Together they
                 * were up to 2 dB more than 16 bits can hold, in Bowser's levels: cut off, which crackles.) */
                A.dry_gain = (int16_t)((int16_t)w0 * 3 / 4);
                A.wet_gain = (int16_t)((int16_t)w1 * 3 / 4);
            } else if (flags & A_VOL)
                A.vol[side] = (int16_t)w0;
            else {
                A.target[side] = (int16_t)w0;
                A.rate[side] = (int32_t)w1;
            }
            break;
        }
        case A_DMEMMOVE:
            memmove(at(w1 >> 16), &A.mem.b[w0 & 0xfff], ((w1 & 0xffff) + 15) & ~15);
            break;
        case A_LOADADPCM:
            memcpy(A.book, ram, (w0 & 0xffff) < sizeof(A.book) ? w0 & 0xffff : sizeof(A.book));
            break;
        case A_MIXER:
            mixer(w0 & 0xffff, at(w1 >> 16), at(w1 & 0xffff));
            break;
        case A_INTERLEAVE: {
            const int16_t *l = at(w1 >> 16), *r = at(w1 & 0xffff);
            int16_t *out = at(A.out);
            for (int n = (A.count + 15) & ~15; n > 0; n -= 2) {
                *out++ = *l++;
                *out++ = *r++;
            }
            break;
        }
        case A_SETLOOP:
            A.loop = ram;
            break;
        default:        /* (A_SEGMENT: there are none here) */
            break;
        }
    }
}
