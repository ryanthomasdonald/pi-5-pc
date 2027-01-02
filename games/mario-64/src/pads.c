/*
 * pads.c - controllers, straight from the kernel's evdev, and the keyboard.
 *
 * Made for the 4dapter (https://github.com/timville85/4dapter), which brings a real N64 controller to
 * USB. It looks like several joysticks, one for each of its sockets, all with 24 buttons and one stick.
 * In each of its HID firmwares the N64's socket is the last of them and has the buttons in the same
 * order (the table "n64" below), and its serial number is "4DAPTER". It stretches the stick's 80 steps to 127:
 * that is undone here, so the game gets what the controller said.
 *
 * Other controllers work too: on the adapter's other sockets, and ordinary USB gamepads.
 * All that is plugged in plays Mario; the keyboard as well. Plugging in later is fine.
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <PR/ultratypes.h>
#include <PR/os_cont.h>
#include "input.h"
#include "pi.h"

#define MOST 12
#define STICK 80                /* as far as an N64's stick goes */

#define LONGS(n) (((n) + 8 * sizeof(long)) / (8 * sizeof(long)))
#define HAS(bits, n) ((bits)[(n) / (8 * sizeof(long))] >> ((n) % (8 * sizeof(long))) & 1)

enum { ADAPTER_N64, ADAPTER_OTHER, GAMEPAD };

/* The 4dapter's buttons, from its first: N64 controller. */
static const uint16_t n64[14] = {
    B_BUTTON, A_BUTTON, L_CBUTTONS, D_CBUTTONS, L_TRIG, R_TRIG, R_CBUTTONS, START_BUTTON,
    Z_TRIG, U_JPAD, D_JPAD, L_JPAD, R_JPAD, U_CBUTTONS,
};
/* ...and its other sockets, in the same order: B, A, Y, X, L, R, Select, Start. These have no Z: L is. */
static const uint16_t others[8] = {
    B_BUTTON, A_BUTTON, L_CBUTTONS, D_CBUTTONS, Z_TRIG, R_TRIG, R_CBUTTONS, START_BUTTON,
};
static const struct { uint16_t key, button; } gamepad[] = {
    { BTN_SOUTH, A_BUTTON }, { BTN_WEST, B_BUTTON }, { BTN_EAST, B_BUTTON }, { BTN_NORTH, U_CBUTTONS },
    { BTN_TL, L_TRIG }, { BTN_TR, R_TRIG }, { BTN_TL2, Z_TRIG }, { BTN_TR2, Z_TRIG }, { BTN_START, START_BUTTON },
    { BTN_DPAD_UP, U_JPAD }, { BTN_DPAD_DOWN, D_JPAD }, { BTN_DPAD_LEFT, L_JPAD }, { BTN_DPAD_RIGHT, R_JPAD },
};
static const struct { uint16_t key, button; } keys[] = {
    { KEY_X, A_BUTTON }, { KEY_SPACE, A_BUTTON }, { KEY_C, B_BUTTON }, { KEY_LEFTCTRL, B_BUTTON },
    { KEY_Z, Z_TRIG }, { KEY_LEFTSHIFT, Z_TRIG }, { KEY_ENTER, START_BUTTON }, { KEY_Q, L_TRIG }, { KEY_E, R_TRIG },
    { KEY_I, U_CBUTTONS }, { KEY_K, D_CBUTTONS }, { KEY_J, L_CBUTTONS }, { KEY_L, R_CBUTTONS },
    { KEY_KP8, U_CBUTTONS }, { KEY_KP2, D_CBUTTONS }, { KEY_KP4, L_CBUTTONS }, { KEY_KP6, R_CBUTTONS },
};

typedef struct {
    int fd, kind, first;        /* first: the code of its button 1 */
    char node[32], phys[80];    /* phys: the USB socket, then "/input" and the interface */
    struct input_absinfo abs[ABS_CNT];
    uint8_t has_abs[ABS_CNT];
    unsigned long down[LONGS(KEY_MAX)];
} pad;

static struct {
    pad pads[MOST];
    int n, watch, started;
    uint8_t key[KEY_CNT];
    int quit, stats;
    double held_since;          /* L+R+Z+Start; 0: not held */
    const char *script;
    int frame;
    pi_pad scripted;
} P = { .watch = -1 };

static int is_open(const char *node)
{
    for (int i = 0; i < P.n; i++)
        if (!strcmp(P.pads[i].node, node))
            return 1;
    return 0;
}

static void look_at(const char *name)
{
    char node[32], title[80] = "?", serial[64] = "";
    unsigned long ev[LONGS(EV_MAX)] = { 0 }, key[LONGS(KEY_MAX)] = { 0 }, abs[LONGS(ABS_MAX)] = { 0 };
    pad p = { 0 };

    snprintf(node, sizeof(node), "/dev/input/%.20s", name);
    if (P.n == MOST || is_open(node))
        return;
    p.fd = open(node, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (p.fd < 0)
        return;
    ioctl(p.fd, EVIOCGBIT(0, sizeof(ev)), ev);
    ioctl(p.fd, EVIOCGBIT(EV_KEY, sizeof(key)), key);
    ioctl(p.fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);
    int joystick = HAS(key, BTN_JOYSTICK), usual = HAS(key, BTN_GAMEPAD);
    if (!HAS(ev, EV_ABS) || !HAS(abs, ABS_X) || !HAS(abs, ABS_Y) || (!joystick && !usual)) {
        close(p.fd);
        return;
    }
    ioctl(p.fd, EVIOCGNAME(sizeof(title) - 1), title);
    ioctl(p.fd, EVIOCGUNIQ(sizeof(serial) - 1), serial);
    ioctl(p.fd, EVIOCGPHYS(sizeof(p.phys) - 1), p.phys);
    ioctl(p.fd, EVIOCGKEY(sizeof(p.down)), p.down);
    for (int a = 0; a < ABS_CNT; a++)
        p.has_abs[a] = HAS(abs, a) && ioctl(p.fd, EVIOCGABS(a), &p.abs[a]) == 0 && p.abs[a].maximum > p.abs[a].minimum;
    /* Its own serial number; or, should that be lost on the way, what no gamepad has: 24 buttons, one stick.
     * (Its 4-player firmware says it is a gamepad, the others a joystick: the codes begin elsewhere.) */
    int adapter = strstr(serial, "4DAPTER") || (HAS(key, BTN_TRIGGER_HAPPY8) && !HAS(key, BTN_TRIGGER_HAPPY9) && !HAS(abs, ABS_RX)
                                                && !HAS(abs, ABS_Z));
    p.kind = adapter ? ADAPTER_N64 : GAMEPAD;
    p.first = joystick ? BTN_JOYSTICK : BTN_GAMEPAD;
    strcpy(p.node, node);
    printf("controller: %s: \"%s\" %s (%s)\n", node, title, adapter ? "a 4dapter" : "a gamepad", p.phys);
    P.pads[P.n++] = p;
}

/* The N64's socket is the one with the highest interface on the same adapter. */
static void sort_sockets(void)
{
    for (int i = 0; i < P.n; i++) {
        pad *a = &P.pads[i];
        const char *ia = strstr(a->phys, "/input");
        if (a->kind == GAMEPAD)
            continue;
        a->kind = ADAPTER_N64;
        for (int k = 0; k < P.n && ia; k++) {
            const pad *b = &P.pads[k];
            const char *ib = strstr(b->phys, "/input");
            if (b->kind != GAMEPAD && ib && ib - b->phys == ia - a->phys && !strncmp(a->phys, b->phys, (size_t)(ia - a->phys))
                && atoi(ib + 6) > atoi(ia + 6))
                a->kind = ADAPTER_OTHER;
        }
    }
}

static void scan(void)
{
    DIR *d = opendir("/dev/input");
    if (!d)
        return;
    for (struct dirent *e; (e = readdir(d));)
        if (!strncmp(e->d_name, "event", 5))
            look_at(e->d_name);
    closedir(d);
    sort_sockets();
}

void pi_pads_start(void)
{
    P.script = getenv("RM64_SCRIPT");
    ri_init();
    P.watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (P.watch >= 0)
        inotify_add_watch(P.watch, "/dev/input", IN_CREATE | IN_ATTRIB);
    scan();
    P.started = 1;
}

void pi_pads_stop(void)
{
    for (int i = 0; i < P.n; i++)
        close(P.pads[i].fd);
    P.n = 0;
    if (P.watch >= 0)
        close(P.watch);
    P.watch = -1;
    if (P.started)
        ri_shutdown();
    P.started = 0;
}

static void pump(void)
{
    char buf[1024] __attribute__((aligned(8)));
    int new = 0;

    while (P.watch >= 0 && read(P.watch, buf, sizeof(buf)) > 0)
        new = 1;
    for (int i = 0; i < P.n; i++) {
        pad *p = &P.pads[i];
        struct input_event e[32];
        ssize_t n;
        while ((n = read(p->fd, e, sizeof(e))) > 0)
            for (size_t k = 0; k < (size_t)n / sizeof(e[0]); k++) {
                if (e[k].type == EV_KEY && e[k].code < KEY_CNT) {
                    unsigned long bit = 1ul << e[k].code % (8 * sizeof(long)), *w = &p->down[e[k].code / (8 * sizeof(long))];
                    *w = e[k].value ? *w | bit : *w & ~bit;
                } else if (e[k].type == EV_ABS && e[k].code < ABS_CNT)
                    p->abs[e[k].code].value = e[k].value;
                else if (e[k].type == EV_SYN && e[k].code == SYN_DROPPED) {
                    ioctl(p->fd, EVIOCGKEY(sizeof(p->down)), p->down);
                    for (int a = 0; a < ABS_CNT; a++)
                        if (p->has_abs[a])
                            ioctl(p->fd, EVIOCGABS(a), &p->abs[a]);
                }
            }
        if (n < 0 && errno == ENODEV) {
            printf("controller: %s is gone\n", p->node);
            close(p->fd);
            P.pads[i--] = P.pads[--P.n];
            sort_sockets();
        }
    }
    if (new)
        scan();

    ri_event ev;
    while (ri_poll(&ev)) {
        if ((ev.type == RI_KEY_DOWN || ev.type == RI_KEY_UP) && ev.code < KEY_CNT)
            P.key[ev.code] = ev.type == RI_KEY_DOWN;
        if (ev.type == RI_KEY_DOWN && ev.code == KEY_ESC)
            P.quit = 1;
        if (ev.type == RI_KEY_DOWN && ev.code == KEY_F3)
            P.stats = 1;
    }
}

/* -1 to 1 */
static float axis(const pad *p, int a)
{
    const struct input_absinfo *i = &p->abs[a];
    if (!p->has_abs[a])
        return 0;
    float mid = ((float)i->maximum + (float)i->minimum) / 2, half = ((float)i->maximum - (float)i->minimum) / 2;
    return ((float)i->value - mid) / half;
}

static int button(const pad *p, int code)
{
    return (int)HAS(p->down, code);
}

/* The farthest pushed stick counts. */
static void push(float *x, float *y, float nx, float ny)
{
    if (nx * nx + ny * ny > *x * *x + *y * *y) {
        *x = nx;
        *y = ny;
    }
}

static void read_gamepad(const pad *p, uint16_t *b, float *x, float *y)
{
    for (size_t i = 0; i < sizeof(gamepad) / sizeof(gamepad[0]); i++)
        if (button(p, gamepad[i].key))
            *b |= gamepad[i].button;
    /* (triggers that are axes rest at their minimum) */
    if ((p->has_abs[ABS_Z] && !p->has_abs[ABS_RZ] && 0) || (p->has_abs[ABS_RX] && (axis(p, ABS_Z) > 0 || axis(p, ABS_RZ) > 0)))
        *b |= Z_TRIG;
    /* the right stick is the camera */
    float cx = p->has_abs[ABS_RX] ? axis(p, ABS_RX) : axis(p, ABS_Z), cy = p->has_abs[ABS_RX] ? axis(p, ABS_RY) : axis(p, ABS_RZ);
    *b |= cx > 0.5f ? R_CBUTTONS : cx < -0.5f ? L_CBUTTONS : 0;
    *b |= cy > 0.5f ? D_CBUTTONS : cy < -0.5f ? U_CBUTTONS : 0;
    *b |= axis(p, ABS_HAT0X) > 0.5f ? R_JPAD : axis(p, ABS_HAT0X) < -0.5f ? L_JPAD : 0;
    *b |= axis(p, ABS_HAT0Y) > 0.5f ? D_JPAD : axis(p, ABS_HAT0Y) < -0.5f ? U_JPAD : 0;

    /* Such sticks go farther than an N64's, and are less exact in the middle. */
    float sx = axis(p, ABS_X), sy = -axis(p, ABS_Y), far = sqrtf(sx * sx + sy * sy);
    if (far > 0.12f) {
        float k = fminf((far - 0.12f) / 0.8f, 1) / far;
        push(x, y, sx * k, sy * k);
    }
}

/* For tests: RM64_SCRIPT="120 1000 0 0; 130 0 0 0; 200 8000 0 80": from that frame on these buttons
 * (hexadecimal, as in PR/os_cont.h) and the stick. "quit" for the buttons ends the game. */
static void run_script(void)
{
    int at, x, y, used = 0;
    char b[16];
    while (P.script && sscanf(P.script, " %d %15s %d %d ;%n", &at, b, &x, &y, &used) >= 4 && at <= P.frame) {
        if (!strcmp(b, "quit"))
            P.quit = 1;
        P.scripted = (pi_pad){ .buttons = (uint16_t)strtoul(b, NULL, 16), .x = (int8_t)x, .y = (int8_t)y, .present = 1 };
        P.script = used ? P.script + used : NULL;
        used = 0;
    }
    P.frame++;
}

void pi_pads_read(pi_pad *out)
{
    uint16_t b = 0;
    float x = 0, y = 0;

    pump();
    for (int i = 0; i < P.n; i++) {
        const pad *p = &P.pads[i];
        if (p->kind == GAMEPAD) {
            read_gamepad(p, &b, &x, &y);
            continue;
        }
        if (p->kind == ADAPTER_N64) {
            for (int k = 0; k < 14; k++)
                if (button(p, p->first + k))
                    b |= n64[k];
        } else
            for (int k = 0; k < 8; k++)
                if (button(p, p->first + k))
                    b |= others[k];
        push(&x, &y, axis(p, ABS_X), -axis(p, ABS_Y));
    }
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
        if (P.key[keys[i].key])
            b |= keys[i].button;
    float kx = (float)((P.key[KEY_RIGHT] || P.key[KEY_D]) - (P.key[KEY_LEFT] || P.key[KEY_A]));
    float ky = (float)((P.key[KEY_UP] || P.key[KEY_W]) - (P.key[KEY_DOWN] || P.key[KEY_S]));
    if (kx != 0 && ky != 0)
        kx *= 0.7071f, ky *= 0.7071f;
    push(&x, &y, kx, ky);

    /* back to the menu without a keyboard: four buttons nobody presses together, for a while */
    const uint16_t all = L_TRIG | R_TRIG | Z_TRIG | START_BUTTON;
    if ((b & all) != all)
        P.held_since = 0;
    else if (P.held_since == 0)
        P.held_since = pi_now();
    else if (pi_now() - P.held_since > 1.5)
        P.quit = 1;

    out->buttons = b;
    out->x = (int8_t)lrintf(fmaxf(-1, fminf(1, x)) * STICK);
    out->y = (int8_t)lrintf(fmaxf(-1, fminf(1, y)) * STICK);
    out->present = 1;
    run_script();
    if (P.scripted.present)
        *out = P.scripted;
}

int pi_pads_quit(void)
{
    return P.quit;
}

int pi_pads_stats(void)
{
    int s = P.stats;
    P.stats = 0;
    return s;
}
