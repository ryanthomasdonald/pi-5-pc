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
#include "button.h"
#include "hub_status.h"
#include "lights.h"
#include "machine.h"
#include "pages.h"
#include "panel.h"
#include "ssd1306.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void on_signal(int n) { (void)n; stop = 1; }

static const hub_state EXAMPLE = {
    .clock = "21:47", .ip = "192.168.1.50", .cpu_temp = 48, .cpu_load = 31, .fan_rpm = 2130,
    .ssd_temp = 41, .ssd_used_gb = 38, .ssd_size_gb = 984, .on_ssd = 1, .percent = 43, .selected = "HALF-LIFE", .games = 3,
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
        if (page_named("doom") <= &PAGES[i] && &PAGES[i] <= page_named("half-life"))
            bad |= picture(dir, &PAGES[i], "-playing", &s);
        if (&PAGES[i] == page_named("home"))
            bad |= picture(dir, &PAGES[i], "-no-time", &s);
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
    uint8_t got[LIGHTS * 4 + 1];
    int fd = mkstemp(path), steps = 0, bad = fd < 0;
    lights l;
    lights_open(&l, path, 50);
    lights_set(&l, (colour){ 1, 0.5f, 0 }, 0, 0);
    while (lights_step(&l, 0.033f) && ++steps < 100)
        ;
    bad |= steps < 10 || steps > 30;    /* 0.6 s */
    bad |= pread(fd, got, sizeof(got), 0) != LIGHTS * 4;
    for (int i = 0; i < LIGHTS; i++)    /* red, green, blue, unused: at half strength */
        bad |= got[i * 4] != 128 || got[i * 4 + 1] != 64 || got[i * 4 + 2] || got[i * 4 + 3];
    bad |= lights_step(&l, 0.033f);     /* there: nothing more to do */
    lights_flash(&l, (colour){ 3, 1, 0 });      /* full, not once around and dark again */
    lights_step(&l, 0);
    bad |= pread(fd, got, 3, 0) != 3 || got[0] != 255 || got[1] != 128 || got[2];
    close(fd);
    close(l.fd);
    unlink(path);
    printf("%-10s %s\n", "lights", bad ? "WRONG" : "ok");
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
    bad |= test_button();
    bad |= test_lights();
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
