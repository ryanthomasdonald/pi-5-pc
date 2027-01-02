/*
 * sound.c - what the game's synthesizer made, to the sound card (src/platform's audio.h).
 *
 * The game fills a ring, the sound card's own thread empties it: from the game's rate (32000 Hz)
 * to the card's 44100 with a windowed sinc of 32 samples, so nothing above the game's own
 * range gets in. There are no locks: one writes, one reads.
 *
 * Where between two samples an output sample lies is counted in whole numbers: 44100 to 32000 is 441 to 320, so
 * there are 441 places, each with a filter of its own, and no rounding. (It was a fraction once. That
 * was 1 - 0.0000000000001 at times, which is 1 as a float, and one past the end of the table: a click
 * every 441 samples, a hum of 100 Hz that came and went.)
 */
#include <math.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio.h"
#include "pi.h"

#define RING 8192               /* frames: a quarter of a second */
#define TAPS 32
#define PLACES 1024             /* at most */
/* (smoothing can go above the highest sample, and that must not be cut off) */
#define LEVEL 0.95

static int16_t ring[RING][2];
static _Atomic uint32_t put, got;       /* frames so far */
static float kernel[PLACES][TAPS];
static int places = 441, step = 320;    /* one sample further out is step / places of one in */
static int running, primed;
static _Atomic int dry, full, least = RING;     /* how often it ran empty, or over; the least in it */

static void make_kernel(void)
{
    const double cut = 0.94;            /* of the game's half rate */
    for (int p = 0; p < places; p++) {
        double sum = 0;
        for (int i = 0; i < TAPS; i++) {
            double x = i - (TAPS / 2 - 1) - (double)p / places, w = x / (TAPS / 2);
            double s = fabs(x) < 1e-9 ? cut : sin(M_PI * cut * x) / (M_PI * x);
            double window = fabs(w) >= 1 ? 0 : 0.42 + 0.5 * cos(M_PI * w) + 0.08 * cos(2 * M_PI * w);
            kernel[p][i] = (float)(s * window);
            sum += s * window;
        }
        for (int i = 0; i < TAPS; i++)
            kernel[p][i] *= (float)(LEVEL / sum);
    }
}

/* On the sound card's thread. */
static void fill(int32_t *acc, int frames)
{
    static int at;                      /* between two samples of the game: 0 to places - 1 */
    uint32_t r = atomic_load_explicit(&got, memory_order_relaxed);
    uint32_t have = atomic_load_explicit(&put, memory_order_acquire) - r;

    /* (after running dry: a little in hand first, or it would crackle on) */
    if (!primed && have < 1024)
        return;
    primed = 1;
    if ((int)have < atomic_load_explicit(&least, memory_order_relaxed))
        atomic_store_explicit(&least, (int)have, memory_order_relaxed);
    for (int f = 0; f < frames; f++) {
        if (have < TAPS) {
            primed = 0;
            atomic_fetch_add(&dry, 1);
            break;
        }
        const float *k = kernel[at];
        float left = 0, right = 0;
        for (int i = 0; i < TAPS; i++) {
            const int16_t *s = ring[(r + (uint32_t)i) % RING];
            left += k[i] * s[0];
            right += k[i] * s[1];
        }
        acc[2 * f] += (int32_t)lrintf(left);
        acc[2 * f + 1] += (int32_t)lrintf(right);
        at += step;
        while (at >= places) {
            at -= places;
            r++;
            have--;
        }
    }
    atomic_store_explicit(&got, r, memory_order_release);
}

/* (the game only ever asks for 32000; before the sound starts) */
void pi_sound_rate(int hz)
{
    int a = hz, b = RA_OUT_RATE;
    if (running || hz <= 0)
        return;
    while (b) {
        int t = a % b;
        a = b;
        b = t;
    }
    if (RA_OUT_RATE / a <= PLACES) {
        places = RA_OUT_RATE / a;
        step = hz / a;
    } else
        fprintf(stderr, "sound: %d Hz can't be played exactly\n", hz);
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
    if ((uint32_t)frames > room) {      /* (the card has stopped: nothing to wait for) */
        frames = (int)room;
        atomic_fetch_add(&full, 1);
    }
    for (int i = 0; i < frames; i++)
        memcpy(ring[(w + (uint32_t)i) % RING], lr + 2 * i, 4);
    atomic_store_explicit(&put, w + (uint32_t)frames, memory_order_release);
}

int pi_sound_waiting(void)
{
    return running ? (int)(atomic_load(&put) - atomic_load(&got)) : -1;
}

void pi_sound_health(int *empty, int *over, int *lowest)
{
    *empty = atomic_load(&dry);
    *over = atomic_load(&full);
    *lowest = atomic_load(&least);
}
