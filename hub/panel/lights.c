/* lights.c - see lights.h. The driver takes red, green, blue and an unused byte for each
 * light, all in one write, and does the curve from numbers to brightness itself. */
#include "lights.h"
#include "settings.h"

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define FADE_S 0.6f

void lights_open(lights *l, const char *path)
{
    memset(l, 0, sizeof(*l));
    l->fd = open(path, O_WRONLY | O_CLOEXEC);
    lights_settings(l);
}

static int one_of(const char *v, const char *const *names, int otherwise)
{
    for (int i = 0; names[i]; i++)
        if (!strcmp(v, names[i]))
            return i;
    return otherwise;
}

colour light_colour(const char *hex, colour otherwise)
{
    unsigned r, g, b;
    char more;
    return hex && strlen(hex) == 6 && sscanf(hex, "%2x%2x%2x%c", &r, &g, &b, &more) == 3
               ? (colour){ r / 255.0f, g / 255.0f, b / 255.0f } : otherwise;
}

void lights_settings(lights *l)
{
    static const char *const styles[] = { "game", "still", "breathe", "flow", "rainbow",
                                          "temperature", NULL };
    static const char *const games[] = { "still", "moving", "off", NULL };
    int percent = setting_int("HUB_LIGHTS", 40), n = setting_int("HUB_LIGHTS_COUNT", LIGHTS_CASE);
    int speed = setting_int("HUB_LIGHTS_SPEED", 50);
    colour all = light_colour(setting_colour(setting_of("HUB_LIGHTS_COLOR", NULL)), (colour){ 1, 0.42f, 0 });
    const char *trying = setting_of("HUB_LIGHTS_TRY", NULL);
    l->strength = (percent < 0 ? 0 : percent > 100 ? 100 : percent) / 100.0f;
    l->n = n < 1 ? 1 : n > LIGHTS_MOST ? LIGHTS_MOST : n;
    l->style = one_of(setting_of("HUB_LIGHTS_STYLE", ""), styles, L_GAME);
    l->games = one_of(setting_of("HUB_LIGHTS_GAMES", ""), games, L_GAMES_STILL);
    l->flash = setting_int("HUB_LIGHTS_FLASH", 1);
    l->speed = (speed < 5 ? 5 : speed > 100 ? 100 : speed) / 50.0f;
    for (int i = 0; i < LIGHTS_CASE; i++) {
        char name[24];
        snprintf(name, sizeof(name), "HUB_LIGHT_%d", i + 1);
        l->own[i] = light_colour(trying ? trying : setting_colour(setting_of(name, NULL)), all);
    }
    l->trying = trying != NULL;
    l->known = 0;
}

static colour hue(float h)
{
    h = (h - floorf(h)) * 3;
    float a = h < 1 ? h : h < 2 ? h - 1 : h - 2;
    return h < 1 ? (colour){ 1 - a, a, 0 } : h < 2 ? (colour){ 0, 1 - a, a } : (colour){ a, 0, 1 - a };
}

static colour mix(colour a, colour b, float t)
{
    return (colour){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

colour light_warmth(float t)
{
    static const struct { float t; colour c; } at[] = {
        { 40, { 0, 0.25f, 1 } }, { 50, { 0, 1, 0.35f } }, { 62, { 1, 0.7f, 0 } }, { 75, { 1, 0, 0 } } };
    if (t <= at[0].t)
        return at[0].c;
    for (int i = 1; i < 4; i++)
        if (t < at[i].t)
            return mix(at[i - 1].c, at[i].c, (t - at[i - 1].t) / (at[i].t - at[i - 1].t));
    return at[3].c;
}

void lights_set(lights *l, light_when when, colour theme, float warm, float dt)
{
    /* effects hold still in a game, if they are to: then nothing here changes, and nobody has
     * to wake up for it */
    int moves = when == L_IN_MENU || (when == L_IN_GAME && l->games == L_GAMES_MOVING);
    if (moves)
        l->phase = fmodf(l->phase + dt * l->speed, 1000);
    for (int i = 0; i < LIGHTS_MOST; i++) {
        colour c = l->own[i % LIGHTS_CASE];
        float breath = moves ? 1 - 0.6f * (0.5f + 0.5f * sinf(l->phase * 1.6f - (float)i * 0.7f)) : 1;
        float k = 1;
        switch (l->trying ? L_STILL : l->style) {
        case L_GAME: c = theme; k = breath; break;
        case L_STILL: break;
        case L_BREATHE: k = breath; break;
        case L_FLOW: {          /* a bright spot, once around in 2 s */
            float d = fabsf(fmodf(l->phase * 0.5f * (float)l->n - (float)i, (float)l->n));
            d = d > l->n / 2.0f ? (float)l->n - d : d;
            k = !moves ? 1 : d < 1.5f ? 1 - d * 0.6f : 0.1f;
            break;
        }
        case L_RAINBOW: c = hue(l->phase * 0.1f + (float)i / (float)(l->n > 4 ? l->n : 6)); break;
        case L_TEMPERATURE: c = light_warmth(warm < 0 ? 40 : warm); break;
        }
        if (when == L_DEAD)
            c = (colour){ 0.25f, 0, 0 }, k = 1;
        if (when == L_DARK || i >= l->n || (when != L_IN_MENU && l->games == L_GAMES_OFF))
            k = 0;
        l->to[i] = (colour){ c.r * k, c.g * k, c.b * k };
    }
}

void lights_flash(lights *l, colour c)
{
    for (int i = 0; l->flash && i < l->n; i++)
        l->now[i] = c;
}

static float towards(float a, float b, float d, int *moving)
{
    if (a == b)
        return b;
    *moving = 1;
    return a < b ? (a + d > b ? b : a + d) : (a - d < b ? b : a - d);
}

static uint8_t byte(float v) { return v >= 1 ? 255 : (uint8_t)(v * 255 + 0.5f); }

int lights_step(lights *l, float dt)
{
    int moving = 0;
    uint8_t out[sizeof(l->sent)] = { 0 };
    if (l->fd < 0)
        return 0;
    for (int i = 0; i < LIGHTS_MOST; i++) {
        colour *n = &l->now[i], *to = &l->to[i];
        n->r = towards(n->r, to->r, dt / FADE_S, &moving);
        n->g = towards(n->g, to->g, dt / FADE_S, &moving);
        n->b = towards(n->b, to->b, dt / FADE_S, &moving);
        out[i * 4] = byte(n->r * l->strength);
        out[i * 4 + 1] = byte(n->g * l->strength);
        out[i * 4 + 2] = byte(n->b * l->strength);
    }
    if (!l->known || memcmp(out, l->sent, sizeof(out))) {
        l->known = pwrite(l->fd, out, sizeof(out), 0) == (ssize_t)sizeof(out);
        memcpy(l->sent, out, sizeof(out));
    }
    return moving;
}
