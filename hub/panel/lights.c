/* lights.c - see lights.h. The driver takes red, green, blue and an unused byte for each
 * light, all in one write, and does the curve from numbers to brightness itself. */
#include "lights.h"

#include <fcntl.h>
#include <math.h>
#include <string.h>
#include <unistd.h>

#define FADE_S 0.6f

void lights_open(lights *l, const char *path, int percent)
{
    memset(l, 0, sizeof(*l));
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    l->strength = percent / 100.0f;
    l->fd = open(path, O_WRONLY | O_CLOEXEC);
}

void lights_set(lights *l, colour c, float breathe, double t)
{
    for (int i = 0; i < LIGHTS; i++) {
        float k = 1 - breathe * (0.5f + 0.5f * (float)sin(t * 1.6 - i * 0.7));
        l->to[i] = (colour){ c.r * k, c.g * k, c.b * k };
    }
}

void lights_flash(lights *l, colour c)
{
    for (int i = 0; i < LIGHTS; i++)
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
    uint8_t out[LIGHTS * 4] = { 0 };
    if (l->fd < 0)
        return 0;
    for (int i = 0; i < LIGHTS; i++) {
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
