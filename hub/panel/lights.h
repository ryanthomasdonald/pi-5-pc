/* lights.h - the case's four coloured lights (WS2812, the kernel's ws2812-pio driver). */
#ifndef LIGHTS_H
#define LIGHTS_H

#include <stdint.h>

#define LIGHTS 4

typedef struct { float r, g, b; } colour; /* 0..1 */

typedef struct {
    int fd;                     /* -1: none */
    float strength;             /* 0..1, for all of them */
    colour now[LIGHTS], to[LIGHTS];
    uint8_t sent[LIGHTS * 4];
    int known;                  /* `sent` is right */
} lights;

void lights_open(lights *l, const char *path, int percent);
/* Fade to this colour; breathe: brighter and darker around it, a wave along the lights. */
void lights_set(lights *l, colour c, float breathe, double t);
/* dt seconds further on the way there. 1: not there yet. */
int lights_step(lights *l, float dt);

#endif
