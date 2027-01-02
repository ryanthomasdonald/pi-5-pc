/* hub-panel - the front of the case: screen, lights, power button.
 *
 *   hub-panel                    runs them (panel.c)
 *   hub-panel preview DIR [WAD]  every page as a picture (.pgm) in DIR: no Pi needed
 *   hub-panel demo [WAD]         every page on the real screen, 4 s each, until Ctrl-C
 *                                (with hub-panel stopped)
 *   hub-panel test               checks the parts against pretend ones
 *
 * In the pictures and the demo the games' numbers are examples. WAD: any DOOM WAD, for the
 * face. HUB_OLED_BUS (/dev/i2c-1) and HUB_SCREEN_FLIP=1 (upside down) are for the demo too.
 */
#define _GNU_SOURCE
#include "button.h"
#include "fans.h"
#include "hub_status.h"
#include "lights.h"
#include "machine.h"
#include "pages.h"
#include "panel.h"
#include "settings.h"
#include "ssd1306.h"

#include <errno.h>
#include <ftw.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void on_signal(int n) { (void)n; stop = 1; }

static const hub_state EXAMPLE = {
    .clock = "21:47", .date = "Friday, January 1", .ip = "192.168.1.50", .wifi = "Home", .link = WIFI,
    .dbm = -52, .cpu_temp = 48, .cpu_load = 31, .core = { 62, 18, 31, 12 }, .cpu_mhz = 2400, .ram_mb = 8064,
    .ram_used_mb = 1130, .fan_rpm = 2130, .fan_percent = 45, .case_fans = 100,
    .ssd_temp = 41, .ssd_used_gb = 38, .ssd_size_gb = 984, .on_ssd = 1, .percent = 43,
};

/* What each game's page would show in play. */
static hub_state example_for(const char *name, const face *marine, hub_state s)
{
    s.seconds = 42 * 60;
    s.fps = 60;
    s.marine = marine;
    if (!strcmp(name, "doom")) {
        strcpy(s.map, "E1M3");
        s.health = 64; s.armour = 25; s.ammo = 143;
    } else if (!strcmp(name, "quake")) {
        strcpy(s.map, "E1M1");
        s.health = 87; s.armour = 100; s.ammo = 25; s.cd_track = 4;
    } else {
        strcpy(s.map, "C1A0E");
        s.health = 100; s.armour = 45; s.ammo = 17;
    }
    return s;
}

static int picture(const char *dir, const page *p, const char *more, const hub_state *s)
{
    char path[512];
    frame f;
    fr_clear(&f);
    p->draw(&f, s);
    snprintf(path, sizeof(path), "%s/%s%s.pgm", dir, p->name, more);
    if (fr_write_pgm(&f, path) == 0)
        return 0;
    fprintf(stderr, "hub-panel: %s: %s\n", path, strerror(errno));
    return 1;
}

static int preview(const char *dir, const char *wad)
{
    face m;
    int bad = 0;
    if (face_load(&m, wad, 64, 0) && wad[0])
        fprintf(stderr, "hub-panel: no face in %s\n", wad);
    for (int i = 0; i < NPAGES; i++) {
        hub_state s = example_for(PAGES[i].name, &m, EXAMPLE);
        bad |= picture(dir, &PAGES[i], "", &s);
        /* and a game that doesn't tell how it goes; a Pi that doesn't know the time */
        s.health = -1;
        s.clock[0] = 0;
        if (&PAGES[i] == page_named("machine"))
            for (int k = 0; k < NSTATS; k++) {
                hub_state e = example_for("machine", &m, EXAMPLE);
                char more[16];
                e.style = k;
                for (int x = 0; x < LOADS; x++)
                    e.loads[x] = (int8_t)(x < 30 ? 2 + x % 5 : x < 90 ? 50 + x * 7 % 23 : 12 + x * 5 % 21);
                snprintf(more, sizeof(more), "-%s", STATS[k].name);
                bad |= picture(dir, &PAGES[i], more, &e);
            }
        if (page_named("doom") <= &PAGES[i] && &PAGES[i] <= page_named("half-life"))
            bad |= picture(dir, &PAGES[i], "-playing", &s);
        if (&PAGES[i] == page_named("home")) {
            bad |= picture(dir, &PAGES[i], "-no-time", &s);
            strcpy(s.clock, "9:47");
            strcpy(s.half, "PM");
            bad |= picture(dir, &PAGES[i], "-pm", &s);
            strcpy(s.clock, "12:08");
            strcpy(s.half, "AM");
            s.link = CABLE;
            strcpy(s.date, "Wednesday, December 30");
            strcpy(s.ip, "192.168.100.200");
            bad |= picture(dir, &PAGES[i], "-am", &s);
        }
    }
    return bad;
}

static int demo(const char *wad)
{
    ssd1306 d;
    face m;
    const char *bus = getenv("HUB_OLED_BUS"), *flip = getenv("HUB_SCREEN_FLIP");
    if (!bus)
        bus = "/dev/i2c-1";
    if (ssd_open(&d, bus, 0x3C) || ssd_init(&d, flip && *flip == '1')) {
        fprintf(stderr, "hub-panel: no screen at 0x3C on %s: %s\n"
                "(config.txt needs dtparam=i2c_arm=on, and the i2c-dev module loaded)\n",
                bus, strerror(errno));
        return 1;
    }
    face_load(&m, wad, 64, 0);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    for (int n = 0; !stop; n++) {
        const page *p = &PAGES[n / 4 % NPAGES];
        frame f;
        hub_state s = EXAMPLE;
        machine_read(&s);
        s = example_for(p->name, &m, s);
        fr_clear(&f);
        p->draw(&f, &s);
        if (ssd_show(&d, &f)) {
            fprintf(stderr, "hub-panel: the screen stopped answering: %s\n", strerror(errno));
            return 1;
        }
        sleep(1);
    }
    return ssd_power(&d, 0) ? 1 : 0;
}

/* ---- the self-test: an SSD1306 as far as the driver uses it ---- */

typedef struct {
    uint8_t ram[8][FW];
    int on, col, row, c0, c1, r0, r1, bad;
    long bytes;
} fake;

static int fake_send(void *ctx, const uint8_t *d, size_t n)
{
    fake *k = ctx;
    k->bytes += (long)n;
    if (d[0] == 0x40) {
        for (size_t i = 1; i < n; i++) {
            k->ram[k->row][k->col] = d[i];
            if (++k->col > k->c1) {
                k->col = k->c0;
                k->row = k->row == k->r1 ? k->r0 : k->row + 1;
            }
        }
        return 0;
    }
    for (size_t i = 1; i < n; i++)
        switch (d[i]) {
        case 0x21: k->col = k->c0 = d[i + 1]; k->c1 = d[i + 2]; i += 2; break;
        case 0x22: k->row = k->r0 = d[i + 1]; k->r1 = d[i + 2]; i += 2; break;
        case 0xAE: k->on = 0; break;
        case 0xAF: k->on = 1; break;
        case 0x20: k->bad |= d[++i] != 0; break;
        case 0x81: case 0x8D: case 0xA8: case 0xD3: case 0xD5: case 0xD9: case 0xDA: case 0xDB:
            i++; break;
        case 0x40: case 0xA0: case 0xA1: case 0xC0: case 0xC8: case 0xA4: case 0xA6: break;
        default: k->bad = 1;
        }
    return 0;
}

/* Pressing the button at these times: what it is taken for (hold: 2 s). */
static int test_button(void)
{
    static const struct { double t; int report; button_did want; const char *what; } steps[] = {
        { 10.0, 1, B_NOTHING, "pressed" },        { 10.1, -1, B_NOTHING, "still down" },
        { 10.2, 0, B_CLICK, "let go: a click" },  { 10.3, -1, B_NOTHING, "nothing" },
        { 20.0, 1, B_NOTHING, "pressed" },        { 20.5, 1, B_NOTHING, "told twice" },
        { 21.9, -1, B_NOTHING, "not yet" },       { 22.0, -1, B_HOLD, "held" },
        { 22.1, -1, B_NOTHING, "only once" },     { 23.0, 0, B_NOTHING, "and no click after" },
        { 30.0, 1, B_NOTHING, "pressed" },        { 33.0, 0, B_HOLD, "held, seen late" },
        { 40.0, 0, B_NOTHING, "let go, never pressed" } };
    button b = { 0 };
    int bad = 0;
    for (size_t i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        button_did d = steps[i].report < 0 ? button_wait(&b, steps[i].t, 2)
                                           : button_report(&b, steps[i].report, steps[i].t, 2);
        if (d != steps[i].want)
            bad = printf("button at %.1f (%s): WRONG\n", steps[i].t, steps[i].what);
    }
    printf("%-10s %s\n", "button", bad ? "WRONG" : "ok");
    return bad;
}

/* The lights, into a file: what the driver would get. */
static int test_lights(void)
{
    char path[] = "/tmp/hub-lights-XXXXXX";
    uint8_t got[LIGHTS_MOST * 4 + 1];
    const colour red = { 1, 0, 0 };
    int fd = mkstemp(path), steps = 0, bad = fd < 0;
    lights l;
    setting_put("HUB_LIGHTS", "50");
    setting_put("HUB_LIGHTS_STYLE", "still");
    setting_put("HUB_LIGHTS_COLOR", "ff8000");
    setting_put("HUB_LIGHT_3", "0000ff");
    lights_open(&l, path);
    lights_set(&l, L_IN_MENU, red, 40, 0);
    while (lights_step(&l, 0.033f) && ++steps < 100)
        ;
    bad |= steps < 10 || steps > 30;    /* 0.6 s */
    bad |= pread(fd, got, sizeof(got), 0) != LIGHTS_MOST * 4;
    for (int i = 0; i < LIGHTS_MOST; i++) {     /* red, green, blue, unused: at half strength */
        static const uint8_t is[3][4] = { { 128, 64, 0, 0 }, { 0, 0, 128, 0 }, { 0, 0, 0, 0 } };
        bad |= memcmp(got + i * 4, is[i >= 4 ? 2 : i == 2], 4) != 0;
    }
    bad |= lights_step(&l, 0.033f);     /* there: nothing more to do */
    lights_flash(&l, (colour){ 3, 1, 0 });      /* full, not once around and dark again */
    lights_step(&l, 0);
    bad |= pread(fd, got, 3, 0) != 3 || got[0] != 255 || got[1] != 128 || got[2];
    if (bad)
        printf("lights: the colours are WRONG\n");
    /* the colours of one's own; and while somebody mixes one, all lights show it, whatever they do */
    setting_put("HUB_LIGHT_2", "user6");
    setting_put("HUB_LIGHTS_USER_6", "00ff00");
    setting_put("HUB_LIGHTS_COLOR", "user2");
    lights_settings(&l);
    if (l.own[1].r != 0 || l.own[1].g != 1 || l.own[0].r != 1 || l.own[0].g != 1 || l.own[0].b != 1 || l.own[2].b != 1 ||
        setting_user_colour("user0") || setting_user_colour("user7") || setting_user_colour("user11") || setting_user_colour(NULL) ||
        strcmp(setting_colour("ff0000"), "ff0000"))
        bad = printf("lights: a colour of one's own is WRONG\n");
    setting_put("HUB_LIGHTS_STYLE", "rainbow");
    setting_put("HUB_LIGHTS_TRY", "0000ff");
    lights_settings(&l);
    lights_set(&l, L_IN_MENU, red, 40, 0.1f);
    for (int i = 0; i < 4; i++)
        if (l.to[i].r != 0 || l.to[i].g != 0 || l.to[i].b != 1)
            bad = printf("lights: they don't show the colour that is mixed: WRONG\n");
    setting_drop("HUB_LIGHTS_TRY");
    lights_settings(&l);
    lights_set(&l, L_IN_MENU, red, 40, 0.1f);
    bad |= l.trying || l.to[0].b == 1;
    /* every style: moves in the menu, holds still in a game unless it is to go on, and "off" is off */
    static const struct { const char *name; int moves; } styles[] = {
        { "game", 1 }, { "still", 0 }, { "breathe", 1 }, { "flow", 1 }, { "rainbow", 1 }, { "temperature", 0 } };
    for (size_t i = 0; i < sizeof(styles) / sizeof(styles[0]); i++)
        for (int k = 0; k < 4; k++) {   /* menu; game: still, moving, off */
            static const char *const games[] = { "still", "still", "moving", "off" };
            int moved = 0, lit = 0, want = styles[i].moves && (k == 0 || k == 2);
            setting_put("HUB_LIGHTS_STYLE", styles[i].name);
            setting_put("HUB_LIGHTS_GAMES", games[k]);
            lights_settings(&l);
            for (int t = 0; t < 120; t++) {
                lights_set(&l, k ? L_IN_GAME : L_IN_MENU, red, 55, 0.033f);
                if (lights_step(&l, 0.033f) && t > 60)
                    moved = 1;
            }
            for (int n = 0; n < 16; n++)
                lit |= l.sent[n];
            if (moved != want || !lit != (k == 3)) {
                printf("lights: \"%s\", %s: moved %d, lit %d: WRONG\n", styles[i].name,
                       k ? games[k] : "menu", moved, lit != 0);
                bad = 1;
            }
        }
    lights_set(&l, L_DARK, red, 55, 0);
    for (int t = 0; t < 40; t++)
        lights_step(&l, 0.033f);
    for (size_t n = 0; n < sizeof(l.sent); n++)
        bad |= l.sent[n] != 0;
    colour cold = light_warmth(30), hot = light_warmth(90);
    bad |= cold.b < 1 || cold.r > 0 || hot.r < 1 || hot.b > 0 || hot.g > 0;
    bad |= light_colour("12345", red).r != 1 || light_colour("12345g", red).r != 1 ||
           light_colour("1234567", red).r != 1 || light_colour("0033ff", red).b != 1;
    close(fd);
    close(l.fd);
    unlink(path);
    settings_read("/dev/null");
    printf("%-10s %s\n", "lights", bad ? "WRONG" : "ok");
    return bad;
}

/* hub.env: read, changed, written, and read again; everything else in it stays. */
static int test_settings(void)
{
    static const char before[] = "# a comment\nHUB_A=1\n\n  HUB_B='two words' # why\nHUB_C=\"x\"\n"
                                 "junk line\nHUB_D=\nHUB_TZ=EST5EDT,M3.2.0,M11.1.0";
    static const char after[] = "# a comment\nHUB_A=2\n\n  HUB_B='two words' # why\nHUB_C=\"x\"\n"
                                "junk line\nHUB_D=\nHUB_TZ='<+0330>-3:30'\nHUB_NEW=on\n";
    char path[] = "/tmp/hub-env-XXXXXX", got[512] = "";
    int fd = mkstemp(path), bad = fd < 0 || write(fd, before, sizeof(before) - 1) < 0;
    close(fd);
    bad |= settings_read(path) || setting_int("HUB_A", 0) != 1 || strcmp(setting_of("HUB_B", ""), "two words") ||
           strcmp(setting_of("HUB_C", ""), "x") || strcmp(setting_of("HUB_D", "empty"), "empty") ||
           setting_int("HUB_B", 7) != 7 || strcmp(setting_of("HUB_NONE", "no"), "no");
    setting_put("HUB_A", "2");
    setting_put("HUB_C", "x");          /* (as it was: its line stays) */
    setting_put("HUB_TZ", "<+0330>-3:30");
    setting_put("HUB_NEW", "on");
    setting_put("HUB_GONE", "1");       /* (one that goes again: from the file as well) */
    bad |= settings_write(path, path);
    setting_drop("HUB_GONE");
    bad |= settings_write(path, path);
    FILE *f = fopen(path, "r");
    if (f) {
        got[fread(got, 1, sizeof(got) - 1, f)] = 0;
        fclose(f);
    }
    if (strcmp(got, after))
        bad = printf("settings: wrote WRONG:\n%s\n", got);
    bad |= settings_read(path) || strcmp(setting_of("HUB_TZ", ""), "<+0330>-3:30");
    bad |= settings_read("/nowhere") != -1 || strcmp(setting_of("HUB_A", "gone"), "gone");
    unlink(path);
    printf("%-10s %s\n", "settings", bad ? "WRONG" : "ok");
    return bad;
}

/* The fans, in a folder that looks like the Pi's /sys. */
static char sys_dir[] = "/tmp/hub-sys-XXXXXX";
static void put(const char *name, const char *s)
{
    char p[128];
    snprintf(p, sizeof(p), "%s/%s", sys_dir, name);
    for (char *c = p + strlen(sys_dir) + 1; (c = strchr(c, '/')); c++) {
        *c = 0;
        mkdir(p, 0755);
        *c = '/';
    }
    FILE *f = fopen(p, "w");
    if (f) {
        fprintf(f, "%s\n", s);
        fclose(f);
    }
}
static int get(const char *name)
{
    char p[128];
    int v = -1;
    snprintf(p, sizeof(p), "%s/%s", sys_dir, name);
    FILE *f = fopen(p, "r");
    if (f && fscanf(f, "%d", &v) != 1)
        v = -1;
    if (f)
        fclose(f);
    return v;
}
static void belong(const char *name, const char *to)
{
    char p[128];
    snprintf(p, sizeof(p), "%s/%s", sys_dir, name);
    if (symlink(to, p))
        perror(p);
}
static int gone(const char *p, const struct stat *st, int what, struct FTW *w)
{
    (void)st, (void)what, (void)w;
    return remove(p);
}
#define PWM "class/hwmon/hwmon2/pwm1"
#define CASE "class/hwmon/hwmon3/pwm1"
#define REAR "class/hwmon/hwmon1/pwm1"
#define TRIP "class/thermal/thermal_zone0/trip_point_"

static int test_fans(void)
{
    fans f;
    int bad = !mkdtemp(sys_dir);
    char run[64];
    snprintf(run, sizeof(run), "%s", sys_dir);
    setenv("HUB_SYS", sys_dir, 1);
    setenv("HUB_RUN", run, 1);
    put("class/hwmon/hwmon0/name", "cpu_thermal");
    put("class/hwmon/hwmon2/name", "pwmfan");
    put(PWM, "0");
    put("class/hwmon/hwmon2/fan1_input", "0");
    put("class/hwmon/hwmon3/name", "gpio_fan");
    put(CASE, "0");
    put("class/hwmon/hwmon3/pwm1_enable", "1");
    put("class/hwmon/hwmon1/name", "pwmfan");   /* (the other one of that name comes first) */
    put(REAR, "255");
    belong("class/hwmon/hwmon2/device", "../../../cooling_fan");
    belong("class/hwmon/hwmon1/device", "../../../rear_fans");
    put("class/thermal/thermal_zone0/temp", "45000");
    put(TRIP "0_type", "critical");
    put(TRIP "0_temp", "110000");
    put(TRIP "1_type", "active");
    put(TRIP "1_temp", "50000");
    put(TRIP "2_type", "active");
    put(TRIP "2_temp", "67500");

    settings_read("/dev/null");
    fans_open(&f);
    /* the kernel's thresholds are out of the way; its switch-off is where it was */
    if (get(TRIP "0_temp") != 110000 || get(TRIP "1_temp") != 80000 || get(TRIP "2_temp") != 80000)
        bad = printf("fans: thresholds WRONG\n");
    /* cooler's fan in percent of 255, at these temperatures, once it got there; and the case's */
    static const struct { float cpu, ssd; int least, most, cases; const char *what; } at[] = {
        { 45, 40, 0, 0, 0, "cool" }, { 50, 40, 76, 78, 0, "starts" }, { 62.5f, 40, 164, 168, 1, "halfway" },
        { 58, 40, 130, 136, 1, "cooler: the case's stay on" }, { 54, 40, 104, 107, 0, "and stop" },
        { 47, 40, 76, 77, 0, "slowest, still on" }, { 44, 40, 0, 0, 0, "off" },
        { 44, 60, 164, 168, 1, "a warm SSD" }, { 44, 30, 0, 0, 0, "off again" },
        { 75, 40, 255, 255, 1, "hot" }, { 44, -1, 0, 0, 0, "no SSD" } };
    for (size_t i = 0; i < sizeof(at) / sizeof(at[0]); i++) {
        for (int t = 0; t < 40; t++)
            fans_step(&f, at[i].cpu, at[i].ssd, 1);
        int pwm = get(PWM), cases = get(CASE) > 0;
        /* (two wires; and a PWM fan would get the same: on or off) */
        if (pwm < at[i].least || pwm > at[i].most || cases != at[i].cases || get(REAR) != cases * 255)
            bad = printf("fans at %.1f, SSD %.1f (%s): %d, case %d: WRONG\n", at[i].cpu, at[i].ssd,
                         at[i].what, pwm, cases);
    }
    /* smooth: from standing still at once to where it turns, then a bit at a time; danger: at once */
    fans_step(&f, 70, 30, 1);
    int first = get(PWM);
    fans_step(&f, 70, 30, 1);
    if (first < 76 || first > 120 || get(PWM) <= first || get(PWM) - first > 40)
        bad = printf("fans: %d, then %d: WRONG\n", first, get(PWM));
    /* the kernel changed it: put right */
    fans_step(&f, 44, 30, 60);
    put(PWM, "255");
    fans_step(&f, 44, 30, 1);
    bad |= get(PWM) != 0;
    /* fixed speeds; but never when it gets dangerous */
    setting_put("HUB_FAN", "40");
    setting_put("HUB_CASE_FANS", "off");
    fans_settings(&f);
    fans_step(&f, 30, 30, 60);
    if (get(PWM) != 102 || get(CASE))
        bad = printf("fans: fixed: WRONG\n");
    fans_step(&f, 76, 30, 1);
    fans_step(&f, 71, 30, 1);       /* (until it is well below) */
    if (get(PWM) != 255 || !get(CASE) || get(REAR) != 255)
        bad = printf("fans: danger: WRONG\n");
    fans_step(&f, 69, 30, 60);
    if (get(PWM) != 102 || get(CASE))
        bad = printf("fans: danger is over: WRONG\n");
    /* the case's with four wires: a curve of their own, from 45 to 70; the cooler's stays at 40 % */
    setting_put("HUB_CASE_FANS_WIRES", "4");
    fans_settings(&f);
    static const struct { float cpu, ssd; int rear; const char *what; } four[] = {
        { 38, 30, 0, "cool" }, { 45, 30, 51, "starts at 20 %" }, { 57.5f, 30, 153, "halfway" }, { 41, 30, 51, "slowest" },
        { 39, 30, 0, "off" }, { 39, 60, 153, "a warm SSD" }, { 39, 30, 0, "off again" }, { 70, 30, 255, "hot" } };
    for (size_t i = 0; i < sizeof(four) / sizeof(four[0]); i++) {
        for (int t = 0; t < 40; t++)
            fans_step(&f, four[i].cpu, four[i].ssd, 1);
        /* (and the switch for the ones with two goes with them) */
        if (get(REAR) != four[i].rear || (get(CASE) > 0) != (four[i].rear > 0) || get(PWM) != 102)
            bad = printf("fans with four wires at %.1f, SSD %.1f (%s): %d, switch %d: WRONG\n", four[i].cpu,
                         four[i].ssd, four[i].what, get(REAR), get(CASE));
    }
    setting_put("HUB_CASE_FANS_SPEED", "35");
    fans_settings(&f);
    fans_step(&f, 30, 30, 60);
    bad |= get(REAR) != 89;
    /* at the start, from full speed to what it should be at once */
    put(REAR, "255");
    fans_open(&f);
    fans_step(&f, 30, 30, 1);
    if (get(REAR) != 89)
        bad = printf("fans: the start: WRONG\n");
    /* no temperature: the kernel's business */
    put(PWM, "123");
    fans_step(&f, -1, -1, 1);
    bad |= get(PWM) != 123;
    /* started again without having ended, then given back */
    fans_open(&f);
    fans_close(&f);
    if (get(TRIP "1_temp") != 50000 || get(TRIP "2_temp") != 67500)
        bad = printf("fans: not given back: WRONG\n");
    nftw(sys_dir, gone, 8, FTW_DEPTH | FTW_PHYS);
    unsetenv("HUB_SYS");
    unsetenv("HUB_RUN");
    settings_read("/dev/null");
    printf("%-10s %s\n", "fans", bad ? "WRONG" : "ok");
    return bad;
}

/* The marine's faces, and what a game tells. */
static int test_game(void)
{
    static const struct { int health, hurt, want; } picks[] = {     /* well 0-4, hurt 5-9, dead 10 */
        { 200, 0, 0 }, { 100, 0, 0 }, { 80, 0, 0 }, { 79, 0, 1 }, { 60, 0, 1 }, { 59, 0, 2 },
        { 40, 0, 2 }, { 39, 0, 3 }, { 19, 0, 4 }, { 1, 0, 4 }, { 0, 0, 10 }, { 64, 1, 6 }, { 1, 1, 9 },
        { 0, 1, 10 } };
    static faces f;
    char path[] = "/tmp/hub-status-XXXXXX";
    int fd = mkstemp(path), bad = fd < 0 || ftruncate(fd, 64);
    for (size_t i = 0; i < sizeof(picks) / sizeof(picks[0]); i++) {
        const face *want = picks[i].want == 10 ? &f.dead : picks[i].want >= 5
                         ? &f.hurt[picks[i].want - 5] : &f.well[picks[i].want];
        if (face_pick(&f, picks[i].health, picks[i].hurt) != want)
            bad = printf("face for %d%s: WRONG\n", picks[i].health, picks[i].hurt ? ", hurt" : "");
    }
    /* a game writes, another program reads the file */
    hub_status got = { 0 };
    setenv("HUB_STATUS", path, 1);
    hub_status *hub = hub_status_open();
    bad |= !hub;
    if (hub) {
        hub->health = 87;
        hub_status_map(hub, "e1m1.bsp");
        bad |= pread(fd, &got, sizeof(got), 0) != sizeof(got) || got.magic != HUB_STATUS_MAGIC ||
               got.health != 87 || strcmp(got.map, "e1m1");
        hub_status_map(hub, "e1m10");
        bad |= strcmp(hub->map, "e1m10") != 0;
        hub_status_map(hub, "a_name_longer_than_there_is_room_for");
        bad |= strcmp(hub->map, "a_name_longer_t") != 0;
        hub_status_map(hub, "e1");
        bad |= strcmp(hub->map, "e1") != 0;
    }
    close(fd);
    unlink(path);
    printf("%-10s %s\n", "game", bad ? "WRONG" : "ok");
    return bad;
}

static int test(void)
{
    fake k;
    memset(&k, 0xA5, sizeof(k)); /* noise, as at power-on */
    k.bad = k.on = 0;
    k.bytes = 0;
    ssd1306 d = { .send = fake_send, .ctx = &k };
    int bad = ssd_init(&d, 0) || !k.on;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < FW; x++)
            bad |= k.ram[y][x] != 0;
    for (int i = 0; i < NPAGES; i++) {
        frame f;
        hub_state s = example_for(PAGES[i].name, NULL, EXAMPLE);
        fr_clear(&f);
        PAGES[i].draw(&f, &s);
        int wrong = ssd_show(&d, &f);
        for (int y = 0; y < FH; y++)
            for (int x = 0; x < FW; x++)
                wrong |= (k.ram[y / 8][x] >> (y % 8) & 1) != f.px[y][x];
        long before = k.bytes;
        wrong |= ssd_show(&d, &f) || k.bytes != before; /* the same again: nothing sent */
        printf("%-10s %s\n", PAGES[i].name, wrong ? "WRONG" : "ok");
        bad |= wrong;
    }
    for (int i = 0; i < NSTATS; i++) {      /* each way of showing the stats is one of its own */
        frame f, g;
        hub_state s = example_for("machine", NULL, EXAMPLE);
        int wrong = stats_named(STATS[i].name) != i;
        for (int k = 0; k < NSTATS; k++) {
            fr_clear(&f), fr_clear(&g);
            s.style = i, stats(&f, &s);
            s.style = k, stats(&g, &s);
            wrong |= (memcmp(&f, &g, sizeof(f)) == 0) != (i == k);
        }
        printf("%-10s %s\n", STATS[i].name, wrong ? "WRONG" : "ok");
        bad |= wrong;
    }
    bad |= stats_named("something else") != 0;
    for (int i = 1; i < NSTATS; i++) {      /* a fan that turns moves, and sends only itself */
        frame f;
        hub_state s = example_for("machine", NULL, EXAMPLE);
        long most = 0, all = 0;
        int wrong = 0;
        s.style = i;
        for (int n = 0; n <= 20; n++) {
            s.turn = (float)(n % 10) / 10;
            fr_clear(&f);
            stats(&f, &s);
            long before = k.bytes;
            wrong |= ssd_show(&d, &f);
            for (int y = 0; y < FH; y++)
                for (int x = 0; x < FW; x++)
                    wrong |= (k.ram[y / 8][x] >> (y % 8) & 1) != f.px[y][x];
            if (n)
                all += k.bytes - before, most = k.bytes - before > most ? k.bytes - before : most;
        }
        wrong |= !all || most > 120 || !stats_turn(&s);
        printf("%-10s %s, %ld bytes at most\n", "turning", wrong ? "WRONG" : "ok", most);
        bad |= wrong;
    }
    bad |= test_button();
    bad |= test_settings();
    bad |= test_lights();
    bad |= test_fans();
    bad |= test_game();
    printf("%s\n", bad || k.bad ? "FAILED" : "passed");
    return bad || k.bad;
}

int main(int argc, char **argv)
{
    if (argc == 1)
        return panel_run();
    if (argc >= 3 && !strcmp(argv[1], "preview"))
        return preview(argv[2], argc > 3 ? argv[3] : "");
    if (argc >= 2 && !strcmp(argv[1], "demo"))
        return demo(argc > 2 ? argv[2] : "");
    if (argc == 2 && !strcmp(argv[1], "test"))
        return test();
    fprintf(stderr, "usage: hub-panel [preview DIR [WAD] | demo [WAD] | test]\n");
    return 2;
}
