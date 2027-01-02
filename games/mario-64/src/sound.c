/*
 * sound.c - what the game's synthesizer made, to the sound card (src/platform's audio.h).
 *
 * The game fills a ring, the sound card's own thread empties it: from the game's rate (32000 Hz)
 * to the card's 44100 with a windowed sinc of 16 samples, so nothing above the game's own
 * range gets in. There are no locks: one writes, one reads.
 */
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "pi.h"

#define RING 8192               /* frames: a quarter of a second */
#define TAPS 16
#define PHASES 256

static int16_t ring[RING][2];
static _Atomic uint32_t put, got;       /* frames so far */
static float kernel[PHASES + 1][TAPS];
static double step = 32000.0 / RA_OUT_RATE;
static int running, primed;

static void make_kernel(void)
{
    const double cut = 0.92;            /* of the game's half rate */
    for (int p = 0; p <= PHASES; p++) {
        double sum = 0;
        for (int i = 0; i < TAPS; i++) {
            double x = i - (TAPS / 2 - 1) - (double)p / PHASES, w = x / (TAPS / 2);
            double s = fabs(x) < 1e-9 ? cut : sin(M_PI * cut * x) / (M_PI * x);
            double window = fabs(w) >= 1 ? 0 : 0.42 + 0.5 * cos(M_PI * w) + 0.08 * cos(2 * M_PI * w);
            kernel[p][i] = (float)(s * window);
            sum += s * window;
        }
        for (int i = 0; i < TAPS; i++)
            kernel[p][i] /= (float)sum;
    }
}

/* On the sound card's thread. */
static void fill(int32_t *acc, int frames)
{
    static double pos;                  /* between two samples of the game */
    uint32_t r = atomic_load_explicit(&got, memory_order_relaxed);
    uint32_t have = atomic_load_explicit(&put, memory_order_acquire) - r;

    /* (after running dry: a little in hand first, or it would crackle on) */
    if (!primed && have < 1024)
        return;
    primed = 1;
    for (int f = 0; f < frames; f++) {
        if (have < TAPS) {
            primed = 0;
            break;
        }
        float at = (float)pos * PHASES, l = 0, rr = 0;
        int p = (int)at;
        float t = at - (float)p;
        for (int i = 0; i < TAPS; i++) {
            float k = kernel[p][i] + (kernel[p + 1][i] - kernel[p][i]) * t;
            const int16_t *s = ring[(r + (uint32_t)i) % RING];
            l += k * s[0];
            rr += k * s[1];
        }
        acc[2 * f] += (int32_t)lrintf(l);
        acc[2 * f + 1] += (int32_t)lrintf(rr);
        pos += step;
        uint32_t n = (uint32_t)pos;
        pos -= n;
        r += n;
        have -= n;
    }
    atomic_store_explicit(&got, r, memory_order_release);
}

void pi_sound_rate(int hz)
{
    step = (double)hz / RA_OUT_RATE;
}

void pi_sound_start(void)
{
    make_kernel();
    running = pi_setting("RM64_AUDIO", 1) && ra_init() == 0;
    if (running)
        ra_set_source(fill);
}

void pi_sound_stop(void)
{
    if (running)
        ra_shutdown();
    running = 0;
}

void pi_sound_put(const int16_t *lr, int frames)
{
    uint32_t w = atomic_load_explicit(&put, memory_order_relaxed);
    uint32_t room = RING - TAPS - (w - atomic_load_explicit(&got, memory_order_acquire));

    static FILE *copy;                  /* for tests: RM64_SOUND_TO=file gets all of it, as it is */
    static int asked;
    if (!asked++ && getenv("RM64_SOUND_TO"))
        copy = fopen(getenv("RM64_SOUND_TO"), "wb");
    if (copy)
        fwrite(lr, 4, (size_t)frames, copy);

    if (!running)
        return;
    if ((uint32_t)frames > room)        /* (the card has stopped: nothing to wait for) */
        frames = (int)room;
    for (int i = 0; i < frames; i++)
        memcpy(ring[(w + (uint32_t)i) % RING], lr + 2 * i, 4);
    atomic_store_explicit(&put, w + (uint32_t)frames, memory_order_release);
}

int pi_sound_waiting(void)
{
    return running ? (int)(atomic_load(&put) - atomic_load(&got)) : -1;
}
