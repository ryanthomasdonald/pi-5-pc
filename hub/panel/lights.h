/* lights.h - the case's coloured lights (WS2812, the kernel's ws2812-pio driver): four, and as
 * many more as are connected to its RGB OUT. */
#ifndef LIGHTS_H
#define LIGHTS_H

#include <stdint.h>

#define LIGHTS_CASE 4
#define LIGHTS_MOST 64          /* config.txt: num_leds */

typedef struct { float r, g, b; } colour; /* 0..1; more: brighter than the setting, up to full */

typedef enum { L_GAME, L_STILL, L_BREATHE, L_FLOW, L_RAINBOW, L_TEMPERATURE } light_style;
typedef enum { L_GAMES_STILL, L_GAMES_MOVING, L_GAMES_OFF } light_games;

typedef struct {
    /* settings */
    float strength;             /* 0..1, for all of them */
    int n;
    light_style style;
    light_games games;
    float speed;                /* 0.1..2 */
    int flash;                  /* when the player is hurt */
    colour own[LIGHTS_CASE];    /* each one's colour (more lights: these four again) */
    int trying;                 /* somebody mixes a colour right now: they all show it */
    /* now */
    int fd;                     /* -1: none */
    float phase;                /* of the effects: it stands still while they do */
    colour now[LIGHTS_MOST], to[LIGHTS_MOST];
    uint8_t sent[LIGHTS_MOST * 4];
    int known;                  /* `sent` is right */
} lights;

void lights_open(lights *l, const char *path);
void lights_settings(lights *l);        /* reads them (settings.h) */

typedef enum { L_IN_MENU, L_IN_GAME, L_DARK, L_DEAD } light_when;
/* What they should show: `theme` is the game's colour, `warm` the processor's temperature. dt: seconds
 * since the last time. */
void lights_set(lights *l, light_when when, colour theme, float warm, float dt);
/* All of them this colour at once; from there they fade back. */
void lights_flash(lights *l, colour c);
/* dt seconds further on the way there. 1: not there yet, or an effect goes on. */
int lights_step(lights *l, float dt);

/* "ff6a00" */
colour light_colour(const char *hex, colour otherwise);
/* 40 degrees C and less: blue; 75 and more: red. */
colour light_warmth(float t);

#endif
