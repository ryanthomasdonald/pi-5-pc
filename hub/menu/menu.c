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
 *   HUB_CHOICE    where to write the choice: doom, quake, half-life, mario-64, usb, ssd,
 *                 settings or off        (default /tmp/hub-choice)
 *   HUB_LAST      what was played last: the cursor starts there
 *   HUB_ENV       the hub's settings (default /run/hub/hub.env)
 *   HUB_ENV_CMD   who keeps them (default /usr/sbin/hub-env)
 *   HUB_NOW       a file for the case's front (hub-panel): "menu" and what is lit
 *   HUB_REDRAW=1  draw every frame, changed or not (tests)
 * and the hardware layer's own (RHL_ROTATE, RHL_MODE...).
 * Exit status: 0 = something was chosen, 1 = not (no display, or told to stop).
 */
#define _GNU_SOURCE
#include "font.h"
#include "disks.h"
#include "games.h"
#include "input.h"
#include "pointer.h"
#include "screen.h"
#include "settings.h"
#include "video.h"

#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define FADE_S 0.25     /* the whole picture, in and out */
#define MOVE_S 0.12     /* one title lighting up, the other going dark */
#define NOPE_S 0.6      /* the note under a title that can't be played, in red */
#define FOOT_H 44
#define FOOT_GAP 60     /* between the small items there */

typedef struct {
    const char *id;
    rgb top, foot;      /* the title's colours when chosen */
    int w, h;
    uint8_t *cover;     /* how much of each pixel the lettering covers */
    game_note note;
    float lit;          /* 0..1 */
    const char *name;   /* the small ones, at the foot */
    int hidden;
} item;

enum { USB = NGAMES, SSD, STATS, SETTINGS, OFF, NITEMS };

static item items[NITEMS] = {
    { .id = "doom", .top = { 255, 214, 96 }, .foot = { 196, 22, 8 } },
    { .id = "quake", .top = { 226, 178, 122 }, .foot = { 118, 62, 30 } },
    { .id = "half-life", .top = { 251, 126, 20 }, .foot = { 251, 126, 20 } },
    { .id = "mario-64", .top = { 255, 84, 70 }, .foot = { 40, 84, 236 } },
    { .id = "usb", .name = "COPY GAMES FROM USB", .hidden = 1 },
    { .id = "ssd", .name = "INSTALL ON THE SSD", .hidden = 1 },
    { .id = "stats", .name = "STATS" },         /* (a switch: it is flipped here) */
    { .id = "settings", .name = "SETTINGS" },
    { .id = "off", .name = "SHUT DOWN" },
};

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

static int stats_on(void) { return setting_int("HUB_STATS", 1) != 0; }

/* A small item: its name, and for a switch a box that says how it is (as wide for "ON" as for "OFF"). */
#define SWITCH_W(sc) ((font_width("OFF") + 8) * (sc))
static int foot_width(int i, int sc)
{
    return font_width(items[i].name) * sc + (i == STATS ? 5 * sc + SWITCH_W(sc) : 0);
}
static void foot_item(int i, int x, int sc)
{
    const item *it = &items[i];
    int y = H - 24 + (2 - sc) * FONT_UP / 2;
    text_at(x, y, sc, it->name, mix(GREY, WHITE, it->lit), 1);
    if (i == STATS) {
        static const rgb blue = { 120, 170, 255 };
        int on = stats_on(), w = SWITCH_W(sc), at = x + foot_width(i, sc) - w;
        box(at, y - 3 * sc, w, (FONT_UP + 6) * sc, on ? blue : GREY, on ? 0.45f + 0.45f * it->lit : 0.3f + 0.2f * it->lit);
        text(at + w / 2, y, sc, on ? "ON" : "OFF", on ? mix(WHITE, DARK, it->lit) : mix(LIGHT, WHITE, it->lit), 1);
    }
}

static void draw(int chosen, float nope, float bright)
{
    int sum = 0, y = 0, wide = 0, small = 0, space = FOOT_GAP, sc = 2;
    clear();
    for (int i = 0; i < NGAMES; i++)
        sum += items[i].h;
    /* each title has its note's two lines below it */
    int gap = (H - FOOT_H - sum) / (NGAMES + 1);
    spots_clear();
    for (int i = 0; i < NGAMES; i++) {
        const item *it = &items[i];
        y += gap;
        glow(y + it->h / 2, it->h / 2 + gap, it->foot, it->lit);
        title(it, y);
        spot((W - it->w) / 2 - 16, y - 10, it->w + 32, it->h + 50, i, 0);
        rgb c = mix(LIGHT, RED, i == chosen ? nope : 0);
        text(W / 2, y + it->h + 10, 2, it->note.line[0], c, it->lit);
        text(W / 2, y + it->h + 25, 2, it->note.line[1], c, it->lit);
        y += it->h;
    }
    /* the small ones, side by side */
    for (int i = NGAMES; i < NITEMS; i++)
        if (!items[i].hidden) {
            wide += foot_width(i, 2);
            small++;
        }
    if (wide + (small - 1) * 20 > W - 20)
        sc = 1, wide /= 2;
    if (wide + (small - 1) * space > W - 20)    /* (all of them, on a narrow screen) */
        space = (W - 20 - wide) / (small - 1);
    for (int i = NGAMES, x = (W - wide - (small - 1) * space) / 2; i < NITEMS; i++)
        if (!items[i].hidden) {
            int w = foot_width(i, sc);
            foot_item(i, x, sc);
            spot(x - space / 2, H - FOOT_H + 4, w + space, FOOT_H - 4, i, 0);
            x += w + space;
        }
    fade(bright);
    pointer_draw(bright);
}

/* A stick may come and go; the SSD is there or not. 1: something changed. */
static int look_for_disks(void)
{
    char name[32];
    int usb = disk_find(DISK_STICK, name) != 0, ssd = disk_find(DISK_SSD, name) != 0;
    int changed = usb != items[USB].hidden || ssd != items[SSD].hidden;
    items[USB].hidden = usb;
    items[SSD].hidden = ssd;
    return changed;
}

/* The next item in this direction that is shown. */
static int next_item(int at, int step)
{
    do
        at = (at + step + NITEMS) % NITEMS;
    while (items[at].hidden);
    return at;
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

/* The stats in all games: on or off. It counts at once; hub-env keeps it on the data drive, and sees to
 * DOOM, which may have a choice of its own (its Options). Not for each flip: a moment after the last. */
static struct { pid_t pid; int due; double at; } keep;
static const char *settings_file(void) { return setting("HUB_ENV", SETTINGS_NOW); }
static void flip_stats(void)
{
    setting_put("HUB_STATS", stats_on() ? "0" : "1");
    if (settings_write(settings_file(), settings_file()))
        perror(settings_file());
    keep.due = 1;
    keep.at = now() + 0.8;
}
/* `all`: waits until it is done. */
static void keep_stats(int all)
{
    const char *program = setting("HUB_ENV_CMD", "/usr/sbin/hub-env");
    int status = 0;
    do {
        if (keep.pid > 0 && waitpid(keep.pid, &status, all ? 0 : WNOHANG) == keep.pid) {
            if (status)
                fprintf(stderr, "menu: %s stats: status %d\n", program, status);
            keep.pid = 0;
        }
        if (keep.due && keep.pid <= 0 && (all || now() >= keep.at)) {
            keep.due = 0;
            keep.pid = fork();
            if (keep.pid == 0) {
                signal(SIGTERM, SIG_DFL);
                signal(SIGINT, SIG_DFL);
                execl(program, program, "stats", (char *)NULL);
                _exit(127);
            }
        }
    } while (all && keep.pid > 0);
}

/* What is lit, for the front of the case. */
static void tell(const char *id)
{
    if (!strcmp(id, items[STATS].id))
        id = stats_on() ? "stats-on" : "stats-off";
    const char *path = setting("HUB_NOW", NULL);
    FILE *f = path ? fopen(path, "w") : NULL;
    if (!f)
        return;
    fprintf(f, "menu %s\n", id);
    fclose(f);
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
            items[i].w = 480;
            items[i].h = 70;
        }
        game_look(items[i].id, setting("HUB_DATA", "/data"), &items[i].note);
        if (!strcmp(last, items[i].id))
            at = i;
    }
    look_for_disks();
    items[at].lit = 1;
    settings_read(settings_file());
    if (open_screen()) {
        fprintf(stderr, "menu: no display\n");
        return 1;
    }
    ri_init();
    pointer_open();
    tell(items[at].id);

    double start = now(), before = start, looked = start, leaving = 0, refused = -NOPE_S;
    int chosen = 0, changed = 1;
    while (!stop) {
        ri_event ev;
        rv_wait_ready();
        while (ri_poll(&ev)) {
            int step = 0, enter = 0, over = -1, part;
            pointer_what mouse = pointer_event(&ev);
            if (ev.type == RI_KEY_DOWN || ev.type == RI_KEY_REPEAT) {
                step = ev.code == KEY_DOWN || ev.code == KEY_S || ev.code == KEY_RIGHT ? 1
                     : ev.code == KEY_UP || ev.code == KEY_W || ev.code == KEY_LEFT ? -1 : 0;
                enter = ev.type == RI_KEY_DOWN &&
                        (ev.code == KEY_ENTER || ev.code == KEY_KPENTER || ev.code == KEY_SPACE);
            } else if (mouse == P_WHEEL) {
                step = pointer_wheel() > 0 ? -1 : 1;
                pointer_hide();
            } else if (mouse == P_MOVED)
                over = pointer_spot(&part);
            else if (mouse == P_PRESSED && pointer_on())
                enter = (over = pointer_spot(&part)) >= 0;
            else if (mouse == P_PRESSED)
                enter = 1;
            if (chosen)
                continue;
            if (over >= 0 && over != at && !items[over].hidden) {
                at = over;
                changed = 1;
                tell(items[at].id);
            }
            if (!step && !enter)
                continue;
            if (step) {
                at = next_item(at, step);
                tell(items[at].id);
            }
            changed = 1;
            if (enter && at == STATS) {
                flip_stats();
                tell(items[at].id);
            } else if (enter && (at >= NGAMES || items[at].note.ready)) {
                chosen = write_choice(items[at].id) == 0;
                leaving = now();
            } else if (enter)
                refused = now();
        }
        double t = now();
        keep_stats(0);
        if (t - looked >= 1 && !chosen) {
            looked = t;
            if (look_for_disks()) {
                changed = 1;
                if (items[at].hidden) {     /* (its stick was pulled out) */
                    at = next_item(at, 1);
                    tell(items[at].id);
                }
            }
        }
        float dt = (float)(t - before), nope = 1 - (float)((t - refused) / NOPE_S);
        before = t;
        for (int i = 0; i < NITEMS; i++) {
            float to = i == at, d = dt / (float)MOVE_S, *lit = &items[i].lit;
            if (*lit != to)
                changed = 1;
            *lit = to > *lit ? (*lit + d > to ? to : *lit + d) : (*lit - d < to ? to : *lit - d);
        }
        float bright = chosen ? 1 - (float)((t - leaving) / FADE_S) : (float)((t - start) / FADE_S);
        bright = bright < 0 ? 0 : bright > 1 ? 1 : bright;
        static float faded = -1, noped = -1;
        nope = nope < 0 ? 0 : nope;
        if (bright != faded || nope != noped)
            changed = 1;
        if (!changed && !always) {
            if (pointer_moved()) {
                pointer_redraw();
                rv_present32(fb);
            } else
                usleep(4000);   /* nothing moves: nothing to do */
            continue;
        }
        draw(at, nope, bright);
        rv_present32(fb);
        changed = 0;
        faded = bright;
        noped = nope;
        if (chosen && bright == 0)
            break;
    }
    keep_stats(1);
    pointer_close();
    ri_shutdown();
    rv_shutdown();
    return chosen ? 0 : 1;
}
