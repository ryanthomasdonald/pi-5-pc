/* pages.c - see pages.h. */
#include "pages.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void number(char out[16], int v, const char *unit)
{
    if (v < 0)
        snprintf(out, 16, "-");
    else
        snprintf(out, 16, "%d%s", v, unit);
}

/* "48°C" or "118°F" */
static void warmth(char out[16], const hub_state *s, int c)
{
    number(out, c < 0 || !s->fahrenheit ? c : c * 9 / 5 + 32, s->fahrenheit ? DEG "F" : DEG "C");
}

/* "0:42:07" played, "60 FPS", along the bottom. */
static void game_foot(frame *f, const hub_state *s, int x)
{
    char t[32];
    snprintf(t, sizeof(t), "%d:%02d", s->seconds / 3600, s->seconds / 60 % 60);
    fr_text(f, x, 59, 1, t, 1);
    if (s->fps >= 0) {
        snprintf(t, sizeof(t), "%d FPS", s->fps);
        fr_text_right(f, FW, 59, 1, t);
    }
}

/* While the game doesn't tell how it goes: its name, how long it has been played, and how
 * the Pi keeps cool. Beside its picture, which ends at x. */
static void playing(frame *f, const hub_state *s, int x, const char *name, const char *name2)
{
    char t[32];
    int cx = (x + FW) / 2, sc = name2 ? 2 : 4, y = name2 ? 2 : 4;
    while (sc > 1 && fr_text_width(sc, name) > FW - x)
        sc--;
    fr_text_centre(f, cx, y, sc, name);
    if (name2)
        fr_text_centre(f, cx, y + 13, sc, name2);
    snprintf(t, sizeof(t), "%d:%02d", s->seconds / 3600, s->seconds / 60 % 60);
    fr_text_centre(f, cx, 34, 2, t);
    if (s->cpu_temp >= 0) {
        warmth(t, s, s->cpu_temp);
        fr_text(f, x, 59, 1, t, 1);
    }
    if (s->fan_rpm >= 0) {
        snprintf(t, sizeof(t), "%d RPM", s->fan_rpm);
        fr_text_right(f, FW, 59, 1, t);
    }
}

static void home(frame *f, const hub_state *s)
{
    char t[48];
    if (s->clock[0] && s->half[0]) {    /* (AM or PM beside it, small, on its line) */
        int w = fr_text_width(4, s->clock), x = (FW - w - 5 - fr_text_width(2, s->half)) / 2, sc = 2;
        if (x < 4)
            sc = 1, x = (FW - w - 5 - fr_text_width(1, s->half)) / 2;
        fr_text(f, x, 14, 4, s->clock, 1);
        fr_text(f, x + w + 5, 34 - 5 * sc, sc, s->half, 1);
    } else if (s->clock[0])
        fr_text_centre(f, 64, 14, 4, s->clock);
    else
        fr_text_centre(f, 64, 16, 3, "PI HUB");
    snprintf(t, sizeof(t), "%d GAME%s READY", s->games, s->games == 1 ? "" : "S");
    fr_text_centre(f, 64, 44, 1, t);
    if (s->cpu_temp >= 0) {
        warmth(t, s, s->cpu_temp);
        fr_text(f, 0, 59, 1, t, 1);
    }
    fr_text_right(f, FW, 59, 1, s->ip);
}

static void menu(frame *f, const hub_state *s)
{
    int sc = fr_text_width(3, s->selected) <= FW - 20 ? 3 : 2;
    fr_text_centre(f, 64, 4, 1, s->not_a_game ? "PI HUB" : "SELECT GAME");
    fr_fill(f, 0, 13, FW, 1, 1);
    fr_text_centre(f, 64, 32 - 5 * sc / 2 + 3, sc, s->selected);
    for (int i = 0; i < 4; i++) { /* arrows either side */
        fr_fill(f, i, 35 - i, 1, 2 * i + 1, 1);
        fr_fill(f, FW - 1 - i, 35 - i, 1, 2 * i + 1, 1);
    }
    fr_text_centre(f, 64, 57, 1, s->not_a_game ? "PRESS ENTER"
                                 : s->missing ? "NOT INSTALLED" : "ENTER TO PLAY");
}

static void doom(frame *f, const hub_state *s)
{
    char t[16];
    int x = 4;
    if (s->marine && s->marine->w) {
        fr_grey(f, 0, (FH - 2 * s->marine->h) / 2, s->marine->w, s->marine->h, 2,
                s->marine->grey, s->marine->alpha);
        x = 2 * s->marine->w + 6;
    }
    if (s->health < 0) {
        playing(f, s, x, "DOOM", NULL);
        return;
    }
    fr_text(f, x, 0, 1, s->map, 1);
    number(t, s->health, "%");
    if (fr_text_width(4, t) <= FW - x)
        fr_text(f, x, 12, 4, t, 1);
    else
        fr_text(f, x, 14, 3, t, 1);
    fr_text(f, x, 38, 1, "ARMOR", 1);
    number(t, s->armour, "%");
    fr_text_right(f, FW, 38, 1, t);
    fr_text(f, x, 47, 1, "AMMO", 1);
    number(t, s->ammo, "");
    fr_text_right(f, FW, 47, 1, t);
    game_foot(f, s, x);
}

static void quake(frame *f, const hub_state *s)
{
    char t[24];
    if (s->health < 0) {
        playing(f, s, 0, "QUAKE", NULL);
        return;
    }
    fr_fill(f, 0, 0, FW, 9, 1);
    fr_text(f, 2, 2, 1, "QUAKE", 0);
    fr_text(f, FW - 2 - fr_text_width(1, s->map), 2, 1, s->map, 0);
    static const char *label[3] = { "ARMOR", "HEALTH", "AMMO" };
    const int value[3] = { s->armour, s->health, s->ammo };
    for (int i = 0; i < 3; i++) {
        int cx = 21 + i * 43;
        number(t, value[i], "");
        fr_text_centre(f, cx, 17, 2, t);
        fr_text_centre(f, cx, 31, 1, label[i]);
        if (i)
            fr_fill(f, i * 43 - 1, 14, 1, 24, 1);
    }
    /* the CD's own music, with a disc */
    fr_ring(f, 7, 48, 6, 4);
    if (s->cd_track >= 2)
        snprintf(t, sizeof(t), "CD TRACK %02d", s->cd_track);
    else
        snprintf(t, sizeof(t), "NO MUSIC");
    fr_text(f, 18, 46, 1, t, 1);
    game_foot(f, s, 0);
}

static void half_life(frame *f, const hub_state *s)
{
    char t[16];
    fr_ring(f, 19, 19, 18, 3);
    for (int i = 0; i < 4; i++) { /* a lambda */
        fr_line(f, 13 + i, 9, 23 + i, 28);
        fr_line(f, 18 + i, 17, 11 + i, 28);
    }
    fr_fill(f, 11, 9, 5, 3, 1);
    fr_fill(f, 24, 26, 5, 3, 1);
    if (s->health < 0) {
        playing(f, s, 44, "HALF-", "LIFE");
        return;
    }
    fr_text(f, 44, 0, 1, s->map, 1);
    fr_fill(f, 44, 15, 11, 3, 1); /* health: a cross */
    fr_fill(f, 48, 11, 3, 11, 1);
    number(t, s->health, "");
    fr_text(f, 62, 9, 3, t, 1);
    fr_text(f, 44, 31, 1, "SUIT", 1);
    fr_bar(f, 74, 29, 54, 9, s->armour);
    fr_text(f, 44, 45, 1, "AMMO", 1);
    number(t, s->ammo, "");
    fr_text(f, 74, 43, 2, t, 1);
    game_foot(f, s, 0);
}

/* Mario's power: a cake of eight pieces, that goes round as the one on the TV. */
static void power(frame *f, int cx, int cy, int r, int pieces)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++) {
            int d = x * x + y * y, ax = abs(x), ay = abs(y);
            if (d > r * r)
                continue;
            /* clockwise from the top: which eighth; and the cuts between them stay dark */
            int piece = x >= 0 && y < 0 ? (ax < ay ? 0 : 1) : x >= 0 ? (ax > ay ? 2 : 3) : y >= 0 ? (ax < ay ? 4 : 5) : (ax > ay ? 6 : 7);
            int cut = !x || !y || ax == ay;
            fr_set(f, cx + x, cy + y, d > (r - 1) * (r - 1) || (piece < pieces && !cut && d < (r - 3) * (r - 3)));
        }
}

static void mario_64(frame *f, const hub_state *s)
{
    char t[16];
    power(f, 20, 20, 19, s->health < 0 ? 8 : (s->health * 8 + 50) / 100);
    if (s->health < 0) {
        playing(f, s, 44, "MARIO", "64");
        return;
    }
    fr_text(f, 46, 0, 1, s->map, 1);
    number(t, s->armour, "");
    fr_text(f, 46, 11, 3, t, 1);
    fr_text_right(f, FW, 21, 1, s->armour == 1 ? "STAR" : "STARS");
    fr_text(f, 46, 34, 1, "COINS", 1);
    number(t, s->ammo, "");
    fr_text_right(f, FW, 34, 1, t);
    fr_text(f, 46, 44, 1, "LIVES", 1);
    number(t, s->cd_track, "");
    fr_text_right(f, FW, 44, 1, t);
    game_foot(f, s, 0);
}

static void machine(frame *f, const hub_state *s)
{
    char t[32];
    warmth(t, s, s->cpu_temp);
    fr_text(f, 0, 0, 3, t, 1);
    fr_text_right(f, FW, 0, 1, "CPU");
    number(t, s->cpu_load, "%");
    fr_text_right(f, FW, 10, 1, t);
    fr_text(f, 0, 23, 1, "FAN", 1);
    number(t, s->fan_rpm, " RPM");
    fr_text_right(f, FW, 23, 1, t);
    fr_text(f, 0, 33, 1, s->on_ssd ? "SSD" : "CARD", 1);
    if (s->ssd_size_gb > 0) {
        fr_bar(f, 28, 31, 56, 9, (int)(100LL * s->ssd_used_gb / s->ssd_size_gb));
        if (s->on_ssd) {
            warmth(t, s, s->ssd_temp);
            fr_text_right(f, FW, 33, 1, t);
        }
        snprintf(t, sizeof(t), "%d OF %d GB", s->ssd_used_gb, s->ssd_size_gb);
        fr_text(f, 28, 44, 1, t, 1);
    } else
        fr_text(f, 28, 33, 1, "NO GAMES' DRIVE", 1);
    fr_fill(f, 0, 54, FW, 1, 1);
    fr_text(f, 0, 59, 1, s->ip[0] ? s->ip : "NO NETWORK", 1);
}

static void setup(frame *f, const hub_state *s)
{
    char t[16];
    if (s->percent < 0) {
        fr_text_centre(f, 64, 24, 3, "SETUP");
        fr_text_centre(f, 64, 57, 1, "SEE THE TV");
        return;
    }
    number(t, s->percent, "%");
    fr_text_centre(f, 64, 4, 1, "COPYING");
    fr_text_centre(f, 64, 18, 4, t);
    fr_bar(f, 0, 48, FW, 12, s->percent);
}

static void off(frame *f, const hub_state *s)
{
    (void)s;
    fr_box(f, 0, 0, FW, FH);
    fr_text_centre(f, 64, 18, 2, "GOOD GAME");
    fr_text_centre(f, 64, 40, 1, "SHUTTING DOWN");
}

const page PAGES[] = {
    { "home", home },           { "menu", menu },       { "doom", doom }, { "quake", quake },
    { "half-life", half_life }, { "mario-64", mario_64 },
    { "machine", machine }, { "setup", setup }, { "off", off },
};
const int NPAGES = sizeof(PAGES) / sizeof(PAGES[0]);

const page *page_named(const char *name)
{
    for (int i = 0; i < NPAGES; i++)
        if (!strcmp(PAGES[i].name, name))
            return &PAGES[i];
    return NULL;
}
