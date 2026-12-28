/*
 * hub-menu - the hub's menu on the TV: pick a game. It writes the choice to a file and
 * ends, giving back the screen, the keyboard and its memory; hub-launch then starts the
 * game, and the menu again when the game is over.
 *
 * On Raspberry Half-Life's hardware layer (games/half-life/src/platform).
 *
 * Environment:
 *   HUB_DATA      the data drive (default /data)
 *   HUB_ART       the titles (default /usr/share/hub/menu)
 *   HUB_CHOICE    where to write the choice: doom, quake, half-life or off
 *                 (default /tmp/hub-choice)
 *   HUB_LAST      what was played last: the cursor starts there
 *   HUB_NOW       a file for the case's front (hub-panel): "menu" and what is lit
 *   HUB_REDRAW=1  draw every frame, changed or not (tests)
 * and the hardware layer's own (RHL_ROTATE, RHL_MODE...).
 * Exit status: 0 = something was chosen, 1 = not (no display, or told to stop).
 */
#define _GNU_SOURCE
#include "font.h"
#include "games.h"
#include "input.h"
#include "video.h"

#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define FADE_S 0.25     /* the whole picture, in and out */
#define MOVE_S 0.12     /* one title lighting up, the other going dark */
#define NOPE_S 0.6      /* the note under a title that can't be played, in red */
#define FOOT_H 44

typedef struct { float r, g, b; } rgb;

typedef struct {
    const char *id;
    rgb top, foot;      /* the title's colours when chosen */
    int w, h;
    uint8_t *cover;     /* how much of each pixel the lettering covers */
    game_note note;
    float lit;          /* 0..1 */
} item;

enum { OFF = NGAMES, NITEMS };

static item items[NITEMS] = {
    { .id = "doom", .top = { 255, 214, 96 }, .foot = { 196, 22, 8 } },
    { .id = "quake", .top = { 226, 178, 122 }, .foot = { 118, 62, 30 } },
    { .id = "half-life", .top = { 251, 126, 20 }, .foot = { 251, 126, 20 } },
    { .id = "off", .top = { 235, 235, 235 }, .foot = { 235, 235, 235 } },
};
static const rgb DARK = { 11, 12, 15 }, GREY = { 74, 77, 86 }, LIGHT = { 176, 180, 190 },
                 RED = { 255, 70, 50 };

static uint32_t *fb;
static int W, H;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static rgb mix(rgb a, rgb b, float t)
{
    return (rgb){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}

/* ---- the titles ---- */

static int load_title(item *it, const char *dir)
{
    char path[512];
    int max = 0;
    snprintf(path, sizeof(path), "%s/%s.pgm", dir, it->id);
    FILE *f = fopen(path, "rb");
    if (!f)
        return -1;
    if (fscanf(f, "P5 %d %d %d", &it->w, &it->h, &max) == 3 && fgetc(f) != EOF && max == 255 &&
        it->w > 0 && it->w <= 4096 && it->h > 0 && it->h <= 1024 &&
        (it->cover = malloc((size_t)it->w * it->h)) &&
        fread(it->cover, (size_t)it->w * it->h, 1, f) != 1) {
        free(it->cover);
        it->cover = NULL;
    }
    fclose(f);
    return it->cover ? 0 : -1;
}

/* ---- drawing ---- */

static void blend(int x, int y, rgb c, float a)
{
    if (x < 0 || y < 0 || x >= W || y >= H)
        return;
    uint32_t p = fb[y * W + x];
    float r = p >> 16 & 255, g = p >> 8 & 255, b = p & 255;
    fb[y * W + x] = 0xff000000u | (uint32_t)(r + (c.r - r) * a + 0.5f) << 16 |
                    (uint32_t)(g + (c.g - g) * a + 0.5f) << 8 | (uint32_t)(b + (c.b - b) * a + 0.5f);
}

static void text(int cx, int y, int sc, const char *s, rgb c, float a)
{
    int x = cx - font_width(s) * sc / 2;
    for (; *s; s++) {
        const uint8_t *g = font_glyph(*s);
        for (int j = 0; j < 5 * sc; j++)
            for (int i = 0; i < 5 * sc; i++)
                if (g[j / sc] & (0x80 >> (i / sc)))
                    blend(x + i, y + j, c, a);
        x += (font_glyph_width(*s) + 1) * sc;
    }
}

/* A soft light behind the chosen title. The steps between such dark shades would show as
 * bands: a pattern of dots hides them. */
static void glow(int cy, int half, rgb c, float a)
{
    static const uint8_t bayer[4][4] = {
        { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    for (int y = cy - half; y <= cy + half; y++) {
        if (y < 0 || y >= H)
            continue;
        float v = 1 - (float)abs(y - cy) / half;
        for (int x = 0; x < W; x++) {
            float u = 1 - (float)abs(2 * x - W) / W, k = a * 0.20f * v * v * u * (2 - u);
            float d = (bayer[y & 3][x & 3] + 0.5f) / 16;
            uint32_t p = fb[y * W + x];
            uint32_t r = (uint32_t)((p >> 16 & 255) + c.r * k + d);
            uint32_t g = (uint32_t)((p >> 8 & 255) + c.g * k + d);
            uint32_t b = (uint32_t)((p & 255) + c.b * k + d);
            fb[y * W + x] = 0xff000000u | r << 16 | g << 8 | b;
        }
    }
}

static void title(const item *it, int y0)
{
    int x0 = (W - it->w) / 2;
    if (!it->cover) {   /* (its art is missing: its name) */
        text(W / 2, y0 + (it->h - 30) / 2, 6, it->id, mix(GREY, it->top, it->lit), 1);
        return;
    }
    for (int y = 0; y < it->h; y++) {
        rgb c = mix(GREY, mix(it->top, it->foot, (float)y / it->h), it->lit);
        for (int x = 0; x < it->w; x++)
            if (it->cover[y * it->w + x])
                blend(x0 + x, y0 + y, c, it->cover[y * it->w + x] / 255.0f);
    }
}

static void draw(int chosen, float nope, float fade)
{
    uint32_t dark = 0xff000000u | (uint32_t)DARK.r << 16 | (uint32_t)DARK.g << 8 | (uint32_t)DARK.b;
    for (int i = 0; i < W * H; i++)
        fb[i] = dark;
    int sum = 0, y = 0;
    for (int i = 0; i < NGAMES; i++)
        sum += items[i].h;
    /* each title has its note's two lines below it */
    int gap = (H - FOOT_H - sum) / (NGAMES + 1);
    for (int i = 0; i < NGAMES; i++) {
        const item *it = &items[i];
        y += gap;
        glow(y + it->h / 2, it->h / 2 + gap, it->foot, it->lit);
        title(it, y);
        rgb c = mix(LIGHT, RED, i == chosen ? nope : 0);
        text(W / 2, y + it->h + 10, 2, it->note.line[0], c, it->lit);
        text(W / 2, y + it->h + 25, 2, it->note.line[1], c, it->lit);
        y += it->h;
    }
    const item *off = &items[OFF];
    text(W / 2, H - 24, 2, "SHUT DOWN", mix(GREY, off->top, off->lit), 1);
    if (fade < 1)
        for (int i = 0; i < W * H; i++) {
            uint32_t p = fb[i], k = (uint32_t)(fade * 256);
            fb[i] = 0xff000000u | ((p & 0xff00ff) * k >> 8 & 0xff00ff) |
                    ((p & 0x00ff00) * k >> 8 & 0x00ff00);
        }
}

/* ---- */

static volatile sig_atomic_t stop;
static void on_signal(int n) { (void)n; stop = 1; }

static const char *setting(const char *name, const char *otherwise)
{
    const char *e = getenv(name);
    return e && *e ? e : otherwise;
}

static int write_choice(const char *id)
{
    const char *path = setting("HUB_CHOICE", "/tmp/hub-choice");
    FILE *f = fopen(path, "w");
    if (!f || fprintf(f, "%s\n", id) < 0 || fclose(f)) {
        perror(path);
        return -1;
    }
    return 0;
}

/* What is lit, for the front of the case. */
static void tell(const char *id)
{
    const char *path = setting("HUB_NOW", NULL);
    FILE *f = path ? fopen(path, "w") : NULL;
    if (!f)
        return;
    fprintf(f, "menu %s\n", id);
    fclose(f);
}

/* A picture of about 540 to 600 lines, an exact number of times smaller than the screen. */
static int open_screen(void)
{
    rv_config cfg;
    rv_info in;
    rv_default_config(&cfg, 960, 600);
    cfg.true_colour = 1;
    if (rv_init(&cfg))
        return -1;
    rv_get_info(&in);
    int k = (in.log_h + 280) / 560;
    k = k < 1 ? 1 : k;
    W = in.log_w / k;
    H = in.log_h / k;
    if (W < 700 || H < 480 || rv_resize(W, H, RS_FIT_ASPECT)) {
        W = 960;    /* (a small screen, or an odd one: this, made to fit) */
        H = 600;
        if (rv_resize(W, H, RS_FIT_ASPECT))
            return -1;
    }
    fprintf(stderr, "menu: %dx%d on %dx%d\n", W, H, in.log_w, in.log_h);
    fb = malloc((size_t)W * H * 4);
    return fb ? 0 : -1;
}

int main(void)
{
    const char *art = setting("HUB_ART", "/usr/share/hub/menu"), *last = setting("HUB_LAST", "");
    int at = 0, always = atoi(setting("HUB_REDRAW", "0"));
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    for (int i = 0; i < NGAMES; i++) {
        if (load_title(&items[i], art)) {
            fprintf(stderr, "menu: no title for %s in %s\n", items[i].id, art);
            items[i].w = 640;
            items[i].h = 90;
        }
        game_look(items[i].id, setting("HUB_DATA", "/data"), &items[i].note);
        if (!strcmp(last, items[i].id))
            at = i;
    }
    items[at].lit = 1;
    if (open_screen()) {
        fprintf(stderr, "menu: no display\n");
        return 1;
    }
    ri_init();
    tell(items[at].id);

    double start = now(), before = start, leaving = 0, refused = -NOPE_S;
    int chosen = 0, changed = 1;
    while (!stop) {
        ri_event ev;
        rv_wait_ready();
        while (ri_poll(&ev)) {
            int step = 0, enter = 0;
            if (ev.type == RI_KEY_DOWN || ev.type == RI_KEY_REPEAT) {
                step = ev.code == KEY_DOWN || ev.code == KEY_S ? 1
                     : ev.code == KEY_UP || ev.code == KEY_W ? -1 : 0;
                enter = ev.type == RI_KEY_DOWN &&
                        (ev.code == KEY_ENTER || ev.code == KEY_KPENTER || ev.code == KEY_SPACE);
            } else if (ev.type == RI_MOUSE_WHEEL)
                step = ev.value > 0 ? -1 : 1;
            else if (ev.type == RI_MOUSE_BUTTON)
                enter = ev.code == BTN_LEFT && ev.value;
            if (chosen || (!step && !enter))
                continue;
            at = (at + step + NITEMS) % NITEMS;
            if (step)
                tell(items[at].id);
            changed = 1;
            if (enter && (at == OFF || items[at].note.ready)) {
                chosen = write_choice(items[at].id) == 0;
                leaving = now();
            } else if (enter)
                refused = now();
        }
        double t = now();
        float dt = (float)(t - before), nope = 1 - (float)((t - refused) / NOPE_S);
        before = t;
        for (int i = 0; i < NITEMS; i++) {
            float to = i == at, d = dt / (float)MOVE_S, *lit = &items[i].lit;
            if (*lit != to)
                changed = 1;
            *lit = to > *lit ? (*lit + d > to ? to : *lit + d) : (*lit - d < to ? to : *lit - d);
        }
        float fade = chosen ? 1 - (float)((t - leaving) / FADE_S) : (float)((t - start) / FADE_S);
        fade = fade < 0 ? 0 : fade > 1 ? 1 : fade;
        static float faded = -1, noped = -1;
        nope = nope < 0 ? 0 : nope;
        if (fade != faded || nope != noped)
            changed = 1;
        if (!changed && !always) {
            usleep(8000);   /* nothing moves: nothing to do */
            continue;
        }
        draw(at, nope, fade);
        rv_present32(fb);
        changed = 0;
        faded = fade;
        noped = nope;
        if (chosen && fade == 0)
            break;
    }
    ri_shutdown();
    rv_shutdown();
    return chosen ? 0 : 1;
}
