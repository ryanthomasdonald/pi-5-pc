/*
 * slow.c - where the time goes, for each level, in a file: slow-frames.txt on the card's drive, as
 * Raspberry Quake and Half-Life have it. RM64_SLOW_LOG=0 turns it off; RM64_LOGS is the folder.
 *
 * A turn is late when its picture got on the screen later than it should have: that is a dip one can see.
 * For the slowest of each level it says what the time was spent on, where Mario was and what he did.
 * It is written when a level or area is left, in the pause menu, and at the end: never in play (and by the
 * thread that writes saves).
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ultra64.h>
#include "sm64.h"
#include "level_table.h"
#include "game/area.h"
#include "game/level_update.h"
#include "pi.h"

#define PLACES 48
#define WORST 8
#define PAUSED 2                /* PLAY_MODE_PAUSED, level_update.c */

static const double steps[] = { 6, 8, 10, 12, 14, 16.7, 20, 25, 33.3 };
#define STEPS (int)(sizeof(steps) / sizeof(steps[0]))

typedef struct {
    pi_turn t;
    double at, total;
    int x, y, z;
    unsigned action;
} turn;

static struct place {
    int level, area, turns, late, alone, in_step[STEPS + 1];
    pi_turn sum;
    double total;
    turn worst[WORST];
} places[PLACES];
static int n, loading, was_paused, news, on = -1;
static double start;
static char title[160];

static const char *const names[] = {
#define STUB_LEVEL(_0, id, ...) [id] = "title",
#define DEFINE_LEVEL(_0, id, _2, folder, ...) [id] = #folder,
#include "levels/level_defines.h"
#undef STUB_LEVEL
#undef DEFINE_LEVEL
};

const char *pi_level_name(void)
{
    int l = gCurrLevelNum;
    return l > 0 && l < (int)(sizeof(names) / sizeof(names[0])) && names[l] ? names[l] : "title";
}

static void add(char **to, size_t *room, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    int k = vsnprintf(*to, *room, fmt, a);
    va_end(a);
    if (k > 0 && (size_t)k < *room) {
        *to += k;
        *room -= (size_t)k;
    }
}

#define KINDS "%.2f shaded + %.2f textured + %.2f both + %.2f mixed, %.2f smoke"
#define kinds(d, k) (d)->of_kind[RDP_SHADED] * (k), (d)->of_kind[RDP_TEXTURED] * (k), (d)->of_kind[RDP_BOTH] * (k), (d)->of_kind[RDP_MIXED] * (k), (d)->piled * (k)

static long number_in(const char *path)
{
    long v = -1;
    FILE *f = fopen(path, "r");
    if (f) {
        if (fscanf(f, "%ld", &v) != 1)
            v = -1;
        fclose(f);
    }
    return v;
}

/* (a file's first bytes, as they are) */
static void add_file(char **to, size_t *room, const char *path, size_t most)
{
    FILE *f = path && *path ? fopen(path, "r") : NULL;
    if (!f)
        return;
    size_t k = fread(*to, 1, most < *room - 1 ? most : *room - 1, f);
    *to += k;
    *room -= k;
    **to = 0;
    fclose(f);
}

static void write_it(void)
{
    static const char *const doing[8] = { "standing", "moving", "in the air", "in water", "a scene", "climbing", "with a thing", "?" };
    size_t room = 48 * 1024;
    char *text = malloc(room), *p = text;

    if (!text)
        return;
    add(&p, &room, "Raspberry Mario 64: where the time goes, in milliseconds. %s.\n"
                   "The game moves 30 times a second. At 60 pictures, each of its turns has two: one halfway from the turn before, and its own.\n"
                   "What a turn is counted as is its slower picture, with all that had to be done before it.\n"
                   "world: the game itself; sound: its synthesizer; list: corners, lights, textures; drawing: the pixels, on all cores.\n"
                   "late: a picture came a turn of the screen or more after its time. alone: no time for the one in between. In drawing: copying = into the display's memory,\n"
                   "waiting = the first core for the last one. Pixels: shaded, textured, both (with or without fog), or mixed (see-through, cut out, rare).\n"
                   "Smoke: so many times the screen, one before the other, but found out for every 16th pixel only.\n",
        title);
    int empty, over, lowest;
    pi_sound_health(&empty, &over, &lowest);
    add(&p, &room, "sound: ran empty %d times, over %d times; the least in hand %d ms\n", empty, over, lowest / 32);
    add(&p, &room, "processor: %ld MHz, %ld degrees; version ", number_in("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq") / 1000,
        number_in("/sys/class/thermal/thermal_zone0/temp") / 1000);
    add_file(&p, &room, "/etc/rm64-version", 100);
    for (int i = 0; i < n; i++) {
        const struct place *q = &places[i];
        if (q->turns < 30)          /* (passing through) */
            continue;
        const double k = 1e3 / q->turns;
        int l = q->level;
        add(&p, &room, "\n%s, area %d: %d turns, %d late, %d alone. Average %.1f = world %.1f, sound %.1f, list %.1f, drawing %.1f "
                       "(of it copying %.1f, waiting %.1f); %d triangles; each pixel drawn " KINDS "\n   ",
            l > 0 && l < (int)(sizeof(names) / sizeof(names[0])) && names[l] ? names[l] : "title", q->area, q->turns, q->late, q->alone,
            q->total * k, q->sum.world * k, q->sum.sound * k, q->sum.list * k, q->sum.drawing * k,
            q->sum.d.copying * k, q->sum.d.waiting * k, q->sum.d.triangles / q->turns, kinds(&q->sum.d, 1.0 / q->turns));
        for (int s = 0; s <= STEPS; s++)
            if (q->in_step[s])
                add(&p, &room, " %s %.0f: %d,", s < STEPS ? "up to" : "over", steps[s < STEPS ? s : STEPS - 1], q->in_step[s]);
        add(&p, &room, " the slowest:\n");
        for (int w = 0; w < WORST && q->worst[w].total > 0; w++) {
            const turn *u = &q->worst[w];
            add(&p, &room, "    %5.1f at %4d:%02d%s%s  world %.1f, sound %.1f, list %.1f, drawing %.1f (%.1f, %.1f); %d triangles; " KINDS "; "
                           "Mario at %d %d %d, %s (%08x)\n",
                u->total * 1e3, (int)u->at / 60, (int)u->at % 60, u->t.late ? " late" : "     ", u->t.alone ? " alone" : "", u->t.world * 1e3, u->t.sound * 1e3,
                u->t.list * 1e3, u->t.drawing * 1e3, u->t.d.copying * 1e3, u->t.d.waiting * 1e3, u->t.d.triangles, kinds(&u->t.d, 1), u->x, u->y, u->z,
                doing[(u->action & ACT_GROUP_MASK) >> 6], u->action);
        }
    }
    add(&p, &room, "\nThe game's own log:\n");
    add_file(&p, &room, getenv("RM64_LOG"), 8000);
    pi_keep_text("slow-frames.txt", text);      /* (frees it) */
    news = 0;
}

void pi_slow_turn(const pi_turn *t, int w, int h, double budget)
{
    static struct place *now;

    if (on < 0) {
        on = pi_setting("RM64_SLOW_LOG", 1);
        start = pi_now();
        snprintf(title, sizeof(title), "%dx%d, %.1f milliseconds for a picture", w, h, budget * 1e3);
    }
    if (!on)
        return;
    int level = gCurrLevelNum, area = gCurrAreaIndex, paused = sCurrPlayMode == PAUSED;
    if (!now || now->level != level || now->area != area) {
        if (news)
            write_it();
        now = NULL;
        for (int i = 0; i < n && !now; i++)
            if (places[i].level == level && places[i].area == area)
                now = &places[i];
        if (!now && n < PLACES) {
            now = &places[n++];
            now->level = level;
            now->area = area;
        }
        loading = 5;            /* (one doesn't see it: the screen is black) */
    } else if (paused && !was_paused && news)
        write_it();
    was_paused = paused;
    if (!now || loading > 0) {
        loading--;
        return;
    }

    double total = t->total;
    int s = 0;
    while (s < STEPS && total * 1e3 > steps[s])
        s++;
    now->in_step[s]++;
    now->turns++;
    now->late += t->late;
    now->alone += t->alone;
    now->total += total;
    now->sum.world += t->world;
    now->sum.sound += t->sound;
    now->sum.list += t->list;
    now->sum.drawing += t->drawing;
    now->sum.d.triangles += t->d.triangles;
    now->sum.d.copying += t->d.copying;
    now->sum.d.waiting += t->d.waiting;
    now->sum.d.piled += t->d.piled;
    for (int k = 0; k < RDP_KINDS; k++)
        now->sum.d.of_kind[k] += t->d.of_kind[k];
    news = 1;
    if (total > now->worst[WORST - 1].total) {
        turn u = { .t = *t, .at = pi_now() - start, .total = total };
        if (gMarioState) {
            u.x = (int)gMarioState->pos[0];
            u.y = (int)gMarioState->pos[1];
            u.z = (int)gMarioState->pos[2];
            u.action = gMarioState->action;
        }
        /* (of each second only the slowest: one bad moment is one line) */
        int i = WORST - 1;
        for (int k = 0; k < WORST && now->worst[k].total > 0; k++)
            if (u.at - now->worst[k].at < 1 && u.at >= now->worst[k].at) {
                if (now->worst[k].total >= total)
                    return;
                i = k;
                break;
            }
        for (; i > 0 && now->worst[i - 1].total < total; i--)
            now->worst[i] = now->worst[i - 1];
        now->worst[i] = u;
    }
}

void pi_slow_end(void)
{
    if (on > 0 && news)
        write_it();
}
