/*
 * panel.c - the front of the case.
 *
 * What goes on is in HUB_RUN/now, one line:
 *   menu GAME      the menu is up, with this game chosen     (hub-menu)
 *   setup N        copying something, N percent of it done   (hub-setup)
 *   doom, quake, half-life   being played                    (hub-launch)
 *   off            shutting down                             (hub-launch)
 * How a game goes is in HUB_RUN/status, which the game itself writes (hub_status.h): ten
 * times a second the panel looks whether something changed there.
 *
 * Otherwise it sleeps until HUB_RUN/now changes, the button is pressed, or a second is over; only
 * lights that change colour wake it more often: in the menu, and for a moment when the player was
 * hurt. It runs at idle priority: when every core is busy with the game, it waits.
 *
 * The power button: a short press is the next page (or just light, if the screen is dark).
 * Held for 2 s, it ends the game the way the game itself would (SIGTERM), and hub-launch
 * shuts down when that is done (HUB_RUN/off).
 */
#define _GNU_SOURCE
#include "panel.h"
#include "button.h"
#include "fans.h"
#include "games.h"
#include "hub_status.h"
#include "lights.h"
#include "machine.h"
#include "pages.h"
#include "sensors.h"
#include "settings.h"
#include "ssd1306.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MENU_S 20       /* the menu's page stays this long after the last choice */
#define DIM_S 60        /* then the screen is dimmed: these screens burn in */
#define OUCH_S 0.8      /* the marine's face, when he was hurt */
#define GONE_S 3        /* no new picture for so long: the game isn't there any more */
#define GIVE_UP_S 10    /* a game that doesn't end: shut down anyway */

typedef enum { AT_START, AT_MENU, AT_SETUP, AT_GAME, AT_END } mode;

static struct {
    /* settings */
    int screen_on, flip, bright, sleep_min, in_games;
    double hold_s;
    const char *data, *file;
    /* the parts */
    ssd1306 screen;
    int has_screen, button_fd, watch_fd;
    button btn;
    lights lit;
    fans fan;
    faces marine;
    /* what goes on */
    mode at;
    char game[16];              /* chosen, or being played */
    double since;               /* the mode's start */
    double touched;             /* the last thing somebody did */
    int turned;                 /* pages turned by hand; -1: none */
    double leaving;             /* asked to shut down at this time */
    int dim, dark;
    /* how the game goes */
    int status_fd;              /* -1: it doesn't tell */
    hub_status was;             /* the last time */
    uint32_t shown;             /* pictures, and when the last one came */
    double shown_at;
    uint32_t frames;            /* at `counted`, for the frame rate */
    double counted;
    double hurt;                /* at this time */
    hub_state state;
} P;

static volatile sig_atomic_t stop;
static void on_signal(int n) { (void)n; stop = 1; }

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* ---- what goes on ---- */

static void count_games(void)
{
    static const char *const ids[NGAMES] = { "doom", "quake", "half-life" };
    P.state.games = 0;
    for (int i = 0; i < NGAMES; i++) {
        game_note n;
        game_look(ids[i], P.data, &n);
        P.state.games += n.ready;
    }
}

static void look(double t)
{
    char line[64] = "", what[16] = "", which[16] = "";
    FILE *f = fopen(HUB_RUN "/now", "r");
    if (!f)
        return;
    if (!fgets(line, sizeof(line), f))
        line[0] = 0;
    fclose(f);
    if (sscanf(line, "%15s %15s", what, which) < 1)
        return;         /* (just being written) */
    mode m = !strcmp(what, "menu") ? AT_MENU : !strcmp(what, "off") ? AT_END
           : !strcmp(what, "setup") ? AT_SETUP : AT_GAME;
    const char *game = m == AT_GAME ? what : which;
    if (m == P.at && !strcmp(game, P.game))
        return;
    if (m != P.at || m == AT_GAME)
        P.since = t;
    if (m == AT_MENU && P.at != AT_MENU)
        count_games();
    P.at = m;
    if (m != AT_END)
        snprintf(P.game, sizeof(P.game), "%s", game);
    if (m == AT_MENU) {
        game_note n;
        game_look(P.game, P.data, &n);
        P.state.missing = !n.ready;
    } else if (m == AT_SETUP)
        P.state.percent = which[0] ? atoi(which) : -1;
    P.turned = -1;
    P.touched = t;
}

/* ---- how the game goes ---- */

static int follow(double t)
{
    hub_status n;
    hub_state *s = &P.state;
    int known = s->health >= 0, changed;

    if (P.at == AT_GAME && P.status_fd < 0)
        P.status_fd = open(HUB_RUN "/status", O_RDONLY | O_CLOEXEC);
    /* (read, not mapped: hub-launch empties the file before each game) */
    int tells = P.at == AT_GAME && P.status_fd >= 0 &&
                pread(P.status_fd, &n, sizeof(n), 0) == (ssize_t)sizeof(n) && n.magic == HUB_STATUS_MAGIC;
    if (tells && (n.frames != P.shown || !P.shown_at)) {
        P.shown = n.frames;
        P.shown_at = t;
    }
    /* (DOOM's own menu comes back when DOOM is quit, and what it said last is still there) */
    if (!tells || !n.playing || t - P.shown_at > GONE_S) {
        s->health = s->fps = -1;
        s->map[0] = 0;
        P.was.playing = 0;
        P.counted = 0;
        return known;
    }
    n.map[sizeof(n.map) - 1] = 0;
    changed = !P.was.playing || n.health != P.was.health || n.armour != P.was.armour ||
              n.ammo != P.was.ammo || n.cd_track != P.was.cd_track || strcmp(n.map, P.was.map);
    /* Hurt: less health than before, or less armour. (Not by one: in Quake, more than 100
     * goes down by itself. And not at the start of a map.) */
    if (P.was.playing && !strcmp(n.map, P.was.map) && P.was.health > 0 &&
        (n.health < P.was.health - 1 || n.armour < P.was.armour - 1)) {
        P.hurt = t;
        /* (brighter than they are otherwise: DOOM's lights are red already) */
        lights_flash(&P.lit, (colour){ 2.5f, 0.4f, 0.3f });
    }
    s->health = n.health < 0 ? 0 : n.health > 999 ? 999 : n.health;
    s->armour = n.armour < 0 ? 0 : n.armour > 999 ? 999 : n.armour;
    s->ammo = n.ammo > 999 ? 999 : n.ammo;
    s->cd_track = n.cd_track;
    snprintf(s->map, sizeof(s->map), "%s", n.map);
    if (!P.counted) {
        P.counted = t;
        P.frames = n.frames;
    } else if (t - P.counted >= 1) {
        s->fps = (int)((n.frames - P.frames) / (t - P.counted) + 0.5);
        P.counted = t;
        P.frames = n.frames;
    }
    P.was = n;
    return changed;
}

/* ---- shutting down ---- */

/* The programs that have the TV, by name: they all end properly on SIGTERM. (Not their
 * launchers: those would be gone at once, and the game with them.) */
static int end_games(void)
{
    static const char *const names[] = { "hub-menu", "hub-setup", "hub-settings", "rdoom", "rdoom-loader", "rquake", "xash3d" };
    int found = 0;
    DIR *d = opendir("/proc");
    if (!d)
        return 0;
    for (struct dirent *e; (e = readdir(d));) {
        char path[300], name[32] = "";
        if (e->d_name[0] < '0' || e->d_name[0] > '9')
            continue;
        snprintf(path, sizeof(path), "/proc/%s/comm", e->d_name);
        FILE *f = fopen(path, "r");
        if (!f)
            continue;
        if (fgets(name, sizeof(name), f))
            name[strcspn(name, "\n")] = 0;
        fclose(f);
        for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
            if (!strcmp(name, names[i])) {
                kill(atoi(e->d_name), SIGTERM);
                found++;
            }
    }
    closedir(d);
    return found;
}

static void shut_down(double t)
{
    if (P.leaving)
        return;
    struct sched_param normal = { 0 };
    sched_setscheduler(0, SCHED_OTHER, &normal);
    P.leaving = P.since = t;
    P.at = AT_END;
    FILE *f = fopen(HUB_RUN "/off", "w");
    if (f)
        fclose(f);
    fprintf(stderr, "panel: the button was held: shutting down (%d told to end)\n", end_games());
}

/* ---- the screen ---- */

static const char *page_now(double t)
{
    static const char *const at_menu[] = { "menu", "home", "machine" };
    if (P.at == AT_END)
        return "off";
    if (P.at == AT_START)
        return "home";
    if (P.at == AT_SETUP)
        return "setup";
    if (P.at == AT_MENU) {
        if (!strcmp(P.game, "settings-open"))   /* (nothing is chosen there: only these two) */
            return at_menu[P.turned < 0 || P.turned % 2 == 0 ? 2 : 1];
        int first = t - P.touched < MENU_S && P.game[0] ? 0 : 1;
        return at_menu[P.turned < 0 ? first : P.turned % 3];
    }
    int turned = P.turned < 0 ? P.in_games : P.turned % 3;
    return turned == 1 ? "machine" : turned == 2 ? "home" : P.game;
}

/* A short press: light first, then the next page. */
static void turn(double t)
{
    if (!P.dark) {
        if (P.turned < 0)       /* from the one that is on now */
            P.turned = P.at == AT_MENU && !strcmp(P.game, "settings-open") ? 0 : P.at == AT_GAME ? P.in_games : !strcmp(page_now(t), "home") ? 1
                     : P.at == AT_MENU && !strcmp(page_now(t), "machine") ? 2 : 0;
        P.turned++;
    }
    P.touched = t;
}

static void draw(double t)
{
    static const struct { const char *id, *name; } titles[] = {
        { "doom", "DOOM" }, { "quake", "QUAKE" }, { "half-life", "HALF-LIFE" },
        { "usb", "USB STICK" }, { "ssd", "INSTALL" }, { "settings", "SETTINGS" },
        { "off", "SHUT DOWN" }, { "stats-on", "STATS: ON" }, { "stats-off", "STATS: OFF" } };
    hub_state *s = &P.state;
    frame f;
    fr_clear(&f);
    if (!P.dark) {
        const char *name = page_now(t);
        const page *p = page_named(name);
        static double read_at;
        /* (a game's own page, while it tells how it goes, has nothing of this) */
        if ((t - read_at >= 1 || !read_at) && (P.at != AT_GAME || s->health < 0 || strcmp(name, P.game))) {
            machine_read(s);
            read_at = t;
        }
        s->marine = face_pick(&P.marine, s->health < 0 ? 100 : s->health,
                              P.hurt != 0);
        s->seconds = (int)(t - P.since);
        s->selected[0] = 0;
        for (size_t i = 0; i < sizeof(titles) / sizeof(titles[0]); i++)
            if (!strcmp(P.game, titles[i].id)) {
                strcpy(s->selected, titles[i].name);
                s->not_a_game = i >= NGAMES;
            }
        (p ? p : page_named("home"))->draw(&f, s);
    }
    if (P.file) {               /* (tests: into a file as well) */
        char part[300];
        snprintf(part, sizeof(part), "%s.new", P.file);
        if (fr_write_pgm(&f, part) == 0)
            rename(part, P.file);
    }
    if (P.has_screen && ssd_show(&P.screen, &f)) {
        fprintf(stderr, "panel: the screen stopped answering: %s\n", strerror(errno));
        ssd_close(&P.screen);
        P.has_screen = 0;
    }
}

static void set_brightness(void)
{
    if (P.has_screen)
        ssd_contrast(&P.screen, P.bright * 255 / 100 / (!P.dim ? 1 : P.at == AT_GAME ? 2 : 5));
}

/* (tried again now and then: a cable that was pushed in later) */
static void find_screen(void)
{
    if (P.has_screen || !P.screen_on)
        return;
    if (ssd_open(&P.screen, setting_of("HUB_OLED_BUS", "/dev/i2c-1"), 0x3C))
        return;
    if (ssd_init(&P.screen, P.flip)) {
        ssd_close(&P.screen);
        return;
    }
    P.has_screen = 1;
    fprintf(stderr, "panel: screen found\n");
    set_brightness();
}

/* ---- the lights ---- */

static void light(float warm, float dt)
{
    static const struct { const char *id; colour c; } theme[] = {
        { "doom", { 1, 0.10f, 0.02f } }, { "quake", { 0.85f, 0.42f, 0.12f } },
        { "half-life", { 1, 0.42f, 0 } } };
    colour c = { 0.45f, 0.45f, 0.6f };
    for (int i = 0; i < 3; i++)
        if (!strcmp(P.game, theme[i].id))
            c = theme[i].c;
    lights_set(&P.lit, P.at == AT_END || P.dark ? L_DARK : P.at != AT_GAME ? L_IN_MENU
                       : P.state.health == 0 ? L_DEAD : L_IN_GAME, c, warm, dt);
}

/* ---- */

/* The settings, from hub.env: at the start, and each time that somebody changed them. */
static void read_settings(void)
{
    const char *in_games, *zone;
    int on = P.screen_on, flip = P.flip;
    settings_read(SETTINGS_NOW);
    P.screen_on = setting_int("HUB_SCREEN", 1);
    P.flip = setting_int("HUB_SCREEN_FLIP", 0);
    P.bright = setting_int("HUB_SCREEN_BRIGHTNESS", 80);
    P.bright = P.bright < 1 ? 1 : P.bright > 100 ? 100 : P.bright;
    P.sleep_min = setting_int("HUB_SCREEN_SLEEP", 10);
    in_games = setting_of("HUB_SCREEN_GAMES", "game");
    P.in_games = !strcmp(in_games, "machine") ? 1 : !strcmp(in_games, "clock") ? 2 : 0;
    P.state.fahrenheit = !strcmp(setting_of("HUB_TEMPERATURE", "C"), "F");
    P.state.twelve = setting_int("HUB_CLOCK_12", 0);
    P.hold_s = setting_int("HUB_HOLD_MS", 2000) / 1000.0;
    zone = setting_of("HUB_TZ", "UTC0");
    setenv("TZ", zone, 1);
    tzset();
    if (P.has_screen && (!P.screen_on || flip != P.flip)) {
        if (!P.screen_on)
            ssd_power(&P.screen, 0);
        ssd_close(&P.screen);           /* (find_screen sets it up again) */
        P.has_screen = 0;
    }
    if (on != P.screen_on || flip != P.flip)
        find_screen();
    set_brightness();
}

static void open_parts(void)
{
    P.data = setting_of("HUB_DATA", "/data");
    P.file = setting_of("HUB_SCREEN_FILE", NULL);
    P.turned = -1;
    P.at = AT_START;
    P.state = (hub_state){ .health = -1, .armour = -1, .ammo = -1, .fps = -1, .cd_track = -1 };
    P.status_fd = -1;
    read_settings();
    faces_load(&P.marine, setting_of("HUB_WAD", "/usr/share/hub/doom/doom1.wad"));
    count_games();
    lights_open(&P.lit, setting_of("HUB_LEDS", "/dev/leds0"));
    fans_open(&P.fan);
    P.button_fd = button_open();
    P.watch_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (P.watch_fd >= 0)
        inotify_add_watch(P.watch_fd, HUB_RUN, IN_CLOSE_WRITE | IN_MOVED_TO);
    find_screen();
    fprintf(stderr, "panel: screen %s, lights %s, button %s, cooler's fan %s, case fans %s, with PWM %s\n",
            P.has_screen ? "yes" : "no", P.lit.fd >= 0 ? "yes" : "no", P.button_fd >= 0 ? "yes" : "no",
            P.fan.cooler.pwm[0] ? "yes" : "no", P.fan.case_pwm[0] ? "yes" : "no",
            P.fan.rear.pwm[0] ? "yes" : "no");
}

int panel_run(void)
{
    struct sched_param idle = { 0 };
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    open_parts();
    sched_setscheduler(0, SCHED_IDLE, &idle);

    double before = now(), drawn = 0, looked = 0, tried = before, cooled = 0;
    float warm = -1, ssd = -1;
    struct stat settings = { 0 }, seen;
    int changed = 1;
    while (!stop) {
        double t = now();
        button_did did = button_wait(&P.btn, t, P.hold_s);
        for (int r; P.button_fd >= 0 && (r = button_read(P.button_fd)) != -1;) {
            if (r == -2) {
                close(P.button_fd);
                P.button_fd = -1;
                break;
            }
            button_did d = button_report(&P.btn, r, t, P.hold_s);
            did = d ? d : did;
        }
        if (did == B_CLICK) {
            turn(t);
            changed = 1;
        } else if (did == B_HOLD) {
            shut_down(t);
            changed = 1;
        }

        char events[1024], game[16];
        mode was = P.at;
        int news = t - looked >= 1;
        strcpy(game, P.game);
        while (P.watch_fd >= 0 && read(P.watch_fd, events, sizeof(events)) > 0)
            news = 1;
        if (news && !P.leaving) {
            looked = t;
            look(t);
            if (stat(SETTINGS_NOW, &seen) == 0 &&
                (seen.st_ino != settings.st_ino || seen.st_mtim.tv_nsec != settings.st_mtim.tv_nsec)) {
                if (settings.st_ino) {  /* (not the first time: they are read already) */
                    read_settings();
                    lights_settings(&P.lit);
                    fans_settings(&P.fan);
                    cooled = 0;
                    P.touched = t;
                    changed = 1;
                }
                settings = seen;
            }
        }
        if (was != P.at || strcmp(game, P.game)) {
            changed = 1;
            set_brightness();
        }
        double hurt = P.hurt;
        changed |= follow(t);
        if (P.hurt && t - P.hurt >= OUCH_S)
            P.hurt = 0;
        changed |= hurt != P.hurt;      /* the marine's face, and back */

        if (P.leaving && t - P.leaving > GIVE_UP_S) {
            fprintf(stderr, "panel: something doesn't end: shutting down anyway\n");
            P.leaving = t + 3600;
            if (system("poweroff"))
                fprintf(stderr, "panel: poweroff failed\n");
        }

        /* dim, and dark after a while in the menu (a game can go on without the button) */
        double idle_s = t - P.touched;
        int dim = P.at != AT_END && idle_s > DIM_S;
        int dark = P.at == AT_MENU && P.sleep_min > 0 && idle_s > P.sleep_min * 60;
        if (dark != P.dark || dim != P.dim) {
            P.dark = dark;
            P.dim = dim;
            set_brightness();
            changed = 1;
        }

        if (t - tried > 5) {
            tried = t;
            find_screen();
            if (P.button_fd < 0)
                P.button_fd = button_open();
        }
        /* (five times a second is enough for a counter to look alive) */
        if ((changed && (P.at != AT_GAME || t - drawn >= 0.18)) || t - drawn >= 1) {
            drawn = t;
            draw(t);
            changed = 0;
        }
        if (t - cooled >= 0.95) {
            sensors_warmth(&warm, &ssd);
            fans_step(&P.fan, warm, ssd, cooled ? (float)(t - cooled) : 1);
            cooled = t;
        }
        light(warm, (float)(t - before));
        int moving = lights_step(&P.lit, (float)(t - before));
        before = t;

        struct pollfd wait[2] = { { P.button_fd, POLLIN, 0 }, { P.watch_fd, POLLIN, 0 } };
        int tells = P.at == AT_GAME && P.was.magic == HUB_STATUS_MAGIC;
        /* (an effect that goes on in a game: with what the panel wakes up for anyway) */
        poll(wait, 2, moving ? (P.at == AT_GAME && P.lit.games == L_GAMES_MOVING ? 100 : 33)
                      : P.btn.since ? 50 : tells || changed ? 100 : 1000);
    }
    /* the end: all dark, or they would stay as they are for as long as there is power */
    if (P.has_screen)
        ssd_power(&P.screen, 0);
    fans_close(&P.fan);
    if (P.lit.fd >= 0) {
        P.lit.strength = 0;
        P.lit.known = 0;
        lights_step(&P.lit, 0);
    }
    return 0;
}
