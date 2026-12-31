/* pointer.c - see pointer.h. */
#include "pointer.h"
#include "screen.h"
#include "settings.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>

#define ARROW_W 12
#define ARROW_H 19
#define WAKES 3.0f              /* a touch of the desk isn't a move yet */
#define SPOTS 96

static const char ARROW[ARROW_H][ARROW_W + 1] = {
    "X           ",
    "XX          ",
    "X.X         ",
    "X..X        ",
    "X...X       ",
    "X....X      ",
    "X.....X     ",
    "X......X    ",
    "X.......X   ",
    "X........X  ",
    "X.........X ",
    "X......XXXXX",
    "X...X..X    ",
    "X..XX..X    ",
    "X.X  X..X   ",
    "XX   X..X   ",
    "X     X..X  ",
    "      X..X  ",
    "       XX   ",
};

static struct {
    float x, y;                 /* the tip */
    float speed;                /* of the picture's dots, for one step of the mouse */
    float slept;                /* what it moved while hidden */
    int on, left;
    int held, wheel;
    double next;                /* held: when it counts again */
    /* drawn */
    int drawn, dx, dy;
    float bright;
    uint32_t under[ARROW_H][ARROW_W];
    int changed;
} P;

static struct { int x, y, w, h, id, part; } S[SPOTS];
static int nspots;

static const char *file(void)
{
    const char *e = getenv("HUB_POINTER");
    return e && *e ? e : "/run/hub/pointer";
}

void pointer_settings(void)
{
    int percent = setting_int("HUB_MOUSE_SPEED", 100);
    percent = percent < 10 ? 10 : percent > 400 ? 400 : percent;
    /* at 100% one step is a dot of a screen with 1920, whatever this one has */
    P.speed = (float)W / 1920 * (float)percent / 100;
    P.left = setting_int("HUB_MOUSE_LEFT", 0);
}

void pointer_open(void)
{
    float x = 0.5f, y = 0.5f;
    int on = 0;
    FILE *f = fopen(file(), "r");
    if (f) {
        if (fscanf(f, "%f %f %d", &x, &y, &on) != 3 || !(x >= 0 && x <= 1 && y >= 0 && y <= 1))
            x = y = 0.5f, on = 0;
        fclose(f);
    }
    P.x = x * (float)(W - 1);
    P.y = y * (float)(H - 1);
    P.on = on;
    P.drawn = P.held = 0;
    pointer_settings();
}

void pointer_close(void)
{
    FILE *f = fopen(file(), "w");
    if (!f)
        return;
    fprintf(f, "%f %f %d\n", P.x / (float)(W - 1), P.y / (float)(H - 1), P.on);
    fclose(f);
}

void pointer_hide(void)
{
    P.changed |= P.on;
    P.on = P.held = 0;
    P.slept = 0;
}

static float within(float v, int n) { return v < 0 ? 0 : v > (float)(n - 1) ? (float)(n - 1) : v; }

pointer_what pointer_event(const ri_event *ev)
{
    switch (ev->type) {
    case RI_KEY_DOWN:
        pointer_hide();
        return P_NOTHING;
    case RI_MOUSE_MOTION:
        if (!P.on) {
            P.slept += (float)(abs(ev->dx) + abs(ev->dy));
            if (P.slept < WAKES)
                return P_NOTHING;
            P.on = 1;
        }
        P.x = within(P.x + (float)ev->dx * P.speed, W);
        P.y = within(P.y + (float)ev->dy * P.speed, H);
        P.changed = 1;
        return P_MOVED;
    case RI_MOUSE_WHEEL:
        P.wheel = ev->value;
        return ev->value ? P_WHEEL : P_NOTHING;
    case RI_MOUSE_BUTTON: {
        int main = P.left ? BTN_RIGHT : BTN_LEFT, other = P.left ? BTN_LEFT : BTN_RIGHT;
        if (ev->code == main) {
            P.held = ev->value != 0;
            P.next = now() + 0.4;
            return ev->value ? P_PRESSED : P_NOTHING;
        }
        return ev->value && (ev->code == other || ev->code == BTN_SIDE || ev->code == BTN_BACK) ? P_BACK : P_NOTHING;
    }
    default:
        return P_NOTHING;
    }
}

int pointer_wheel(void) { return P.wheel; }
int pointer_on(void) { return P.on; }
int pointer_x(void) { return (int)P.x; }
int pointer_y(void) { return (int)P.y; }
int pointer_held(void) { return P.held; }
int pointer_again(void)
{
    if (!P.held || !P.on || now() < P.next)
        return 0;
    P.next = now() + 0.04;
    return 1;
}

void spots_clear(void) { nspots = 0; }
void spot(int x, int y, int w, int h, int id, int part)
{
    if (nspots == SPOTS)
        return;
    S[nspots].x = x, S[nspots].y = y, S[nspots].w = w, S[nspots].h = h;
    S[nspots].id = id, S[nspots++].part = part;
}
int pointer_spot(int *part)
{
    int x = pointer_x(), y = pointer_y();
    for (int i = nspots - 1; P.on && i >= 0; i--)
        if (x >= S[i].x && x < S[i].x + S[i].w && y >= S[i].y && y < S[i].y + S[i].h) {
            *part = S[i].part;
            return S[i].id;
        }
    *part = 0;
    return -1;
}

void pointer_draw(float bright)
{
    static const rgb black = { 0, 0, 0 };
    P.changed = 0;
    P.bright = bright;
    P.drawn = P.on;
    if (!P.on)
        return;
    P.dx = pointer_x();
    P.dy = pointer_y();
    for (int j = 0; j < ARROW_H && P.dy + j < H; j++)
        for (int i = 0; i < ARROW_W && P.dx + i < W; i++) {
            P.under[j][i] = fb[(P.dy + j) * W + P.dx + i];
            if (ARROW[j][i] != ' ')
                blend(P.dx + i, P.dy + j, ARROW[j][i] == 'X' ? black : WHITE, bright);
        }
}

int pointer_moved(void) { return P.changed; }

void pointer_redraw(void)
{
    for (int j = 0; P.drawn && j < ARROW_H && P.dy + j < H; j++)
        for (int i = 0; i < ARROW_W && P.dx + i < W; i++)
            fb[(P.dy + j) * W + P.dx + i] = P.under[j][i];
    pointer_draw(P.bright);
}
