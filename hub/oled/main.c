/* hub-oled - the front screen of the case.
 *
 *   hub-oled preview DIR [WAD]   every page as a picture (.pgm) in DIR: no Pi needed
 *   hub-oled demo [WAD]          every page on the real screen, 4 s each, until Ctrl-C
 *   hub-oled test                checks the driver against a pretend SSD1306
 *
 * The machine page shows this machine; the games' numbers are examples until the
 * games report theirs (docs/HUB.md). WAD: any DOOM WAD, for the face.
 * HUB_OLED_BUS (/dev/i2c-1) and HUB_OLED_FLIP=1 (upside down) are for the demo.
 */
#include "pages.h"
#include "ssd1306.h"

#include <errno.h>
#include <glob.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void on_signal(int n) { (void)n; stop = 1; }

/* A number from the first file that matches; -1 if there is none. */
static long read_number(const char *pattern)
{
    glob_t g;
    long v = -1;
    if (glob(pattern, 0, NULL, &g) == 0) {
        FILE *f = fopen(g.gl_pathv[0], "r");
        if (f) {
            if (fscanf(f, "%ld", &v) != 1)
                v = -1;
            fclose(f);
        }
    }
    globfree(&g);
    return v;
}

static void read_machine(hub_state *s)
{
    long t = read_number("/sys/class/thermal/thermal_zone0/temp");
    s->cpu_temp = t < 0 ? -1 : (int)(t / 1000);
    s->fan_rpm = (int)read_number("/sys/devices/platform/cooling_fan/hwmon/*/fan1_input");
    t = read_number("/sys/class/nvme/nvme0/hwmon*/temp1_input");
    s->ssd_temp = t < 0 ? -1 : (int)(t / 1000);
    double load;
    s->cpu_load = getloadavg(&load, 1) == 1 ? (int)(load * 100 / sysconf(_SC_NPROCESSORS_ONLN)) : -1;
    struct statvfs v;
    if (access("/sys/class/nvme/nvme0", F_OK) == 0 && statvfs("/data", &v) == 0) {
        s->ssd_size_gb = (int)(v.f_blocks * (unsigned long long)v.f_frsize / 1000000000);
        s->ssd_used_gb = (int)((v.f_blocks - v.f_bfree) * (unsigned long long)v.f_frsize / 1000000000);
    }
    time_t now = time(NULL);
    strftime(s->clock, sizeof(s->clock), "%H:%M", localtime(&now));
}

static const hub_state EXAMPLE = {
    .clock = "21:47", .ip = "192.168.1.50", .cpu_temp = 48, .cpu_load = 31, .fan_rpm = 2130,
    .ssd_temp = 41, .ssd_used_gb = 38, .ssd_size_gb = 500, .selected = "HALF-LIFE", .games = 3,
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

static int preview(const char *dir, const char *wad)
{
    face m;
    if (face_load(&m, wad, 64) && wad[0])
        fprintf(stderr, "hub-oled: no face in %s\n", wad);
    for (int i = 0; i < NPAGES; i++) {
        char path[512];
        frame f;
        hub_state s = example_for(PAGES[i].name, &m, EXAMPLE);
        fr_clear(&f);
        PAGES[i].draw(&f, &s);
        snprintf(path, sizeof(path), "%s/%s.pgm", dir, PAGES[i].name);
        if (fr_write_pgm(&f, path)) {
            fprintf(stderr, "hub-oled: %s: %s\n", path, strerror(errno));
            return 1;
        }
    }
    return 0;
}

static int demo(const char *wad)
{
    ssd1306 d;
    face m;
    const char *bus = getenv("HUB_OLED_BUS"), *flip = getenv("HUB_OLED_FLIP");
    if (!bus)
        bus = "/dev/i2c-1";
    if (ssd_open(&d, bus, 0x3C) || ssd_init(&d, flip && *flip == '1')) {
        fprintf(stderr, "hub-oled: no screen at 0x3C on %s: %s\n"
                "(config.txt needs dtparam=i2c_arm=on, and the i2c-dev module loaded)\n",
                bus, strerror(errno));
        return 1;
    }
    face_load(&m, wad, 64);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    for (int n = 0; !stop; n++) {
        const page *p = &PAGES[n / 4 % NPAGES];
        frame f;
        hub_state s = EXAMPLE;
        s.ip[0] = 0;
        s.ssd_size_gb = 0;
        read_machine(&s);
        s = example_for(p->name, &m, s);
        fr_clear(&f);
        p->draw(&f, &s);
        if (ssd_show(&d, &f)) {
            fprintf(stderr, "hub-oled: the screen stopped answering: %s\n", strerror(errno));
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
    printf("%s\n", bad || k.bad ? "FAILED" : "passed");
    return bad || k.bad;
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "preview"))
        return preview(argv[2], argc > 3 ? argv[3] : "");
    if (argc >= 2 && !strcmp(argv[1], "demo"))
        return demo(argc > 2 ? argv[2] : "");
    if (argc == 2 && !strcmp(argv[1], "test"))
        return test();
    fprintf(stderr, "usage: hub-oled preview DIR [WAD] | demo [WAD] | test\n");
    return 2;
}
