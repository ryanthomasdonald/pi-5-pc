/* pages.c - see pages.h. */
#include "pages.h"

#include <stdio.h>
#include <string.h>

static void number(char out[16], int v, const char *unit)
{
    if (v < 0)
        snprintf(out, 16, "-");
    else
        snprintf(out, 16, "%d%s", v, unit);
}

/* As much of a name as there is room for. */
static void map_name(frame *f, int x, int y, int room, const char *name, int on)
{
    char t[24];
    snprintf(t, sizeof(t), "%s", name);
    for (size_t n = strlen(t); n && fr_text_width(1, t) > room; n--)
        t[n - 1] = 0;
    fr_text(f, x, y, 1, t, on);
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

/* How strong the Wi-Fi is, in four steps, or a network socket: five dots high, as the text beside it.
 * It ends at x1. */
static void link_sign(frame *f, int x1, int y, const hub_state *s)
{
    static const char socket[5][10] = { "XXXXXXXXX", "X.X.X.X.X", "X.......X", "XX.....XX", ".XXXXXXX." };
    if (s->link == CABLE)
        for (int j = 0; j < 5; j++)
            for (int i = 0; i < 9; i++)
                fr_set(f, x1 - 9 + i, y + j, socket[j][i] == 'X');
    /* (the same steps as in the settings) */
    int bars = !s->dbm ? 0 : s->dbm > -55 ? 4 : s->dbm > -65 ? 3 : s->dbm > -75 ? 2 : 1;
    for (int i = 0; s->link == WIFI && i < 4; i++) {
        int h = i < bars ? i + 2 : 1;
        fr_fill(f, x1 - 11 + i * 3, y + 5 - h, 2, h, 1);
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
    fr_text_centre(f, 64, 44, 1, s->clock[0] ? s->date : "THE CLOCK IS NOT SET");
    if (s->cpu_temp >= 0) {
        warmth(t, s, s->cpu_temp);
        fr_text(f, 1, 59, 1, t, 1);
    }
    const char *at = s->ip[0] ? s->ip : "NO NETWORK";
    fr_text_right(f, FW - 1, 59, 1, at);
    link_sign(f, FW - 1 - fr_text_width(1, at) - 5, 59, s);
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
    map_name(f, x, 0, FW - x, s->map, 1);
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
    map_name(f, 44, 0, FW - 44, s->map, 1);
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

/* All that is known of the machine: eight lines, a thing each. */
#define LABEL 28                /* where what it is ends, and how it is begins */
static void machine(frame *f, const hub_state *s)
{
    char t[48], u[16];
    fr_text(f, 1, 0, 1, "CPU", 1);
    warmth(t, s, s->cpu_temp);
    fr_text(f, LABEL, 0, 1, t, 1);
    number(t, s->cpu_load, "%");
    fr_text_right(f, 84, 0, 1, t);
    if (s->cpu_mhz > 0)
        snprintf(t, sizeof(t), "%d.%d GHZ", s->cpu_mhz / 1000, s->cpu_mhz % 1000 / 100);
    fr_text_right(f, FW - 1, 0, 1, s->cpu_mhz > 0 ? t : "-");

    fr_text(f, 1, 8, 1, "CORES", 1);
    for (int i = 0; i < 4; i++) {
        int x = LABEL + 6 + i * 24, v = s->core[i] < 0 ? 0 : s->core[i] > 100 ? 100 : s->core[i];
        fr_fill(f, x, 12, 21, 1, 1);
        fr_fill(f, x, 8, 21 * v / 100, 5, 1);
    }

    fr_text(f, 1, 16, 1, "RAM", 1);
    if (s->ram_mb > 0) {
        int gb = (s->ram_mb + 512) / 1024;
        if (s->ram_used_mb < 1024)
            snprintf(t, sizeof(t), "%d MB / %d GB", s->ram_used_mb, gb);
        else
            snprintf(t, sizeof(t), "%d.%d / %d GB", s->ram_used_mb / 1024, s->ram_used_mb % 1024 * 10 / 1024, gb);
        fr_text_right(f, FW - 1, 16, 1, t);
    }

    fr_text(f, 1, 24, 1, s->on_ssd ? "SSD" : "CARD", 1);
    if (s->on_ssd && s->ssd_temp >= 0 && s->ssd_size_gb > 0) {
        warmth(t, s, s->ssd_temp);
        fr_text(f, LABEL, 24, 1, t, 1);
    }
    if (s->ssd_size_gb > 0)
        snprintf(t, sizeof(t), "%d / %d GB", s->ssd_used_gb, s->ssd_size_gb);
    else
        snprintf(t, sizeof(t), "NO GAMES' DRIVE");
    fr_text_right(f, FW - 1, 24, 1, t);

    fr_text(f, 1, 32, 1, "FANS", 1);
    if (s->fan_rpm < 0)
        snprintf(t, sizeof(t), "-");
    else if (!s->fan_rpm)
        snprintf(t, sizeof(t), "OFF");
    else
        snprintf(t, sizeof(t), "%d RPM", s->fan_rpm);
    fr_text(f, LABEL, 32, 1, t, 1);
    if (s->case_fans >= 0) {
        number(u, s->case_fans, "%");
        snprintf(t, sizeof(t), "CASE %s", !s->case_fans ? "OFF" : s->case_speed ? u : "ON");
        fr_text_right(f, FW - 1, 32, 1, t);
    }

    static const char *const power[] = { "-", "FINE", "LOW!", "WAS LOW", "TOO HOT!" };
    fr_text(f, 1, 40, 1, "POWER", 1);
    fr_text(f, LABEL + 6, 40, 1, power[s->power], 1);
    if (s->up_s >= 0) {
        long m = s->up_s / 60;
        if (m >= 24 * 60)
            snprintf(t, sizeof(t), "UP %ld D", m / 60 / 24);
        else if (m >= 60)
            snprintf(t, sizeof(t), "UP %ld:%02ld H", m / 60, m % 60);
        else
            snprintf(t, sizeof(t), "UP %ld MIN", m);
        fr_text_right(f, FW - 1, 40, 1, t);
    }

    fr_text(f, 1, 48, 1, s->link == WIFI ? "WIFI" : s->link == CABLE ? "CABLE" : "NET", 1);
    if (s->link == WIFI) {
        int x1 = FW - 1;
        if (s->dbm) {
            snprintf(t, sizeof(t), "%d DBM", s->dbm);
            fr_text_right(f, FW - 1, 48, 1, t);
            x1 -= fr_text_width(1, t) + 6;
        }
        map_name(f, LABEL, 48, x1 - LABEL, s->wifi, 1);
    } else
        fr_text_right(f, FW - 1, 48, 1, s->link == CABLE ? "CONNECTED" : "NOT CONNECTED");

    fr_text_right(f, FW - 1, 59, 1, s->ip);
    map_name(f, 1, 59, FW - 8 - fr_text_width(1, s->ip), s->name, 1);
    fr_fill(f, 1, 55, FW - 2, 1, 1);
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
    { "home", home },   { "machine", machine }, { "doom", doom }, { "quake", quake },
    { "half-life", half_life }, { "setup", setup }, { "off", off },
};
const int NPAGES = sizeof(PAGES) / sizeof(PAGES[0]);

const page *page_named(const char *name)
{
    for (int i = 0; i < NPAGES; i++)
        if (!strcmp(PAGES[i].name, name))
            return &PAGES[i];
    return NULL;
}
