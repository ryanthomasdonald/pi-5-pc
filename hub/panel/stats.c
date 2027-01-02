/* stats.c - the machine on the front screen, in the ways one can choose from (HUB_SCREEN_STATS). */
#include "pages.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PI 3.14159265f

/* Under a line along the bottom, the same in all of them: the time, and the address. With
 * how the hub is connected, where nothing else says that, if there is room. */
static void foot_with(frame *f, const hub_state *s, int sign)
{
    char t[16];
    int x1 = FW - 1 - fr_text_width(1, s->ip) - 5;
    fr_fill(f, 1, 54, FW - 2, 1, 1);
    snprintf(t, sizeof(t), "%s%s%s", s->clock[0] ? s->clock : "--:--", s->clock[0] && s->half[0] ? " " : "",
             s->clock[0] ? s->half : "");
    fr_text(f, 1, 59, 1, t, 1);
    fr_text_right(f, FW - 1, 59, 1, s->ip[0] || !sign ? s->ip : "NO NETWORK");
    if (sign && s->ip[0] && x1 - 11 > fr_text_width(1, t) + 4)
        page_link(f, x1, 59, s);
}
static void foot(frame *f, const hub_state *s) { foot_with(f, s, 0); }

static int part(int of, int all) { return all <= 0 ? -1 : of >= all ? 100 : (int)(100LL * of / all); }
static int core(const hub_state *s, int i) { return s->core[i] < 0 ? 0 : s->core[i] > 100 ? 100 : s->core[i]; }

/* "1.1G", "412M" */
static void memory(char out[16], const hub_state *s)
{
    if (s->ram_mb <= 0)
        snprintf(out, 16, "-");
    else if (s->ram_used_mb < 1024)
        snprintf(out, 16, "%dM", s->ram_used_mb);
    else
        snprintf(out, 16, "%.1fG", s->ram_used_mb / 1024.0);
}
static void speed(char out[16], const hub_state *s)
{
    if (s->cpu_mhz > 0)
        snprintf(out, 16, "%.1f GHZ", s->cpu_mhz / 1000.0);
    else
        snprintf(out, 16, "-");
}
static void cooler(char out[16], const hub_state *s, const char *unit)
{
    if (!s->fan_rpm)
        snprintf(out, 16, "OFF");
    else
        page_number(out, s->fan_rpm, unit);
}
static void case_fans(char out[16], const hub_state *s)
{
    if (s->case_fans < 0)
        out[0] = 0;
    else if (!s->case_fans || !s->case_speed)
        snprintf(out, 16, "CASE %s", s->case_fans ? "ON" : "OFF");
    else
        snprintf(out, 16, "CASE %d%%", s->case_fans > 100 ? 100 : s->case_fans);
}
/* C to percent, for a picture: from a cool room to where the Pi slows itself down */
static int heat(int c) { return c < 0 ? -1 : c <= 20 ? 0 : c >= 85 ? 100 : (c - 20) * 100 / 65; }

/* A fan; `turn`: 0 to 1, from one blade to the next. */
static void fan_sign(frame *f, int cx, int cy, int r, float turn)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++) {
            float d = sqrtf((float)(x * x + y * y)), a = atan2f((float)y, (float)x) / (2 * PI) * 3 - d * 0.07f - turn;
            if (d <= r + 0.3f && (d < 1.5f || (d > 2.3f && a - floorf(a) < 0.52f)))
                fr_set(f, cx + x, cy + y, 1);
        }
}

/* The same beside text: seven dots. */
static void small_fan(frame *f, int x, int y, float turn)
{
    static const char way[2][7][8] = {
        { "..XX...", "..XX...", ".....XX", "XX.X.XX", "XX.....", "...XX..", "...XX.." },
        { "....XX.", "XX..XX.", "XX.....", "...X...", ".....XX", ".XX..XX", ".XX...." } };
    for (int j = 0; j < 7; j++)
        for (int i = 0; i < 7; i++)
            fr_set(f, x + i, y + j, way[turn >= 0.5f][j][i] == 'X');
}

/* A bar lying on a line; something is never nothing. */
static void low_bar(frame *f, int x, int y, int w, int percent)
{
    fr_fill(f, x, y + 4, w, 1, 1);
    fr_fill(f, x, y, percent <= 0 ? 0 : percent * w < 100 ? 1 : percent * w / 100, 5, 1);
}

/* ---- lines */

/* All that is known of the machine: a thing in each line, and the time. */
#define LABEL 28                /* where what it is ends, and how it is begins */
static void lines(frame *f, const hub_state *s)
{
    char t[48], u[16];
    fr_text(f, 1, 0, 1, "CPU", 1);
    page_warmth(t, s, s->cpu_temp);
    fr_text(f, LABEL, 0, 1, t, 1);
    page_number(t, s->cpu_load, "%");
    fr_text_right(f, 84, 0, 1, t);
    if (s->cpu_mhz > 0)
        snprintf(t, sizeof(t), "%d.%d GHZ", s->cpu_mhz / 1000, s->cpu_mhz % 1000 / 100);
    fr_text_right(f, FW - 1, 0, 1, s->cpu_mhz > 0 ? t : "-");

    fr_text(f, 1, 9, 1, "CORES", 1);
    for (int i = 0; i < 4; i++) {
        int x = LABEL + 6 + i * 24, v = s->core[i] < 0 ? 0 : s->core[i] > 100 ? 100 : s->core[i];
        fr_fill(f, x, 13, 21, 1, 1);
        fr_fill(f, x, 9, 21 * v / 100, 5, 1);
    }

    fr_text(f, 1, 18, 1, "RAM", 1);
    if (s->ram_mb > 0) {
        int gb = (s->ram_mb + 512) / 1024;
        if (s->ram_used_mb < 1024)
            snprintf(t, sizeof(t), "%d MB / %d GB", s->ram_used_mb, gb);
        else
            snprintf(t, sizeof(t), "%.1f / %d GB", s->ram_used_mb / 1024.0, gb);
        fr_text_right(f, FW - 1, 18, 1, t);
    }

    fr_text(f, 1, 27, 1, s->on_ssd ? "SSD" : "CARD", 1);
    if (s->on_ssd && s->ssd_temp >= 0 && s->ssd_size_gb > 0) {
        page_warmth(t, s, s->ssd_temp);
        fr_text(f, LABEL, 27, 1, t, 1);
    }
    if (s->ssd_size_gb > 0)
        snprintf(t, sizeof(t), "%d / %d GB", s->ssd_used_gb, s->ssd_size_gb);
    else
        snprintf(t, sizeof(t), "NO GAMES' DRIVE");
    fr_text_right(f, FW - 1, 27, 1, t);

    fr_text(f, 1, 36, 1, "FANS", 1);
    if (s->fan_rpm < 0)
        snprintf(t, sizeof(t), "-");
    else if (!s->fan_rpm)
        snprintf(t, sizeof(t), "OFF");
    else
        snprintf(t, sizeof(t), "%d RPM", s->fan_rpm);
    fr_text(f, LABEL, 36, 1, t, 1);
    if (s->case_fans >= 0) {
        page_number(u, s->case_fans, "%");
        snprintf(t, sizeof(t), "CASE %s", !s->case_fans ? "OFF" : s->case_speed ? u : "ON");
        fr_text_right(f, FW - 1, 36, 1, t);
    }

    fr_text(f, 1, 45, 1, s->link == WIFI ? "WIFI" : s->link == CABLE ? "CABLE" : "NET", 1);
    if (s->link == WIFI) {
        int x1 = FW - 1;
        if (s->dbm) {
            snprintf(t, sizeof(t), "%d DBM", s->dbm);
            fr_text_right(f, FW - 1, 45, 1, t);
            x1 -= fr_text_width(1, t) + 6;
        }
        page_name(f, LABEL, 45, x1 - LABEL, s->wifi, 1);
    } else
        fr_text_right(f, FW - 1, 45, 1, s->link == CABLE ? "CONNECTED" : "NOT CONNECTED");

    foot(f, s);
}

/* ---- dials */

/* Three quarters of a ring, open at the bottom: thick as far as `percent`. */
static void dial(frame *f, int cx, int cy, int r, int percent)
{
    for (int y = -r; y <= r; y++)
        for (int x = -r; x <= r; x++) {
            int d = x * x + y * y, in = r - 4;
            float a = atan2f((float)-x, (float)y) * 180 / PI;     /* from the bottom, clockwise */
            a = ((a < 0 ? a + 360 : a) - 45) / 2.7f;
            if (a < 0 || a > 100 || d > r * r + r)
                continue;
            if (d > (r - 1) * (r - 1) + r - 1 || (a <= percent && d > in * in + in))
                fr_set(f, cx + x, cy + y, 1);
        }
}

static void dials(frame *f, const hub_state *s)
{
    char t[16], in[16];
    int ram = part(s->ram_used_mb, s->ram_mb), full = part(s->ssd_used_gb, s->ssd_size_gb);

    dial(f, 15, 14, 14, heat(s->cpu_temp));         /* how warm it is, and what the four cores do */
    for (int i = 0; i < 4; i++) {
        int h = 1 + core(s, i) * 10 / 100;
        fr_fill(f, 8 + i * 4, 20 - h, 3, h, 1);
    }
    fr_text_centre(f, 16, 26, 1, "CPU");
    page_warmth(t, s, s->cpu_temp);
    fr_text_centre(f, 16, 35, 1, t);

    dial(f, 47, 14, 14, ram);
    page_number(in, ram, "%");
    fr_text_centre(f, 48, 12, 1, in);
    fr_text_centre(f, 48, 26, 1, "RAM");
    memory(t, s);
    fr_text_centre(f, 48, 35, 1, t);

    dial(f, 80, 14, 14, full);
    page_number(in, full, "%");
    fr_text_centre(f, 81, 12, 1, in);
    fr_text_centre(f, 81, 26, 1, s->on_ssd ? "SSD" : "CARD");
    page_number(t, s->ssd_size_gb > 0 ? s->ssd_used_gb : -1, "G");
    fr_text_centre(f, 81, 35, 1, t);

    dial(f, 112, 14, 14, s->fan_rpm == 0 ? 0 : s->fan_percent);
    fan_sign(f, 112, 14, 7, s->turn);
    fr_text_centre(f, 113, 26, 1, "FAN");
    cooler(t, s, "");
    fr_text_centre(f, 113, 35, 1, t);

    page_number(t, s->cpu_load, "%");
    int x = fr_text(f, 1, 45, 1, t, 1);
    speed(t, s);
    fr_text(f, x + 5, 45, 1, t, 1);
    case_fans(t, s);
    fr_text_right(f, FW - 1, 45, 1, t);
    foot_with(f, s, 1);
}

/* ---- meters */

static void meter(frame *f, int x, int w, int percent)
{
    int lit = percent <= 0 ? 0 : (percent * 9 + 99) / 100;
    for (int i = 0; i < 9; i++)
        if (i < lit)
            fr_fill(f, x, 32 - i * 4, w, 3, 1);
        else
            fr_fill(f, x + w / 2 - (w > 6), 33 - i * 4, w > 6 ? 3 : 1, 1, 1);
}

static void meters(frame *f, const hub_state *s)
{
    char t[16];
    page_number(t, s->cpu_temp < 0 || !s->fahrenheit ? s->cpu_temp : s->cpu_temp * 9 / 5 + 32, DEG);
    fr_text(f, 1, 0, fr_text_width(3, t) > 50 ? 2 : 3, t, 1);
    page_number(t, s->cpu_load, "%");
    fr_text(f, 1, 20, 1, t, 1);
    speed(t, s);
    fr_text(f, 1, 29, 1, t, 1);
    if (s->on_ssd && s->ssd_temp >= 0) {
        int x = fr_text(f, 1, 38, 1, "SSD", 1);
        page_warmth(t, s, s->ssd_temp);
        fr_text(f, x + 3, 38, 1, t, 1);
    }

    for (int i = 0; i < 4; i++)
        meter(f, 52 + i * 7, 6, core(s, i));
    fr_text_centre(f, 66, 38, 1, "CPU");
    meter(f, 86, 10, part(s->ram_used_mb, s->ram_mb));
    fr_text_centre(f, 91, 38, 1, "RAM");
    meter(f, 110, 10, part(s->ssd_used_gb, s->ssd_size_gb));
    fr_text_centre(f, 115, 38, 1, s->on_ssd ? "SSD" : "CARD");

    small_fan(f, 1, 45, s->turn);
    cooler(t, s, " RPM");
    fr_text(f, 12, 46, 1, t, 1);
    case_fans(t, s);
    fr_text_right(f, FW - 1, 46, 1, t);
    foot_with(f, s, 1);
}

/* ---- graph */

static void graph(frame *f, const hub_state *s)
{
    enum { TOP = 18, HIGH = 22 };
    char t[16];
    page_warmth(t, s, s->cpu_temp);
    fr_text(f, 1, 0, 3, t, 1);
    page_number(t, s->cpu_load, "%");
    fr_text_right(f, FW - 1, 0, 1, t);
    speed(t, s);
    fr_text_right(f, FW - 1, 9, 1, t);

    for (int i = 0; i < LOADS; i++) {       /* the last two minutes, now on the right */
        int v = s->loads[i];
        if (v < 0)
            continue;
        int h = v * HIGH / 100, before = i && s->loads[i - 1] >= 0 ? s->loads[i - 1] * HIGH / 100 : h;
        int y = TOP + HIGH - h, y0 = TOP + HIGH - before;
        for (int k = y + 1; k < TOP + HIGH; k++)
            if ((k + i) % 2)
                fr_set(f, 1 + i, k, 1);
        for (int k = y0 < y ? y0 : y; k <= (y0 < y ? y : y0); k++)
            fr_set(f, 1 + i, k, 1);
    }
    for (int x = 1; x < FW; x += 4)
        fr_set(f, x, TOP - 1, 1);

    int ram = part(s->ram_used_mb, s->ram_mb), full = part(s->ssd_used_gb, s->ssd_size_gb);
    fr_fill(f, 1, TOP + HIGH, FW - 2, 1, 1);
    int x = fr_text(f, 1, 46, 1, "RAM", 1) + 3;
    low_bar(f, x, 46, 21, ram);
    x = fr_text(f, x + 25, 46, 1, s->on_ssd ? "SSD" : "CARD", 1) + 3;
    low_bar(f, x, 46, 21, full);
    cooler(t, s, "");
    fr_text_right(f, FW - 1, 46, 1, t);
    small_fan(f, FW - 1 - fr_text_width(1, t) - 10, 45, s->turn);
    foot_with(f, s, 1);
}

/* ---- board: a small Pi, seen from above */

static void chip(frame *f, int x, int y, int w, int h, int percent)
{
    int in = percent <= 0 ? 0 : (h - 4) * percent < 100 ? 1 : (h - 4) * percent / 100;
    fr_box(f, x, y, w, h);
    fr_fill(f, x + 2, y + h - 2 - in, w - 4, in, 1);
}

static void board(frame *f, const hub_state *s)
{
    char t[16], u[24];
    fr_line(f, 2, 0, 70, 0);
    fr_line(f, 2, 50, 70, 50);
    fr_line(f, 0, 2, 0, 48);
    fr_line(f, 72, 2, 72, 48);
    fr_set(f, 1, 1, 1), fr_set(f, 71, 1, 1), fr_set(f, 1, 49, 1), fr_set(f, 71, 49, 1);
    for (int i = 0; i < 20; i++)            /* the pins */
        fr_set(f, 8 + i * 2, 3, 1), fr_set(f, 8 + i * 2, 5, 1);
    for (int i = 0; i < 2; i++)             /* USB */
        fr_fill(f, 62, 4 + i * 15, 14, 11, 0), fr_box(f, 62, 4 + i * 15, 14, 11), fr_line(f, 65, 9 + i * 15, 75, 9 + i * 15);
    fr_fill(f, 60, 34, 16, 13, 0);          /* the network's socket: filled with a cable in it */
    fr_box(f, 60, 34, 16, 13);
    if (s->link == CABLE)
        fr_fill(f, 62, 36, 12, 9, 1);

    fr_box(f, 19, 11, 23, 23);              /* the processor */
    for (int i = 0; i < 4; i++) {
        int h = 9 * core(s, i) / 100, x = 21 + i % 2 * 10, y = 13 + i / 2 * 10;
        fr_fill(f, x, y + 8, 9, 1, 1);
        fr_fill(f, x, y + 9 - h, 9, h, 1);
    }
    chip(f, 45, 12, 13, 21, part(s->ram_used_mb, s->ram_mb));
    chip(f, 4, 11, 11, 17, part(s->ssd_used_gb, s->ssd_size_gb));
    if (s->link == WIFI)
        page_link(f, 15, 33, s);
    fan_sign(f, 30, 42, 6, s->turn);

    page_warmth(t, s, s->cpu_temp);
    fr_text_right(f, FW - 1, 0, fr_text_width(2, t) > 48 ? 1 : 2, t);
    page_number(t, s->cpu_load, "%");
    fr_text_right(f, FW - 1, 14, 1, t);
    speed(t, s);
    fr_text_right(f, FW - 1, 22, 1, t);
    page_number(t, part(s->ram_used_mb, s->ram_mb), "%");
    snprintf(u, sizeof(u), "RAM %s", t);
    fr_text_right(f, FW - 1, 30, 1, u);
    page_number(t, part(s->ssd_used_gb, s->ssd_size_gb), "%");
    snprintf(u, sizeof(u), "%s %s", s->on_ssd ? "SSD" : "CARD", t);
    fr_text_right(f, FW - 1, 38, 1, u);
    cooler(t, s, " RPM");
    fr_text_right(f, FW - 1, 46, 1, t);
    foot_with(f, s, 1);
}

/* ---- */

const page STATS[] = { { "lines", lines }, { "dials", dials }, { "meters", meters }, { "graph", graph }, { "board", board } };
const int NSTATS = sizeof(STATS) / sizeof(STATS[0]);

int stats_turn(const hub_state *s) { return s->style > 0 && s->style < NSTATS && s->fan_rpm > 0; }

int stats_named(const char *name)
{
    for (int i = 0; i < NSTATS; i++)
        if (!strcmp(name, STATS[i].name))
            return i;
    return 0;
}

void stats(frame *f, const hub_state *s)
{
    STATS[s->style < 0 || s->style >= NSTATS ? 0 : s->style].draw(f, s);
}
