/*
 * test_sound.c - src/sound.c without a sound card: minutes of a steady note go in, and each sample
 * that comes out has to be what it should. "make test".
 *
 * The right channel is a little below 0 for a reason: as a part of a float, such samples are "not a
 * number", which is what made the rate conversion's old mistake (reading past its table) a click.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "audio.h"
#include "pi.h"

static ra_source_fn fill;
int ra_init(void) { return 0; }
void ra_shutdown(void) {}
void ra_set_source(ra_source_fn f) { fill = f; }
int pi_setting(const char *name, int otherwise) { (void)name; return otherwise; }

int main(void)
{
    enum { PIECE = 560, OUT = 441 };
    static int16_t in[2 * PIECE];
    static int32_t out[2 * OUT];
    const double hz = 440, loud = 20000;
    long t = 0, n = 0, wrong = 0;
    double a = 0, b = 0, c = 0, worst = 0;
    int empty, over, lowest;

    pi_sound_rate(32000);
    pi_sound_start();
    for (int k = 0; k < 30000; k++) {
        while (pi_sound_waiting() < 2000) {
            for (int i = 0; i < PIECE; i++, t++) {
                in[2 * i] = (int16_t)lrint(loud * sin(2 * M_PI * hz * (double)t / 32000));
                in[2 * i + 1] = -5;
            }
            pi_sound_put(in, PIECE);
        }
        memset(out, 0, sizeof(out));
        fill(out, OUT);
        /* a sine is known from two samples: each is what the two before it say */
        c = 2 * cos(2 * M_PI * hz / RA_OUT_RATE);
        for (int i = 0; i < OUT; i++, n++) {
            double now = out[2 * i], off = fabs(now - (c * b - a));
            if (n > 2) {
                worst = off > worst ? off : worst;
                wrong += off > 12 || out[2 * i + 1] > -4 || out[2 * i + 1] < -6;
            }
            a = b;
            b = now;
        }
    }
    pi_sound_health(&empty, &over, &lowest);
    printf("sound: %ld samples (%.1f minutes), %ld wrong, at most %.1f off; ran empty %d times, over %d times\n", n,
           (double)n / RA_OUT_RATE / 60, wrong, worst, empty, over);
    return wrong || empty || over;
}
