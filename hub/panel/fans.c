/* fans.c - see fans.h. */
#include "fans.h"
#include "sensors.h"
#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define COOLER 5        /* off again this much below where it started */
#define DANGER 75       /* from here all at full speed, whatever is set */
#define SSD_FROM 50     /* the SSD's own curve: it slows itself down at 80 or so */
#define SSD_FULL 70
#define FASTER 15.0f    /* percent a second, up... */
#define SLOWER 4.0f     /* ...and down */

static void write_int(const char *path, int v)
{
    FILE *f = path[0] ? fopen(path, "w") : NULL;
    if (!f)
        return;
    fprintf(f, "%d\n", v);
    fclose(f);
}

/* The kernel's thresholds for fans ("active"): all to this temperature, or, with 0, back to what
 * they were. That is kept in a file, as this program may be started again. */
static void thresholds(const fans *f, int millidegrees)
{
    char p[160], type[32];
    const char *e = getenv("HUB_RUN"), *run = e && *e ? e : "/run/hub";
    char kept[128];
    snprintf(kept, sizeof(kept), "%s/thresholds", run);
    if (!f->zone[0])
        return;
    if (!millidegrees) {
        FILE *k = fopen(kept, "r");
        int i, t;
        while (k && fscanf(k, "%d %d", &i, &t) == 2) {
            snprintf(p, sizeof(p), "%s/trip_point_%d_temp", f->zone, i);
            write_int(p, t);
        }
        if (k)
            fclose(k);
        return;
    }
    FILE *k = access(kept, F_OK) ? fopen(kept, "w") : NULL;
    for (int i = 0; i < 16; i++) {
        snprintf(p, sizeof(p), "%s/trip_point_%d_type", f->zone, i);
        if (sensors_text(p, type, sizeof(type)))
            break;
        if (strcmp(type, "active"))
            continue;           /* ("critical", the switch-off, stays where it is) */
        snprintf(p, sizeof(p), "%s/trip_point_%d_temp", f->zone, i);
        if (k)
            fprintf(k, "%d %d\n", i, sensors_number(p));
        write_int(p, millidegrees);
    }
    if (k)
        fclose(k);
}

/* A fan of the kernel's: its folder has the name of what it belongs to. */
static void find(fan *f, const char *owner)
{
    char d[80];
    if (!sensors_named("pwmfan", owner, d, sizeof(d)))
        snprintf(f->pwm, sizeof(f->pwm), "%s/pwm1", d);
}

void fans_open(fans *f)
{
    char d[80], p[128];
    memset(f, 0, sizeof(*f));
    find(&f->cooler, FAN_COOLER);
    find(&f->rear, FAN_REAR);
    if (!sensors_named("gpio_fan", NULL, d, sizeof(d))) {
        snprintf(f->case_pwm, sizeof(f->case_pwm), "%s/pwm1", d);
        snprintf(f->case_enable, sizeof(f->case_enable), "%s/pwm1_enable", d);
    }
    snprintf(p, sizeof(p), "%s/class/thermal/thermal_zone0", sensors_sys());
    if (strlen(p) < sizeof(f->zone) && (f->cooler.pwm[0] || f->rear.pwm[0] || f->case_pwm[0]))
        strcpy(f->zone, p);
    fans_settings(f);
    thresholds(f, BACKSTOP * 1000);
}

static int between(int v, int least, int most) { return v < least ? least : v > most ? most : v; }

static void curve_settings(fan *f, const char *speed, int from, int full, int least)
{
    f->fixed = strcmp(speed, "auto") ? between(atoi(speed), 0, 100) : -1;
    f->from = between(from, 30, DANGER - 5);
    f->full = between(full, f->from + 5, DANGER);
    f->least = between(least, 20, 100);
}

void fans_settings(fans *f)
{
    const char *c = setting_of("HUB_CASE_FANS", "auto");
    curve_settings(&f->cooler, setting_of("HUB_FAN", "auto"), setting_int("HUB_FAN_FROM", 50),
                   setting_int("HUB_FAN_FULL", 75), setting_int("HUB_FAN_LEAST", 30));
    curve_settings(&f->rear, setting_of("HUB_CASE_FANS_SPEED", "auto"), setting_int("HUB_CASE_FANS_FROM", 45),
                   setting_int("HUB_CASE_FANS_FULL", 70), setting_int("HUB_CASE_FANS_LEAST", 20));
    f->by_ssd = setting_int("HUB_FAN_SSD", 1);
    f->four = setting_int("HUB_CASE_FANS_WIRES", 2) == 4;
    f->cases = !strcmp(c, "on") ? 1 : !strcmp(c, "off") ? 0 : -1;
    f->cases_at = between(setting_int("HUB_CASE_FANS_AT", 60), 30, DANGER);
}

static float curve(const fan *f, float t, float from, float full)
{
    if (t < from)
        return f->turning ? f->least : 0;   /* (on its way down: slowest) */
    return t >= full ? 100 : f->least + (100 - f->least) * (t - from) / (full - from);
}

/* What it should do at these temperatures, 0 to 100. (ssd: negative if it doesn't count) */
static float wanted(fan *f, float cpu, float ssd)
{
    int warm = cpu >= f->from || ssd >= SSD_FROM;
    int cool = cpu < f->from - COOLER && ssd < SSD_FROM - COOLER;
    f->turning = warm || (f->turning && !cool);
    float want = curve(f, cpu, f->from, f->full);
    if (ssd >= 0) {
        float s = curve(f, ssd, SSD_FROM, SSD_FULL);
        want = s > want ? s : want;
    }
    return f->fixed >= 0 ? f->fixed : want;
}

/* A bit closer to it: up quickly, down slowly. */
static void turn(fan *f, float want, float dt)
{
    float least = f->least;
    if (want > f->percent) {
        /* (from standing still, at once to where it starts for sure) */
        f->percent = f->percent < least && want >= least ? least : f->percent;
        f->percent = f->percent + FASTER * dt > want ? want : f->percent + FASTER * dt;
    } else if (want < f->percent)
        f->percent = f->percent - SLOWER * dt < want ? want : f->percent - SLOWER * dt;
    if ((want == 0 && f->percent < least) || f->percent < 0)
        f->percent = 0;
}

static void set(const fan *f, float percent)
{
    int pwm = (int)(percent * 255 / 100 + 0.5f);
    /* (looked at each time: the kernel writes there as well when it gets to its thresholds) */
    if (f->pwm[0] && sensors_number(f->pwm) != pwm)
        write_int(f->pwm, pwm);
}

void fans_step(fans *f, float cpu, float ssd, float dt)
{
    if (cpu < 0)
        return;                 /* no thermometer: the kernel's business */
    if (!f->by_ssd)
        ssd = -1;
    f->danger = cpu >= DANGER || (f->danger && cpu > DANGER - COOLER);
    fan *each[2] = { &f->cooler, &f->rear };
    for (int i = 0; i < 2; i++) {
        float want = wanted(each[i], cpu, ssd);
        if (f->danger)
            each[i]->percent = 100;     /* no time for being smooth */
        else if (!f->started)
            each[i]->percent = want;    /* (they run at full speed when the Pi starts) */
        else
            turn(each[i], want, dt);
    }
    f->started = 1;
    set(&f->cooler, f->cooler.percent);

    int hot = cpu >= f->cases_at || ssd >= f->cases_at;
    int cool = cpu < f->cases_at - COOLER && ssd < f->cases_at - COOLER;
    f->cases_on = f->cases >= 0 ? f->cases : hot || (f->cases_on && !cool);
    f->cases_on |= f->danger;
    /* Both ways to the case's fans always say the same, as well as each can: so whatever is
     * connected to either of them does something sensible. */
    if (f->four)
        f->cases_on = f->rear.percent > 0;
    set(&f->rear, f->four ? f->rear.percent : f->cases_on ? 100 : 0);
    if (f->case_pwm[0]) {
        if (sensors_number(f->case_enable) != 1)
            write_int(f->case_enable, 1);
        if ((sensors_number(f->case_pwm) > 0) != f->cases_on)
            write_int(f->case_pwm, f->cases_on ? 255 : 0);
    }
}

void fans_close(fans *f) { thresholds(f, 0); }
