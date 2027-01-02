/*
 * hub-settings - the hub's settings on the TV: cooling, lights, the front screen, network and Wi-Fi,
 * sound, the mouse, the clock.
 *
 * It changes /run/hub/hub.env (common/settings.h). hub-panel looks at that all the time, so the
 * case's front shows each change at once; hub-net is told about the network's. When one leaves a page,
 * "hub-env save" writes it all to HUBDATA.
 *
 * Environment: HUB_NOW (for the front of the case), HUB_ENV (another file than /run/hub/hub.env),
 * HUB_NET_CMD, HUB_ENV_CMD (other programs than hub-net and hub-env), HUB_WPA (wifi.h), HUB_SYS
 * (sensors.h), HUB_POINTER (pointer.h), HUB_REDRAW: all but the first for tests.
 */
#define _GNU_SOURCE
#include "font.h"
#include "input.h"
#include "places.h"
#include "pointer.h"
#include "screen.h"
#include "sensors.h"
#include "settings.h"
#include "video.h"
#include "wifi.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <ifaddrs.h>
#include <linux/input-event-codes.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define ROW_H 31
#define WIDE (W - 60 < 760 ? W - 60 : 760)      /* the rows */

static const rgb BLUE = { 120, 170, 255 }, QUIET = { 118, 122, 134 };
static volatile sig_atomic_t stop;
static void on_signal(int n) { (void)n; stop = 1; }

static const char *env(const char *name, const char *otherwise)
{
    const char *e = getenv(name);
    return e && *e ? e : otherwise;
}
static const char *file(void) { return env("HUB_ENV", SETTINGS_NOW); }

/* ---- what goes on in the background: hub-net and hub-env, one at a time */

static struct {
    pid_t pid;
    int saving, save, net, joined, report, failed;
    double net_at;
    int unsaved;
} J;

static pid_t run(const char *program, const char *what)
{
    pid_t p = fork();
    if (p == 0) {
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        execl(program, program, what, (char *)NULL);
        _exit(127);
    }
    return p;
}

static void jobs(void)
{
    int status = 0;
    if (J.pid > 0) {
        if (waitpid(J.pid, &status, WNOHANG) != J.pid)
            return;
        if (J.saving)
            J.failed = status != 0;
        J.pid = J.saving = 0;
    }
    /* (while somebody is still turning a value, the network waits) */
    if (J.net && now() >= J.net_at) {
        J.net = 0;
        J.pid = run(env("HUB_NET_CMD", "/usr/sbin/hub-net"), "apply");
    } else if (J.joined) {
        J.joined = 0;
        J.pid = run(env("HUB_NET_CMD", "/usr/sbin/hub-net"), "joined");
    } else if (J.report) {
        J.report = 0;
        J.pid = run(env("HUB_NET_CMD", "/usr/sbin/hub-net"), "report");
    } else if (J.save) {
        J.save = 0;
        J.saving = 1;
        J.pid = run(env("HUB_ENV_CMD", "/usr/sbin/hub-env"), "save");
    }
}
static int busy(void) { return J.pid > 0 || J.net || J.joined || J.report || J.save; }

static void change(const char *name, const char *value, int net)
{
    setting_put(name, value);
    settings_write(file(), file());
    if (!strncmp(name, "HUB_MOUSE", 9) || !strncmp(name, "HUB_POINTER", 11))
        pointer_settings();
    J.unsaved = 1;
    if (net) {
        J.net = 1;
        J.net_at = now() + 0.5;
    }
}
static void keep(void)
{
    if (J.unsaved)
        J.save = 1;
    J.unsaved = 0;
}

/* ---- keys and the picture */

static double begun, left;
static int fresh = 1;           /* there is something new to draw */

static float bright(void)
{
    float b = left > 0 ? 1 - (float)((now() - left) / 0.2) : (float)((now() - begun) / 0.25);
    return b < 0 ? 0 : b > 1 ? 1 : b;
}

/* The next key; 0: none, and it is time to draw. *again: it is being held.
 * The mouse is keys too: the right button Escape, the wheel up and down. With its arrow on the
 * screen there are these as well, for the place (spot) under it: which one is in `over`, and which
 * part of it in `part`. */
enum {
    M_OVER = 0x1000,            /* the arrow is there now */
    M_CLICK,                    /* ...and the button was pressed; again: it is held there */
    M_DRAG,                     /* it is held, and the mouse moved */
    M_WHEEL                     /* only if `wheels`: pointer_wheel() */
};
enum { SCROLLS = 999, PLACE_BACK, PLACE_OK };   /* (a page's own ones are its rows: 0, 1...) */
enum { LESS = -1, ALL_OF_IT, MORE, SLIDE };     /* parts: hold LESS and MORE, drag SLIDE */
static int over, part, wheels;

static int mouse(const ri_event *ev)
{
    static int grabbed = -1, grabbed_part;
    int p, at, was = pointer_on();
    pointer_what what = pointer_event(ev);
    if (was != pointer_on())
        fresh = 1;              /* (some pages show more with it) */
    switch (what) {
    case P_BACK:
        return KEY_ESC;
    case P_WHEEL:
        if (wheels && pointer_on())
            return M_WHEEL;
        pointer_hide();
        return pointer_wheel() > 0 ? KEY_UP : KEY_DOWN;
    case P_PRESSED:
        if (!pointer_on())
            return KEY_ENTER;
        grabbed = over = pointer_spot(&part);
        grabbed_part = part;
        return over == PLACE_BACK ? KEY_ESC : over == PLACE_OK ? KEY_ENTER : over >= 0 ? M_CLICK : 0;
    case P_MOVED:
        if (pointer_held() && grabbed >= 0 && grabbed_part == SLIDE) {
            over = grabbed, part = SLIDE;
            return M_DRAG;
        }
        at = pointer_spot(&p);
        if (at == over && was) {
            fresh |= part != p; /* (a button is lit when the arrow is on it) */
            part = p;
            return 0;
        }
        fresh = 1;
        over = at, part = p;
        return at >= 0 && at < PLACE_BACK ? M_OVER : 0;
    default:
        break;
    }
    if (ev->type != RI_KEY_UP && ev->type != RI_KEY_DOWN && ev->type != RI_KEY_REPEAT)
        return 0;
    return -1;                  /* (not the mouse's) */
}

static int shift;
static int arrives;             /* a page of rows was opened: what is under the arrow is lit at once */
static void new_page(void)
{
    over = -1, part = ALL_OF_IT, fresh = arrives = 1;
    spots_clear();
}
static int key(int *again)
{
    ri_event ev;
    *again = 0;
    while (!stop && ri_poll(&ev)) {
        int m = mouse(&ev);
        if (m > 0) {
            fresh = 1;
            return m;
        }
        if (m == 0)
            continue;
        if (ev.type == RI_KEY_DOWN || ev.type == RI_KEY_UP) {
            int k = ev.code == KEY_LEFTSHIFT ? 1 : ev.code == KEY_RIGHTSHIFT ? 2 : 0;
            if (k) {
                shift = ev.type == RI_KEY_DOWN ? shift | k : shift & ~k;
                continue;
            }
            if (ev.code == KEY_CAPSLOCK && ev.type == RI_KEY_DOWN) {
                shift ^= 4;
                continue;
            }
        }
        int c = 0;
        if (ev.type == RI_KEY_DOWN || ev.type == RI_KEY_REPEAT) {
            c = ev.code == KEY_KPENTER ? KEY_ENTER : ev.code;
            *again = ev.type == RI_KEY_REPEAT;
        }
        if (c) {
            fresh = 1;
            return c;
        }
    }
    if (arrives && !fresh) {    /* (its picture is there) */
        arrives = 0;
        over = pointer_spot(&part);
        if (over >= 0 && over < PLACE_BACK && !wheels) {
            fresh = 1;
            return M_OVER;
        }
    }
    if (over >= 0 && over < PLACE_BACK && (part == LESS || part == MORE) && pointer_again()) {
        int p;
        if (pointer_spot(&p) == over && p == part) {
            *again = fresh = 1;
            return M_CLICK;
        }
    }
    return 0;
}

static void begin(const char *title)
{
    clear();
    spots_clear();
    glow(48, 60, BLUE, 0.7f);
    text(W / 2, 36, 5, title, WHITE, 1);
}
/* For the mouse: what Escape is, and Enter, where a page has nothing else to click on. */
static void ways_out(const char *ok)
{
    if (!pointer_on())
        return;
    int p, at;
    spot(18, 26, font_width("< BACK") * 2 + 24, 34, PLACE_BACK, 0);
    at = pointer_spot(&p);
    text_at(30, 38, 2, "< BACK", at == PLACE_BACK ? WHITE : LIGHT, 1);
    if (ok) {
        int w = font_width(ok) * 3 + 36, x = (W - w) / 2;
        spot(x, H - 92, w, 38, PLACE_OK, 0);
        at = pointer_spot(&p);
        box(x, H - 92, w, 38, at == PLACE_OK ? BLUE : GREY, at == PLACE_OK ? 0.9f : 0.25f);
        text(W / 2, H - 80, 3, ok, at == PLACE_OK ? DARK : LIGHT, 1);
    }
}
/* Shows it, if it is worth it; `every`: seconds until it is, without a key. */
static int time_to_draw(double every)
{
    static double drawn;
    static int always = -1;
    double t = now();
    if (always < 0)
        always = atoi(env("HUB_REDRAW", "0"));
    jobs();
    if (!fresh && !always && t - drawn < every && bright() == 1) {
        if (pointer_moved()) {
            pointer_redraw();
            rv_wait_ready();
            rv_present32(fb);
        } else
            usleep(4000);
        return 0;
    }
    fresh = 0;
    drawn = t;
    return 1;
}
static void show(void)
{
    fade(bright());
    pointer_draw(bright());
    rv_wait_ready();
    rv_present32(fb);
}
static void hint(const char *s, int warn)
{
    if (J.failed)
        s = "THE SETTINGS COULD NOT BE SAVED ON THE DATA DRIVE", warn = 1;
    /* (in two lines on a narrow screen) */
    char t[128];
    size_t half = strlen(s) / 2;
    snprintf(t, sizeof(t), "%s", s);
    if (font_width(t) * 2 > W - 20) {
        while (t[half] && t[half] != ' ')
            half++;
        if (t[half]) {
            text(W / 2, H - 20, 2, t + half + 1, warn ? RED : QUIET, 1);
            t[half] = 0;
        }
    }
    text(W / 2, H - 34, 2, t, warn ? RED : QUIET, 1);
}

static void right(int x, int y, int sc, const char *s, rgb c)
{
    text_at(x - font_width(s) * sc, y, sc, s, c, 1);
}
static void bar(int y, int h, int lit)  /* behind the row that is chosen */
{
    if (lit)
        box((W - WIDE) / 2 - 14, y + 7 - h / 2, WIDE + 28, h, BLUE, 0.18f);
}

/* ---- pages for one thing */

/* Something to read; waits for a key. */
static void message(const char *title, const char *a, const char *b, int warn)
{
    int again;
    for (int k; !stop;) {
        while ((k = key(&again)))
            if (!again && (k == KEY_ENTER || k == KEY_ESC || k == KEY_SPACE || k == KEY_BACKSPACE || k == M_CLICK)) {
                fresh = 1;
                return;
            }
        if (!time_to_draw(1))
            continue;
        begin(title);
        spot(0, 0, W, H, 0, 0);
        text(W / 2, H / 2 - 40, 3, a, warn ? RED : LIGHT, 1);
        typed_at((W - font_width_typed(b) * 3) / 2, H / 2, 3, b, LIGHT, 1);
        hint(pointer_on() ? "CLICK ANYWHERE" : "PRESS ENTER", 0);
        show();
    }
}

/* A list to pick from: up, down, or a letter. `line` draws a row. Which one, or -1. It may change
 * while it is shown: `renew` says how long it is now, and puts *at where that item went. */
typedef void (*draw_line)(int i, int left, int y, int right, int lit);
typedef const char *(*line_name)(int i);
static int pick(const char *title, const char *help, int n, int at, line_name name, draw_line line,
                int (*renew)(int *at))
{
    int again, rows = (H - 150) / ROW_H, from = -1, move, got = -2;
    new_page();
    wheels = 1;
    for (int k; !stop && got == -2;) {
        int was = at, most;
        if (renew)
            n = renew(&at);
        move = at != was || from < 0;
        most = n > rows ? n - rows : 0;
        while (got == -2 && (k = key(&again))) {
            if (k == M_OVER && over < n)
                at = over;
            else if (k == M_CLICK && over < n && !again)
                got = at = over;
            else if ((k == M_CLICK || k == M_DRAG) && over == SCROLLS) {
                from = ((pointer_y() - 88) * n / (rows * ROW_H)) - rows / 2;
                from = from < 0 ? 0 : from > most ? most : from;
            } else if (k == M_WHEEL) {
                int to = from - pointer_wheel() * 3, p, here = pointer_spot(&p);
                to = to < 0 ? 0 : to > most ? most : to;
                if (here >= 0 && here < n)      /* (what is under the arrow now) */
                    at = here + to - from;
                from = to;
            } else if (k >= M_OVER)
                ;
            else if (move = 1, k == KEY_UP)
                at = at ? at - 1 : again ? 0 : n - 1;
            else if (k == KEY_DOWN)
                at = at < n - 1 ? at + 1 : again ? at : 0;
            else if (k == KEY_PAGEUP)
                at = at < rows ? 0 : at - rows;
            else if (k == KEY_PAGEDOWN)
                at = at + rows >= n ? n - 1 : at + rows;
            else if (!again && (k == KEY_ESC || k == KEY_BACKSPACE || k == KEY_LEFT))
                got = -1;
            else if (!again && (k == KEY_ENTER || k == KEY_SPACE))
                got = at;
            else if (name) {    /* a letter: the next one that starts with it */
                static const char row1[] = "QWERTYUIOP", row2[] = "ASDFGHJKL", row3[] = "ZXCVBNM";
                char c = k >= KEY_Q && k <= KEY_P ? row1[k - KEY_Q] : k >= KEY_A && k <= KEY_L ? row2[k - KEY_A]
                       : k >= KEY_Z && k <= KEY_M ? row3[k - KEY_Z] : 0;
                for (int i = 1; c && i <= n; i++)
                    if (name((at + i) % n)[0] == c) {
                        at = (at + i) % n;
                        break;
                    }
            }
        }
        if (move && (!pointer_on() || at < from || at >= from + rows))
            from = at - rows / 2;       /* (with the arrow on it, the list stays where it is) */
        from = from > most ? most : from < 0 ? 0 : from;
        if (got != -2 || !time_to_draw(1))
            continue;
        begin(title);
        for (int i = from; i < n && i < from + rows; i++) {
            int y = 100 + (i - from) * ROW_H, l = (W - WIDE) / 2;
            bar(y, ROW_H, i == at);
            spot(l - 14, y + 7 - ROW_H / 2, WIDE + 28, ROW_H, i, 0);
            if (line)
                line(i, l, y, l + WIDE, i == at);
            else
                text_at(l, y, 3, name(i), i == at ? WHITE : LIGHT, 1);
        }
        if (n > rows) {                 /* where in the list this is */
            int x = (W + WIDE) / 2 + 18, high = rows * ROW_H, size = high * rows / n;
            box(x, 92, 5, high, GREY, 0.3f);
            box(x, 92 + (high - size) * from / most, 5, size, over == SCROLLS && pointer_on() ? BLUE : GREY, 1);
            spot(x - 4, 92, 24, high, SCROLLS, SLIDE);
        }
        ways_out(NULL);
        hint(help, 0);
        show();
    }
    wheels = 0;
    new_page();
    return got == -2 ? -1 : got;
}

/* What a key writes, on a keyboard with US letters; 0: nothing. */
static char letter(int k)
{
    static const struct { short from, to; const char *low, *high; } rows[] = {
        { KEY_1, KEY_EQUAL, "1234567890-=", "!@#$%^&*()_+" }, { KEY_Q, KEY_RIGHTBRACE, "qwertyuiop[]", "QWERTYUIOP{}" },
        { KEY_A, KEY_GRAVE, "asdfghjkl;'`", "ASDFGHJKL:\"~" }, { KEY_BACKSLASH, KEY_SLASH, "\\zxcvbnm,./", "|ZXCVBNM<>?" },
        { KEY_SPACE, KEY_SPACE, " ", " " }, { KEY_KPASTERISK, KEY_KPASTERISK, "*", "*" },
        { KEY_KP7, KEY_KPDOT, "789-456+1230.", "789-456+1230." }, { KEY_KPSLASH, KEY_KPSLASH, "/", "/" } };
    for (size_t i = 0; i < sizeof(rows) / sizeof(rows[0]); i++)
        if (k >= rows[i].from && k <= rows[i].to) {
            char low = rows[i].low[k - rows[i].from];
            int up = (shift & 3) != 0;
            if (isalpha((unsigned char)low))
                up ^= (shift & 4) != 0;
            return up ? rows[i].high[k - rows[i].from] : low;
        }
    return 0;
}

/* A line to type. `check` says what is wrong with it (NULL: nothing). 1: Enter, 0: Escape. */
static int type(const char *title, const char *label, const char *help, char *s, size_t size,
                const char *(*check)(const char *))
{
    const char *wrong = NULL;
    size_t n = strlen(s);
    int again;
    for (int k; !stop;) {
        while ((k = key(&again))) {
            char c = letter(k);
            if (k == KEY_ESC && !again)
                return fresh = 1, 0;
            if (k == KEY_ENTER && !again) {
                wrong = check ? check(s) : NULL;
                if (!wrong)
                    return fresh = 1, 1;
                continue;
            }
            wrong = NULL;
            if (k == KEY_BACKSPACE && n)
                s[--n] = 0;
            else if (k == KEY_DELETE)
                s[n = 0] = 0;
            else if (c && n + 1 < size)
                s[n++] = c, s[n] = 0;
        }
        if (!time_to_draw(0.5))
            continue;
        begin(title);
        typed_at((W - font_width_typed(label) * 3) / 2, H / 2 - 90, 3, label, LIGHT, 1);
        int sc = 5;
        while (sc > 1 && font_width_typed(s) * sc + 60 > W - 80)
            sc--;
        int w = font_width_typed(s) * sc, wide = w + 60 > 480 ? w + 60 : 480, y = H / 2 - 30;
        box((W - wide) / 2, y, wide, 60, GREY, 0.3f);
        int x = typed_at((W - w) / 2, y + 30 - FONT_UP * sc / 2, sc, s, WHITE, 1);
        if ((long)(now() * 2) % 2 == 0)
            box(x + 2, y + 14, 3, 32, BLUE, 1);
        if (wrong)
            text(W / 2, H / 2 + 60, 2, wrong, RED, 1);
        if (shift & 4)
            text(W / 2, H / 2 + 84, 2, "CAPS LOCK IS ON", LIGHT, 1);
        ways_out("OK");
        hint(help, 0);
        show();
    }
    return 0;
}

/* ---- rows of settings */

typedef struct { const char *value, *name; } option;
typedef enum { R_PICK, R_NUMBER, R_COLOUR, R_USER, R_PAGE, R_BACK } kind;
typedef struct {
    kind what;
    const char *label, *hint;
    const char *name, *otherwise;       /* in hub.env */
    const option *options;              /* R_PICK */
    int least, most, step;              /* R_NUMBER */
    const char *unit;                   /* "T": a temperature */
    void (*open)(void);                 /* R_PAGE; it may */
    void (*says)(char *out, size_t n);  /* ...show something */
    int (*here)(void);                  /* only then is it there */
    int net;                            /* hub-net has to know */
    int typed;                          /* `says` in upper and lower case */
    int instead;                        /* never there together with one above it */
} row;

static int fahrenheit(void) { return !strcmp(setting_of("HUB_TEMPERATURE", "C"), "F"); }
static void warmth(char *out, size_t n, float c)
{
    if (c < 0)
        snprintf(out, n, "-");
    else
        snprintf(out, n, "%d" FONT_DEG "%c", (int)(fahrenheit() ? c * 9 / 5 + 32.5f : c + 0.5f), fahrenheit() ? 'F' : 'C');
}

static const option COLOURS[] = {
    { "ff0000", "RED" }, { "ff3000", "FLAME" }, { "ff6a00", "ORANGE" }, { "ffa000", "AMBER" },
    { "ffe000", "YELLOW" }, { "80ff00", "LIME" }, { "00ff00", "GREEN" }, { "00ff80", "MINT" },
    { "00ffff", "CYAN" }, { "0080ff", "SKY" }, { "0000ff", "BLUE" }, { "6000ff", "VIOLET" },
    { "a000ff", "PURPLE" }, { "ff00ff", "MAGENTA" }, { "ff3080", "PINK" }, { "ffffff", "WHITE" },
    { "ffa050", "WARM WHITE" }, { "000000", "DARK" }, { NULL, NULL } };

static int option_at(const option *o, const char *v)
{
    for (int i = 0; o[i].value; i++)
        if (!strcasecmp(o[i].value, v))
            return i;
    return -1;
}
static int options(const option *o)
{
    int n = 0;
    while (o[n].value)
        n++;
    return n;
}

static rgb colour_of(const char *hex)
{
    unsigned r = 0, g = 0, b = 0;
    sscanf(hex, "%2x%2x%2x", &r, &g, &b);
    return (rgb){ (float)r, (float)g, (float)b };
}

static rgb colour_meant(const char *v)  /* (it may be "user1") */
{
    return colour_of(setting_colour(*v ? v : setting_of("HUB_LIGHTS_COLOR", "ff6a00")));
}
static void colour_name(const char *v, char out[64])
{
    int i = option_at(COLOURS, v), own = setting_user_colour(v);
    if (!*v)
        snprintf(out, 64, "LIKE ALL");
    else if (own)
        snprintf(out, 64, "USER %d", own);
    else
        snprintf(out, 64, "%s", i < 0 ? "MY OWN" : COLOURS[i].name);
}

/* Red, green and blue, 0 to 255 each: typed, one by one with the arrows, or with the mouse. All of the
 * case's lights show it meanwhile (HUB_LIGHTS_TRY: only while this is open). */
static void mixer(const char *title, const char *name)
{
    static const char *const names[] = { "RED", "GREEN", "BLUE", "BACK" };
    int c[3], at = 0, again, typing = 0, held = 0, done = 0;
    char hex[8];
    rgb is = colour_of(setting_of(name, USER_COLOUR_FIRST));
    c[0] = (int)is.r, c[1] = (int)is.g, c[2] = (int)is.b;
    snprintf(hex, sizeof(hex), "%02x%02x%02x", c[0], c[1], c[2]);
    change("HUB_LIGHTS_TRY", hex, 0);
    new_page();
    wheels = 1;
    int l = (W - WIDE) / 2, x0 = l + 130, wide = WIDE - 230;
    for (int k; !stop && !done;) {
        while (!done && (k = key(&again))) {
            int was = at, v = at < 3 ? c[at] : 0;
            char d = letter(k);
            held = again ? held + 1 : 0;
            if (k == M_OVER && over < 4)
                at = over;
            else if ((k == M_CLICK || k == M_DRAG) && over < 4) {
                at = over;
                if (part == SLIDE && at < 3)
                    v = (pointer_x() - x0) * 255 / (wide - 1);
                else if (at == 3)
                    done = !again;
            } else if (k == M_WHEEL && at < 3)
                v += pointer_wheel();
            else if (k >= M_OVER)
                ;
            else if (k == KEY_UP)
                at = (at + 3) % 4;
            else if (k == KEY_DOWN || k == KEY_TAB)
                at = (at + 1) % 4;
            else if (k == KEY_LEFT || k == KEY_RIGHT)   /* (held: faster and faster) */
                v += (k == KEY_LEFT ? -1 : 1) * (held > 30 ? 10 : held > 8 ? 4 : 1);
            else if (k == KEY_PAGEUP || k == KEY_PAGEDOWN)
                v += k == KEY_PAGEUP ? 16 : -16;
            else if (at < 3 && d >= '0' && d <= '9') {
                /* (the first one starts a new number, and so does one after three) */
                v = typing && v < 100 ? v * 10 + d - '0' : d - '0';
                typing = 2;
            } else if (at < 3 && k == KEY_BACKSPACE) {
                v /= 10;
                typing = 2;
            } else if (!again && k == KEY_ENTER)
                done = at == 3, at++;           /* (on to the next one) */
            else if (!again && (k == KEY_ESC || k == KEY_BACKSPACE))
                done = 1;
            at = at > 3 ? 3 : at;
            typing = at != was ? 0 : typing == 2 ? 1 : k >= M_OVER ? typing : 0;
            v = v < 0 ? 0 : v > 255 ? 255 : v;
            /* (over a row, the wheel and the slider turn that one) */
            if (at < 3 && (at == was || k == M_CLICK || k == M_DRAG) && v != c[at]) {
                c[at] = v;
                snprintf(hex, sizeof(hex), "%02x%02x%02x", c[0], c[1], c[2]);
                setting_put("HUB_LIGHTS_TRY", hex);
                change(name, hex, 0);
            }
        }
        if (done || !time_to_draw(1))
            continue;
        begin(title);
        char t[16];
        box(W / 2 - 91, 91, 182, 62, GREY, 1);
        box(W / 2 - 90, 92, 180, 60, (rgb){ (float)c[0], (float)c[1], (float)c[2] }, 1);
        snprintf(t, sizeof(t), "#%s", hex);
        text(W / 2, 162, 2, t, QUIET, 1);
        for (int i = 0; i < 4; i++) {
            int y = 208 + i * 44, on = i == at;
            bar(y, ROW_H + 5, on);
            spot(l - 14, y - 11, WIDE + 28, 36, i, 0);
            text_at(l, y, 3, names[i], on ? WHITE : LIGHT, 1);
            if (i == 3)
                continue;
            int to = (wide - 1) * c[i] / 255;
            box(x0, y + 3, wide, 8, GREY, 0.5f);
            box(x0, y + 3, to, 8, (rgb){ i == 0 ? 255.0f : 40, i == 1 ? 220.0f : 40, i == 2 ? 255.0f : 40 }, 1);
            box(x0 + to - 3, y - 2, 7, 18, on ? WHITE : LIGHT, 1);
            spot(x0 - 8, y - 11, wide + 16, 36, i, SLIDE);
            snprintf(t, sizeof(t), "%d", c[i]);
            right(l + WIDE, y, 3, t, on ? WHITE : LIGHT);
            if (on && typing && (long)(now() * 2) % 2 == 0)
                box(l + WIDE + 3, y - 2, 2, 18, BLUE, 1);
        }
        hint(at == 3 ? "" : pointer_on() ? "DRAG IT, TURN THE WHEEL, OR TYPE 0 TO 255" : "TYPE 0 TO 255, OR LEFT AND RIGHT", 0);
        show();
    }
    wheels = 0;
    setting_drop("HUB_LIGHTS_TRY");
    settings_write(file(), file());
    new_page();
}

/* All colours to pick from: "like all" (for one light), the six of one's own, the hub's. */
static int like_all;
static const char *own_mix;             /* (one that was mixed before there were those six) */
static const char *colour_value(int i)
{
    static char t[16];
    int n = options(COLOURS);
    i -= like_all;
    if (i < 0)
        return "";
    if (i >= USER_COLOURS)
        return i < USER_COLOURS + n ? COLOURS[i - USER_COLOURS].value : own_mix;
    snprintf(t, sizeof(t), "user%d", i + 1);
    return t;
}
static void colour_line(int i, int l, int y, int r, int lit)
{
    char t[64];
    const char *v = colour_value(i);
    rgb c = colour_meant(v);
    colour_name(v, t);
    box(l, y - 1, 46, 17, GREY, 1);
    box(l + 1, y, 44, 15, c, 1);
    text_at(l + 64, y, 3, t, lit ? WHITE : LIGHT, 1);
    if (setting_user_colour(v)) {
        snprintf(t, sizeof(t), "%d  %d  %d", (int)c.r, (int)c.g, (int)c.b);
        right(r, y + 2, 2, t, lit ? LIGHT : QUIET);
    }
}
static int colour_list(const row *r, const char *v)     /* how many, if it is `v` now */
{
    static char mix[16];
    like_all = !*r->otherwise;
    own_mix = NULL;
    if (*v && option_at(COLOURS, v) < 0 && !setting_user_colour(v)) {
        snprintf(mix, sizeof(mix), "%.8s", v);
        own_mix = mix;
    }
    return like_all + options(COLOURS) + USER_COLOURS + (own_mix != NULL);
}
static int colour_at(int n, const char *v)
{
    for (int i = 0; i < n; i++)
        if (!strcasecmp(colour_value(i), v))
            return i;
    return 0;
}
static void colours(const row *r)
{
    char v[16], title[64];
    snprintf(v, sizeof(v), "%.8s", setting_of(r->name, r->otherwise));
    int n = colour_list(r, v), i;
    snprintf(title, sizeof(title), "%s", r->label + strspn(r->label, " "));
    i = pick(title, "USER 1 TO 6 ARE YOUR OWN: PICK ONE TO MIX IT", n, colour_at(n, v), NULL, colour_line, NULL);
    if (i < 0)
        return;
    snprintf(v, sizeof(v), "%s", colour_value(i));
    change(r->name, v, r->net);
    int own = setting_user_colour(v);
    if (own) {
        char name[40];
        snprintf(name, sizeof(name), "HUB_LIGHTS_USER_%d", own);
        snprintf(title, sizeof(title), "USER %d", own);
        mixer(title, name);
    } else if (own_mix && i == n - 1)
        mixer(title, r->name);
}

/* What a row's value is called, and for a colour, its colour. */
static void value_text(const row *r, char out[64], rgb *swatch, int *has)
{
    const char *v = r->name ? setting_of(r->name, r->otherwise) : "";
    out[0] = 0;
    *has = 0;
    if (r->says)
        r->says(out, 64);
    else if (r->what == R_PICK) {
        int i = option_at(r->options, v);
        snprintf(out, 64, "%s", i < 0 ? v : r->options[i].name);
    } else if (r->what == R_NUMBER) {
        int n = setting_int(r->name, atoi(r->otherwise));
        if (r->unit[0] == 'T')
            warmth(out, 64, (float)n);
        else
            snprintf(out, 64, "%d%s", n, r->unit);
    } else if (r->what == R_COLOUR) {
        colour_name(v, out);
        *swatch = colour_meant(v);
        *has = 1;
    } else if (r->what == R_USER) {
        *swatch = colour_of(v);
        snprintf(out, 64, "%d  %d  %d", (int)swatch->r, (int)swatch->g, (int)swatch->b);
        *has = 1;
    }
}
static void turn(const row *r, int step)
{
    const char *v = setting_of(r->name, r->otherwise);
    char t[32];
    if (r->what == R_PICK) {
        int n = options(r->options), i = option_at(r->options, v);
        change(r->name, r->options[(i < 0 ? 0 : i + step + n) % n].value, r->net);
    } else if (r->what == R_NUMBER) {
        int was = setting_int(r->name, atoi(r->otherwise)), n = was + step * r->step;
        n = n < r->least ? r->least : n > r->most ? r->most : n;
        snprintf(t, sizeof(t), "%d", n);
        if (n != was)
            change(r->name, t, r->net);
    } else if (r->what == R_COLOUR) {
        snprintf(t, sizeof(t), "%.8s", v);
        int n = colour_list(r, t), i = colour_at(n, t);
        snprintf(t, sizeof(t), "%s", colour_value((i + step + n) % n));
        change(r->name, t, r->net);
    }
}

/* The right side of a row: a box, as wide for all of them, and the value in its middle. What can be turned
 * has a button at each end; what opens a page says so at the right one. */
#define BOX_W (WIDE - 376)              /* (376: the longest name on the left) */
#define BUTTON_W 36
static void button(int x, int y, int h, const char *s, int id, int which, int lit)
{
    int there = lit && pointer_on() && over == id && part == which;
    box(x, y + 7 - h / 2, BUTTON_W, h, lit ? BLUE : GREY, there ? 0.95f : lit ? 0.45f : 0.38f);
    text(x + BUTTON_W / 2, y, 3, s, there ? DARK : lit ? WHITE : LIGHT, 1);
}
static void value_box(const row *x, int id, int y, int high, int lit)
{
    int h = high - 6 < 30 ? high - 6 : 30, x1 = (W + WIDE) / 2, x0 = x1 - BOX_W, has, sc = 3, w, left;
    int turns = x->what == R_PICK || x->what == R_NUMBER || x->what == R_COLOUR;
    int room = BOX_W - 2 * BUTTON_W - 10;
    char t[64];
    rgb swatch, c = lit ? WHITE : LIGHT;
    value_text(x, t, &swatch, &has);
    if (turns) {
        button(x0, y, h, "<", id, LESS, lit);
        button(x1 - BUTTON_W, y, h, ">", id, MORE, lit);
        spot(x0, y + 7 - high / 2, BUTTON_W, high, id, LESS);
        spot(x1 - BUTTON_W, y + 7 - high / 2, BUTTON_W, high, id, MORE);
        box(x0 + BUTTON_W + 2, y + 7 - h / 2, BOX_W - 2 * BUTTON_W - 4, h, lit ? BLUE : GREY, 0.22f);
    } else {
        box(x0, y + 7 - h / 2, BOX_W, h, lit ? BLUE : GREY, 0.22f);
        text(x1 - BUTTON_W / 2, y, 3, ">", lit ? BLUE : GREY, 1);
    }
    if (has) {                          /* (always at the same place, whatever is beside it) */
        box(x0 + BUTTON_W + 10, y - 1, 32, 17, GREY, 1);
        box(x0 + BUTTON_W + 11, y, 30, 15, swatch, 1);
        room -= 2 * 42;
    }
    do
        w = (x->typed ? font_width_typed(t) : font_width(t)) * sc;
    while (w > room && --sc);
    sc = sc ? sc : 1;
    y += (3 - sc) * FONT_UP / 2;
    left = (x0 + x1 - w) / 2;
    if (x->what == R_USER) {            /* (three numbers, each in a column of its own) */
        const int n[3] = { (int)swatch.r, (int)swatch.g, (int)swatch.b };
        for (int i = 0; i < 3; i++) {
            snprintf(t, sizeof(t), "%d", n[i]);
            right((x0 + x1) / 2 + sc * (9 + (i - 1) * 25), y, sc, t, c);
        }
    } else if (x->typed)
        typed_at(left, y, sc, t, c, 1);
    else
        text_at(left, y, sc, t, c, 1);
}

static void rows(const char *title, const row *r, int n, void (*live)(char *out, size_t size))
{
    int at = 0, again, most = 0;        /* most: that can be there at once. Their places never change */
    for (int i = 0; i < n; i++)
        most += !r[i].instead;
    new_page();
    for (int k; !stop;) {
        int seen[24], m = 0, y0, high, lit = 0;
        for (int i = 0; i < n; i++)
            if (!r[i].here || r[i].here())
                seen[m++] = i;
        for (int i = 0; i < m; i++)
            if (seen[i] <= at)
                lit = i;        /* (one that was lit may be gone) */
        at = seen[lit];
        if ((k = key(&again))) {
            if (k == M_OVER || k == M_CLICK)
                at = over;
            const row *x = &r[at];
            int adjusts = x->what == R_PICK || x->what == R_NUMBER || x->what == R_COLOUR;
            if (k == M_CLICK && adjusts && part)
                turn(x, part);
            else if (k == M_OVER)
                ;
            else if (k == KEY_UP)
                at = seen[lit ? lit - 1 : again ? 0 : m - 1];
            else if (k == KEY_DOWN)
                at = seen[lit < m - 1 ? lit + 1 : again ? lit : 0];
            else if ((k == KEY_LEFT || k == KEY_RIGHT) && adjusts)
                turn(x, k == KEY_LEFT ? -1 : 1);
            else if (!again && (k == KEY_ESC || k == KEY_BACKSPACE))
                break;
            else if (!again && (k == KEY_ENTER || k == KEY_SPACE || k == KEY_RIGHT || k == M_CLICK)) {
                if (x->what == R_BACK && k != KEY_RIGHT)
                    break;
                if (x->what == R_PAGE)
                    x->open(), new_page();
                else if (x->what == R_COLOUR)
                    colours(x);
                else if (x->what == R_USER)
                    mixer(x->label, x->name);
                else if (x->what == R_PICK)
                    turn(x, 1);
            }
            continue;
        }
        if (!time_to_draw(1))
            continue;
        begin(title);
        high = (H - 170) / most < 42 ? (H - 170) / most : 42;
        y0 = 100 + (H - 170 - high * most) / 4;
        for (int i = 0; i < m; i++) {
            const row *x = &r[seen[i]];
            int y = y0 + i * high, l = (W - WIDE) / 2, on = i == lit;
            bar(y, high < 36 ? high : 36, on);
            spot(l - 14, y + 7 - high / 2, WIDE + 28, high, seen[i], ALL_OF_IT);
            text_at(l, y, 3, x->label, on ? WHITE : LIGHT, 1);
            if (x->what != R_BACK)
                value_box(x, seen[i], y, high, on);
        }
        if (live) {
            char t[128] = "";
            live(t, sizeof(t));
            text(W / 2, H - 60, font_width(t) * 2 > W - 20 ? 1 : 2, t, LIGHT, 1);
        }
        hint(r[at].hint ? r[at].hint : "", 0);
        show();
    }
    new_page();
}

/* ---- cooling */

static int four_wires(void) { return setting_int("HUB_CASE_FANS_WIRES", 2) == 4; }
static int two_wires(void) { return !four_wires(); }
static void cooling_now(char *out, size_t n)
{
    float cpu, ssd;
    char c[16], s[16], d[80], p[100];
    int k, pwm = -1, rpm = -1, cases = -1, rear = -1;
    sensors_warmth(&cpu, &ssd);
    warmth(c, sizeof(c), cpu);
    warmth(s, sizeof(s), ssd);
    if (!sensors_named("pwmfan", FAN_COOLER, d, sizeof(d))) {
        snprintf(p, sizeof(p), "%s/pwm1", d);
        pwm = sensors_number(p);
        snprintf(p, sizeof(p), "%s/fan1_input", d);
        rpm = sensors_number(p);
    }
    if (four_wires() && !sensors_named("pwmfan", FAN_REAR, d, sizeof(d))) {
        snprintf(p, sizeof(p), "%s/pwm1", d);
        rear = sensors_number(p);
    } else if (!sensors_named("gpio_fan", NULL, d, sizeof(d))) {
        snprintf(p, sizeof(p), "%s/pwm1", d);
        cases = sensors_number(p);
    }
    k = snprintf(out, n, "NOW: PROCESSOR %s", c);
    if (ssd >= 0)
        k += snprintf(out + k, n - (size_t)k, "   SSD %s", s);
    if (pwm >= 0)
        k += snprintf(out + k, n - (size_t)k, "   COOLER %d%%, %d RPM", (pwm * 100 + 127) / 255, rpm < 0 ? 0 : rpm);
    if (rear >= 0)
        snprintf(out + k, n - (size_t)k, "   CASE FANS %d%%", (rear * 100 + 127) / 255);
    else if (cases >= 0)
        snprintf(out + k, n - (size_t)k, "   CASE FANS %s", cases ? "ON" : "OFF");
}

static const option YES_NO[] = { { "0", "NO" }, { "1", "YES" }, { NULL, NULL } },
    ON_OFF[] = { { "0", "OFF" }, { "1", "ON" }, { NULL, NULL } },
    FAN[] = { { "auto", "BY TEMPERATURE" }, { "0", "OFF" }, { "20", "20%" }, { "30", "30%" }, { "40", "40%" },
              { "50", "50%" }, { "60", "60%" }, { "70", "70%" }, { "80", "80%" }, { "90", "90%" },
              { "100", "FULL" }, { NULL, NULL } },
    WIRES[] = { { "2", "2 WIRES: ON OR OFF" }, { "4", "4 WIRES: ANY SPEED" }, { NULL, NULL } },
    CASES[] = { { "auto", "BY TEMPERATURE" }, { "off", "OFF" }, { "on", "ON" }, { NULL, NULL } };
static int fan_auto(void) { return !strcmp(setting_of("HUB_FAN", "auto"), "auto"); }
static int cases_auto(void) { return two_wires() && !strcmp(setting_of("HUB_CASE_FANS", "auto"), "auto"); }
static int rear_auto(void) { return four_wires() && !strcmp(setting_of("HUB_CASE_FANS_SPEED", "auto"), "auto"); }
static int any_auto(void) { return fan_auto() || cases_auto() || rear_auto(); }

/* Where one is, for the front of the case: it shows the clock, or the machine, while one sets them. */
static void tell(const char *where)
{
    const char *path = env("HUB_NOW", NULL);
    FILE *f = path ? fopen(path, "w") : NULL;
    if (!f)
        return;
    fprintf(f, "menu settings-%s\n", where);
    fclose(f);
}

static void cooling(void)
{
    static const row r[] = {
        { R_PICK, "COOLER'S FAN", "WHEN IT GETS REALLY HOT ALL FANS RUN AT FULL SPEED, WHATEVER IS SET",
          "HUB_FAN", "auto", .options = FAN },
        { R_NUMBER, "  STARTS AT", "IT STOPS AGAIN A LITTLE BELOW", "HUB_FAN_FROM", "50", .least = 30, .most = 70, .step = 1,
          .unit = "T", .here = fan_auto },
        { R_NUMBER, "  FULL SPEED AT", "IN BETWEEN IT GETS FASTER BIT BY BIT", "HUB_FAN_FULL", "75", .least = 40, .most = 75,
          .step = 1, .unit = "T", .here = fan_auto },
        { R_NUMBER, "  SLOWEST", "BELOW 30% IT MAY NOT START TURNING", "HUB_FAN_LEAST", "30", .least = 20, .most = 100,
          .step = 5, .unit = "%", .here = fan_auto },
        { R_PICK, "CASE FAN TYPE", "2: THE ONES THAT CAME WITH THE CASE. 4: PWM FANS, SIGNAL ON GPIO 18",
          "HUB_CASE_FANS_WIRES", "2", .options = WIRES },
        { R_PICK, "CASE FANS", "THE TWO IN THE CASE, ALWAYS TOGETHER", "HUB_CASE_FANS", "auto", .options = CASES, .here = two_wires, .instead = 1 },
        { R_PICK, "CASE FANS", "THE TWO IN THE CASE, ALWAYS TOGETHER", "HUB_CASE_FANS_SPEED", "auto", .options = FAN,
          .here = four_wires },
        { R_NUMBER, "  START AT", "THEY STOP AGAIN A LITTLE BELOW", "HUB_CASE_FANS_FROM", "45", .least = 30, .most = 70, .step = 1,
          .unit = "T", .here = rear_auto },
        { R_NUMBER, "  FULL SPEED AT", "IN BETWEEN THEY GET FASTER BIT BY BIT", "HUB_CASE_FANS_FULL", "70", .least = 40, .most = 75,
          .step = 1, .unit = "T", .here = rear_auto },
        { R_NUMBER, "  SLOWEST", "MOST PWM FANS NEED 20% TO KEEP TURNING", "HUB_CASE_FANS_LEAST", "20", .least = 20, .most = 100,
          .step = 5, .unit = "%", .here = rear_auto },
        { R_NUMBER, "  START AT", "THEY STOP AGAIN A LITTLE BELOW", "HUB_CASE_FANS_AT", "60", .least = 30, .most = 75, .step = 1,
          .unit = "T", .here = cases_auto, .instead = 1 },
        { R_PICK, "SSD COUNTS TOO", "A WARM SSD STARTS THE FANS AS WELL", "HUB_FAN_SSD", "1", .options = YES_NO, .here = any_auto },
        { .what = R_BACK, .label = "BACK" } };
    tell("cool");
    rows("COOLING", r, COUNT(r), cooling_now);
    tell("open");
    keep();
}

/* ---- lights */

static const option STYLES[] = { { "game", "THE GAME'S COLOR" }, { "still", "STILL" }, { "breathe", "BREATHING" },
        { "flow", "FLOWING" }, { "rainbow", "RAINBOW" }, { "temperature", "TEMPERATURE" }, { NULL, NULL } },
    PLAYING[] = { { "still", "HOLD STILL" }, { "moving", "GO ON" }, { "off", "GO DARK" }, { NULL, NULL } };
static int own_colours(void)
{
    const char *s = setting_of("HUB_LIGHTS_STYLE", "game");
    return !strcmp(s, "still") || !strcmp(s, "breathe") || !strcmp(s, "flow");
}
static int lights_move(void)
{
    const char *s = setting_of("HUB_LIGHTS_STYLE", "game");
    return strcmp(s, "still") && strcmp(s, "temperature");
}

static void user_colours(void)
{
#define USER(n) { R_USER, "USER " #n, "ENTER: RED, GREEN, BLUE, 0 TO 255. THE CASE SHOWS IT", .name = "HUB_LIGHTS_USER_" #n, \
                  .otherwise = USER_COLOUR_FIRST }
    static const row r[] = { USER(1), USER(2), USER(3), USER(4), USER(5), USER(6), { .what = R_BACK, .label = "BACK" } };
    rows("USER COLORS", r, COUNT(r), NULL);
}

static void user_says(char *out, size_t n) { snprintf(out, n, "EDIT"); }

static void lights(void)
{
#define PICK_COLOUR "LEFT AND RIGHT, OR ENTER FOR ALL OF THEM"
    static const row r[] = {
        { R_NUMBER, "BRIGHTNESS", "0 TURNS THEM OFF", "HUB_LIGHTS", "40", .least = 0, .most = 100, .step = 5, .unit = "%" },
        { R_PICK, "SHOW", "THE CASE SHOWS IT WHILE YOU CHANGE IT", "HUB_LIGHTS_STYLE", "game", .options = STYLES },
        { R_COLOUR, "COLOR", PICK_COLOUR, "HUB_LIGHTS_COLOR", "ff6a00", .here = own_colours },
        { R_COLOUR, "  LIGHT 1", PICK_COLOUR, "HUB_LIGHT_1", "", .here = own_colours },
        { R_COLOUR, "  LIGHT 2", PICK_COLOUR, "HUB_LIGHT_2", "", .here = own_colours },
        { R_COLOUR, "  LIGHT 3", PICK_COLOUR, "HUB_LIGHT_3", "", .here = own_colours },
        { R_COLOUR, "  LIGHT 4", PICK_COLOUR, "HUB_LIGHT_4", "", .here = own_colours },
        { R_PAGE, "USER COLORS", "SIX OF YOUR OWN, FOR STILL, BREATHING AND FLOWING", .open = user_colours, .says = user_says },
        { R_NUMBER, "SPEED", "HOW FAST THEY MOVE", "HUB_LIGHTS_SPEED", "50", .least = 5, .most = 100, .step = 5, .unit = "%",
          .here = lights_move },
        { R_PICK, "WHILE PLAYING", "HOLDING STILL COSTS THE GAME NOTHING AT ALL", "HUB_LIGHTS_GAMES", "still", .options = PLAYING },
        { R_PICK, "FLASH WHEN HURT", "RED, FOR A MOMENT", "HUB_LIGHTS_FLASH", "1", .options = YES_NO },
        { R_NUMBER, "HOW MANY", "THE CASE HAS 4. MORE CAN BE CONNECTED TO ITS RGB OUT", "HUB_LIGHTS_COUNT", "4", .least = 4,
          .most = 64, .step = 1, .unit = "" },
        { .what = R_BACK, .label = "BACK" } };
    rows("LIGHTS", r, COUNT(r), NULL);
    keep();
}

/* ---- the front screen, and the button */

static int front_on(void) { return setting_int("HUB_SCREEN", 1); }
static void front(void)
{
    static const option sleep[] = { { "0", "NEVER" }, { "1", "1 MINUTE" }, { "2", "2 MINUTES" }, { "5", "5 MINUTES" },
            { "10", "10 MINUTES" }, { "20", "20 MINUTES" }, { "30", "30 MINUTES" }, { "60", "1 HOUR" }, { NULL, NULL } },
        shows[] = { { "game", "THE GAME" }, { "machine", "THE STATS" }, { "clock", "THE CLOCK" }, { NULL, NULL } },
        stats[] = { { "lines", "LINES" }, { "dials", "DIALS" }, { "meters", "METERS" }, { "graph", "GRAPH" }, { "board", "BOARD" },
            { NULL, NULL } },
        units[] = { { "C", FONT_DEG "C" }, { "F", FONT_DEG "F" }, { NULL, NULL } },
        hold[] = { { "1000", "1 SECOND" }, { "2000", "2 SECONDS" }, { "3000", "3 SECONDS" }, { "5000", "5 SECONDS" }, { NULL, NULL } };
    static const row r[] = {
        { R_PICK, "FRONT SCREEN", NULL, "HUB_SCREEN", "1", .options = ON_OFF },
        { R_NUMBER, "BRIGHTNESS", "IT DIMS AFTER A MINUTE WITHOUT A CHANGE: THESE SCREENS BURN IN", "HUB_SCREEN_BRIGHTNESS", "80",
          .least = 5, .most = 100, .step = 5, .unit = "%", .here = front_on },
        { R_PICK, "UPSIDE DOWN", NULL, "HUB_SCREEN_FLIP", "0", .options = YES_NO, .here = front_on },
        { R_PICK, "STATS", "THE FRONT SCREEN SHOWS EACH WHILE YOU CHOOSE", "HUB_SCREEN_STATS", "lines", .options = stats,
          .here = front_on },
        { R_PICK, "WHILE PLAYING", "THE POWER BUTTON, PRESSED SHORTLY, SHOWS THE OTHERS", "HUB_SCREEN_GAMES", "game", .options = shows,
          .here = front_on },
        { R_PICK, "GOES DARK AFTER", "IN THE MENU, THE LIGHTS AS WELL. THE POWER BUTTON WAKES THEM", "HUB_SCREEN_SLEEP", "10", .options = sleep },
        { R_PICK, "TEMPERATURES IN", NULL, "HUB_TEMPERATURE", "C", .options = units },
        { R_PICK, "SHUT DOWN AFTER", "HOLDING THE CASE'S POWER BUTTON FOR THIS LONG", "HUB_HOLD_MS", "2000", .options = hold },
        { .what = R_BACK, .label = "BACK" } };
    tell("front");
    rows("FRONT SCREEN", r, COUNT(r), NULL);
    tell("open");
    keep();
}

/* ---- the mouse */

static void mouse_live(char *out, size_t n)
{
    int hz = ri_mouse_hz();
    if (hz)
        snprintf(out, n, "YOUR MOUSE REPORTS %d TIMES A SECOND", hz);
    else
        snprintf(out, n, "MOVE IT TO SEE HOW OFTEN IT REPORTS");
}
static void mouse_page(void)
{
    static const row r[] = {
        { R_NUMBER, "POINTER SPEED", "IN THE HUB'S MENUS. EACH GAME HAS A SPEED OF ITS OWN", "HUB_POINTER_SPEED", "50", .least = 10,
          .most = 300, .step = 5, .unit = "%" },
        { R_PICK, "LEFT-HANDED", "THE RIGHT BUTTON CLICKS, THE LEFT ONE GOES BACK. IN THE HUB'S MENUS", "HUB_MOUSE_LEFT", "0", .options = YES_NO },
        { .what = R_BACK, .label = "BACK" } };
    rows("MOUSE", r, COUNT(r), mouse_live);
    keep();
}
static void mouse_says(char *out, size_t n) { snprintf(out, n, "%d%%", setting_int("HUB_POINTER_SPEED", 50)); }

/* ---- the clock */

static const char *zone_name(int i) { return ZONES[i].name; }
static int zone_at(void)
{
    const char *z = setting_of("HUB_TZ", "UTC0");
    for (int i = 0; i < COUNT(ZONES); i++)
        if (!strcmp(ZONES[i].value, z))
            return i;
    return -1;
}
static void use_zone(void)
{
    setenv("TZ", setting_of("HUB_TZ", "UTC0"), 1);
    tzset();
}
static void clock_now(char *out, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    if (tm.tm_year < 120)       /* (it was never set) */
        snprintf(out, n, "NOT SET");
    else
        strftime(out, n, setting_int("HUB_CLOCK_12", 0) ? "%-I:%M %p" : "%H:%M", &tm);
}
static void zone_says(char *out, size_t n)
{
    int i = zone_at();
    snprintf(out, n, "%.*s", i < 0 ? 20 : (int)strcspn(ZONES[i].name, ":,"), i < 0 ? setting_of("HUB_TZ", "UTC") : ZONES[i].name);
}
static void zone_page(void)
{
    int i = zone_at();
    i = pick("TIME ZONE", "PRESS A LETTER TO JUMP TO IT. SUMMER TIME COMES BY ITSELF", COUNT(ZONES), i < 0 ? 0 : i, zone_name, NULL, NULL);
    if (i >= 0)
        change("HUB_TZ", ZONES[i].value, 0);
    use_zone();
}
static void clock_live(char *out, size_t n)
{
    char t[32];
    clock_now(t, sizeof(t));
    snprintf(out, n, "IT IS %s", t);
}
static void clock_page(void)
{
    static const option hours[] = { { "0", "24 HOURS" }, { "1", "12 HOURS, AM/PM" }, { NULL, NULL } };
    static const row r[] = {
        { R_PAGE, "TIME ZONE", NULL, .open = zone_page, .says = zone_says },
        { R_PICK, "SHOWN WITH", "HERE, AND ON THE FRONT SCREEN", "HUB_CLOCK_12", "0", .options = hours },
        { R_PICK, "SET FROM THE INTERNET", "ONCE, WHEN THERE IS A NETWORK", "HUB_CLOCK_NET", "1", .options = YES_NO, .net = 1 },
        { .what = R_BACK, .label = "BACK" } };
    tell("clock");
    rows("CLOCK", r, COUNT(r), clock_live);
    tell("open");
    keep();
}

/* ---- network */

static const char *const IFS[] = { "eth0", "wlan0" }, *const WHICH[] = { "CABLE", "WIFI" };

static int address_of(int k, char *out, size_t n)       /* "192.168.1.20/24"; 0: it has one */
{
    struct ifaddrs *all, *i;
    int found = -1;
    if (getifaddrs(&all))
        return -1;
    for (i = all; i && found; i = i->ifa_next)
        if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && !strcmp(i->ifa_name, IFS[k])) {
            char a[INET_ADDRSTRLEN];
            uint32_t mask = i->ifa_netmask ? ntohl(((struct sockaddr_in *)(void *)i->ifa_netmask)->sin_addr.s_addr) : 0;
            inet_ntop(AF_INET, &((struct sockaddr_in *)(void *)i->ifa_addr)->sin_addr, a, sizeof(a));
            if (strncmp(a, "169.254.", 8)) {    /* (that one it made up itself) */
                snprintf(out, n, "%s/%d", a, __builtin_popcount(mask));
                found = 0;
            }
        }
    freeifaddrs(all);
    return found;
}
static int carrier(int k)
{
    char p[128];
    snprintf(p, sizeof(p), "%s/class/net/%s/carrier", sensors_sys(), IFS[k]);
    return sensors_number(p) == 1;
}
static const char *name_of(int k, const char *what)     /* "HUB_WIFI_ADDRESS" */
{
    static char t[2][40];
    static int i;
    i ^= 1;
    snprintf(t[i], sizeof(t[i]), "HUB_%s%s", WHICH[k], what);
    return t[i];
}
static int net_on(int k) { return setting_int(name_of(k, ""), k == 0); }
static int cable_on(void) { return net_on(0); }
static int wifi_on(void) { return net_on(1); }

static void address_says(int k, char *out, size_t n)
{
    if (!carrier(k))
        snprintf(out, n, k ? "NOT CONNECTED" : "NOT PLUGGED IN");
    else if (address_of(k, out, n))
        snprintf(out, n, "WAITING FOR ONE");
    else
        out[strcspn(out, "/")] = 0;
}
static void cable_says(char *out, size_t n) { address_says(0, out, n); }
static void wifi_address_says(char *out, size_t n) { address_says(1, out, n); }

/* "192.168.1.20/24"; the "/24" may be missing */
static const char *check_address(const char *s)
{
    char a[40];
    struct in_addr in;
    const char *bits = strchr(s, '/');
    if (!*s)
        return NULL;
    snprintf(a, sizeof(a), "%.*s", (int)strcspn(s, "/"), s);
    if (inet_pton(AF_INET, a, &in) != 1 || (bits && (atoi(bits + 1) < 1 || atoi(bits + 1) > 30)))
        return "FOUR NUMBERS WITH DOTS, LIKE 192.168.1.50";
    return NULL;
}
static const char *check_router(const char *s)
{
    return strchr(s, '/') ? "FOUR NUMBERS WITH DOTS, LIKE 192.168.1.1" : check_address(s);
}
static const char *check_servers(const char *s)
{
    char t[100], *save = NULL;
    const char *wrong = NULL;
    snprintf(t, sizeof(t), "%s", s);
    for (char *a = strtok_r(t, ", ", &save); a && !wrong; a = strtok_r(NULL, ", ", &save))
        wrong = check_router(a);
    return strchr(s, ' ') ? "SEVERAL: WITH A COMMA, WITHOUT A SPACE" : wrong;
}

static void router_now(int k, char *out, size_t n)      /* the way out, from the kernel's table */
{
    char l[256], name[32];
    unsigned to, via;
    FILE *f = fopen("/proc/net/route", "r");
    out[0] = 0;
    while (f && fgets(l, sizeof(l), f))
        if (sscanf(l, "%31s %x %x", name, &to, &via) == 3 && !strcmp(name, IFS[k]) && !to && via) {
            struct in_addr in = { .s_addr = via };
            snprintf(out, n, "%s", inet_ntoa(in));
        }
    if (f)
        fclose(f);
}

static int side;        /* which one the page is about: 0 cable, 1 Wi-Fi */
static int is_fixed(void) { return *setting_of(name_of(side, "_ADDRESS"), "") != 0; }
static void fixed_says(char *out, size_t n) { snprintf(out, n, "%s", setting_of(name_of(side, "_ADDRESS"), "FROM THE ROUTER")); }
static void router_says(char *out, size_t n) { snprintf(out, n, "%s", setting_of(name_of(side, "_ROUTER"), "NONE")); }
static void servers_says(char *out, size_t n) { snprintf(out, n, "%s", setting_of(name_of(side, "_DNS"), "NONE")); }

static void fixed_page(void)
{
    char a[40], r[40];
    snprintf(a, sizeof(a), "%s", setting_of(name_of(side, "_ADDRESS"), ""));
    if (!a[0] && address_of(side, a, sizeof(a)))
        a[0] = 0;               /* (to start with: the one it has) */
    if (!type("ADDRESS", "THE HUB'S ADDRESS", "DELETE CLEARS IT. EMPTY: THE ROUTER GIVES ONE", a, sizeof(a), check_address))
        return;
    if (a[0] && !*setting_of(name_of(side, "_ROUTER"), "")) {
        router_now(side, r, sizeof(r));
        change(name_of(side, "_ROUTER"), r, 1);
        if (!*setting_of(name_of(side, "_DNS"), ""))
            change(name_of(side, "_DNS"), r, 1);
    }
    change(name_of(side, "_ADDRESS"), a, 1);
}
static void router_page(void)
{
    char a[40];
    snprintf(a, sizeof(a), "%s", setting_of(name_of(side, "_ROUTER"), ""));
    if (type("ROUTER", "THE ROUTER'S ADDRESS", "THE WAY TO THE INTERNET", a, sizeof(a), check_router))
        change(name_of(side, "_ROUTER"), a, 1);
}
static void servers_page(void)
{
    char a[100];
    snprintf(a, sizeof(a), "%s", setting_of(name_of(side, "_DNS"), ""));
    if (type("NAME SERVERS", "NAME SERVERS (DNS)", "MOSTLY THE ROUTER'S ADDRESS. SEVERAL: WITH COMMAS", a, sizeof(a), check_servers))
        change(name_of(side, "_DNS"), a, 1);
}
static void address_now(char *out, size_t n)
{
    char a[40];
    if (carrier(side) && !address_of(side, a, sizeof(a)))
        snprintf(out, n, "NOW: %s", a);
    else
        snprintf(out, n, "NOW: NONE");
}
static void address_page(int k)
{
    static const row r[] = {
        { R_PAGE, "ADDRESS", "ENTER: TYPE ONE THAT STAYS", .open = fixed_page, .says = fixed_says },
        { R_PAGE, "ROUTER", NULL, .open = router_page, .says = router_says, .here = is_fixed },
        { R_PAGE, "NAME SERVERS", NULL, .open = servers_page, .says = servers_says, .here = is_fixed },
        { .what = R_BACK, .label = "BACK" } };
    side = k;
    rows(k ? "WI-FI'S ADDRESS" : "CABLE'S ADDRESS", r, COUNT(r), address_now);
}
static void cable_address(void) { address_page(0); }
static void wifi_address(void) { address_page(1); }

static const char *country_name(int i) { return COUNTRIES[i].name; }
static void country_says(char *out, size_t n)
{
    const char *c = setting_of("HUB_WIFI_COUNTRY", "");
    snprintf(out, n, "%s", *c ? c : "NOT SET");
    for (int i = 0; i < COUNT(COUNTRIES); i++)
        if (!strcasecmp(COUNTRIES[i].value, c))
            snprintf(out, n, "%s", COUNTRIES[i].name);
}
static void country_page(void)
{
    const char *c = setting_of("HUB_WIFI_COUNTRY", "US");
    int at = 0;
    for (int i = 0; i < COUNT(COUNTRIES); i++)
        if (!strcasecmp(COUNTRIES[i].value, c))
            at = i;
    at = pick("WHERE ARE YOU?", "EACH COUNTRY HAS WI-FI CHANNELS OF ITS OWN. PRESS A LETTER TO JUMP TO IT", COUNT(COUNTRIES), at,
              country_name, NULL, NULL);
    if (at >= 0)
        change("HUB_WIFI_COUNTRY", COUNTRIES[at].value, 1);
}

/* Waits for something, with a picture; Escape gives up. 1: `done` said yes; -1: it said no; 0: gave up. */
static int wait_for(const char *title, const char *a, const char *b, int (*done)(void), double most)
{
    double from = now();
    int again, is = 0;
    for (int k; !stop && now() - from < most;) {
        while ((k = key(&again)))
            if (k == KEY_ESC && !again)
                return fresh = 1, 0;
        if ((is = done()))
            return fresh = 1, is;
        if (!time_to_draw(0.4))
            continue;
        begin(title);
        text(W / 2, H / 2 - 50, 3, a, LIGHT, 1);
        typed_at((W - font_width_typed(b) * 4) / 2, H / 2 - 10, 4, b, WHITE, 1);
        for (int i = 0; i < 3; i++)
            box(W / 2 - 33 + i * 28, H / 2 + 60, 10, 10, BLUE, (long)(now() * 2.5) % 3 == i ? 1 : 0.25f);
        ways_out(NULL);
        hint("ESC: STOP", 0);
        show();
    }
    fresh = 1;
    return is;
}

static wifi_net nets[64];
static int n_nets;
static int wifi_ready(void) { return !busy() && wifi_open() == 0; }
static int address_here(void)
{
    char a[40];
    return !busy() && address_of(1, a, sizeof(a)) == 0;
}
static int join_done(void)
{
    static join_state last;
    last = wifi_join_state();
    return last == JOIN_WAITS ? 0 : last == JOIN_DONE ? 1 : -(int)last;
}

static const wifi_net *asked;
static const char *check_password(const char *s)
{
    return wifi_password_fits(asked, s) ? NULL : asked->keys & KEY_PSK ? "A WI-FI PASSWORD HAS 8 TO 63 LETTERS" : "IT NEEDS ONE";
}

/* Connects to it, asking for the password as often as it takes. */
static void join(const wifi_net *n)
{
    char pass[130] = "", a[40];
    asked = n;
    for (;;) {
        if (n->known < 0 && n->lock == LOCK_PASSWORD &&
            !type("PASSWORD", n->name, "ENTER: CONNECT   ESC: BACK   (KEYS AS ON A US KEYBOARD)", pass, sizeof(pass), check_password))
            return;
        int is = wifi_join(n, n->known < 0 ? pass : NULL) ? -JOIN_FAILED
               : wait_for("WI-FI", "CONNECTING TO", n->name, join_done, 75);
        if (stop)
            return;
        wifi_join_end(is == 1);
        J.report = is != 1;     /* (what happened: wifi-log.txt) */
        if (is == 1)
            break;
        if (is == 0)
            return;             /* (gave up) */
        message("WI-FI", is == -JOIN_PASSWORD ? "THAT ISN'T ITS PASSWORD" : is == -JOIN_NOT_THERE ? (n->hidden ? "NOTHING HERE HAS THAT NAME" : "IT ISN'T THERE ANY MORE")
                         : n->lock == LOCK_PASSWORD ? "IT DIDN'T WORK. IS THE PASSWORD RIGHT?" : "IT DIDN'T WORK", n->name, 1);
        if (n->known >= 0 || n->lock != LOCK_PASSWORD)
            return;
    }
    J.joined = 1;
    J.unsaved = 1;
    keep();
    if (wait_for("WI-FI", "CONNECTED. WAITING FOR AN ADDRESS", n->name, address_here, 20) == 1 && !address_of(1, a, sizeof(a))) {
        a[strcspn(a, "/")] = 0;
        message("WI-FI", "CONNECTED. THE HUB'S ADDRESS:", a, 0);
    } else if (!stop)
        message("WI-FI", "CONNECTED, BUT NO ADDRESS FROM THE ROUTER YET", n->name, 1);
}

static void net_line(int i, int l, int y, int r, int lit)
{
    rgb c = lit ? WHITE : LIGHT;
    if (i >= n_nets) {
        text_at(l, y, 3, i == n_nets ? "ONE THAT HIDES ITS NAME" : "BACK", c, 1);
        return;
    }
    const wifi_net *n = &nets[i];
    int bars = n->dbm > -55 ? 4 : n->dbm > -65 ? 3 : n->dbm > -75 ? 2 : 1;
    typed_at(l, y, font_width_typed(n->name) * 3 > r - l - 270 ? 2 : 3, n->name, c, 1);
    for (int b = 0; b < 4; b++)
        box(r - 40 + b * 10, y + 11 - b * 4, 7, 4 + b * 4, b < bars ? c : GREY, b < bars ? 1 : 0.4f);
    right(r - 60, y + 2, 2, n->current ? "CONNECTED" : n->known >= 0 ? "KNOWN" : n->lock == LOCK_OTHER ? "NOT POSSIBLE HERE"
                            : n->lock == LOCK_NONE ? "OPEN" : "PASSWORD", n->current ? BLUE : QUIET);
}

static const char *known_line(int i)
{
    static const char *const s[] = { "CONNECT", "FORGET IT", "BACK" };
    return s[i];
}

/* Looks again all the time while the list is open; the one that is lit stays lit. */
static double looked, listed;
static int nets_now(int *at)
{
    char lit[65] = "";
    int was = n_nets, end = *at - n_nets;
    if (now() - looked >= 10) {
        looked = now();
        wifi_look();
    }
    if (now() - listed < 1.5)
        return n_nets + 2;
    listed = now();
    if (*at < n_nets)
        strcpy(lit, nets[*at].hex);
    n_nets = wifi_list(nets, COUNT(nets));
    fresh = 1;
    if (end >= 0)               /* (on one of the two below; but not because there was nothing else) */
        *at = was ? n_nets + end : 0;
    else {
        for (int i = 0; i < n_nets; i++)
            if (!strcmp(nets[i].hex, lit))
                *at = i;
        *at = *at < n_nets ? *at : n_nets ? n_nets - 1 : 0;
    }
    return n_nets + 2;
}
static int nets_seen(void)
{
    int at = 0;
    if (now() - looked < 1)
        return 0;
    nets_now(&at);
    return n_nets > 0;
}

static void networks(void)
{
    if (!*setting_of("HUB_WIFI_COUNTRY", "")) {
        country_page();
        if (!*setting_of("HUB_WIFI_COUNTRY", ""))
            return;
    }
    J.net_at = 0;               /* (now) */
    if (wait_for("WI-FI", "STARTING", "", wifi_ready, 15) != 1) {
        if (!stop)
            message("WI-FI", "THE HUB'S WI-FI DOESN'T ANSWER", "", 1);
        return;
    }
    int at = 0;
    n_nets = 0;
    while (!stop) {
        listed = 0;
        looked = now();
        wifi_look();
        if (!n_nets)
            wait_for("WI-FI", "LOOKING AROUND", "", nets_seen, 12);
        int i = pick("WI-FI", "ENTER: CONNECT. IT KEEPS LOOKING FOR MORE", n_nets + 2, at, NULL, net_line, nets_now);
        if (i < 0 || i == n_nets + 1 || stop)
            break;
        at = 0;
        if (i == n_nets) {
            char name[33] = "";
            wifi_net h;
            if (!type("HIDDEN NETWORK", "ITS NAME", "UPPER AND LOWER CASE MATTER", name, sizeof(name), NULL) || !name[0])
                continue;
            wifi_hidden(&h, name, 0);
            join(&h);
        } else if (nets[i].lock == LOCK_OTHER)
            message("WI-FI", "THIS KIND OF NETWORK DOESN'T WORK WITH THE HUB", nets[i].name, 1);
        else if (nets[i].known >= 0) {
            int what = pick(nets[i].current ? "CONNECTED" : "KNOWN", "", 3, 0, known_line, NULL, NULL);
            if (what == 0)
                join(&nets[i]);
            else if (what == 1) {
                wifi_forget(nets[i].known);
                J.unsaved = 1;
                keep();
            }
        } else
            join(&nets[i]);
    }
}

static void network_says(char *out, size_t n)
{
    static char name[33];
    static int is, dbm;
    static double at;
    if (now() - at > 1.5 || !at) {
        at = now();
        is = wifi_open() == 0 && wifi_current(name, &dbm);
    }
    snprintf(out, n, "%s", is ? name : "CHOOSE ONE");
}

static const char *check_name(const char *s)
{
    size_t k = strlen(s);
    if (!k || s[0] == '-' || s[k - 1] == '-' || strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-") != k)
        return "LETTERS, NUMBERS AND \"-\" ONLY";
    return NULL;
}
static void name_says(char *out, size_t n) { snprintf(out, n, "%s", setting_of("HUB_NAME", "pi-hub")); }
static void name_page(void)
{
    char s[32];
    snprintf(s, sizeof(s), "%s", setting_of("HUB_NAME", "pi-hub"));
    if (type("NAME", "WHAT THE HUB IS CALLED IN THE NETWORK", "", s, sizeof(s), check_name))
        change("HUB_NAME", s, 1);
}

static int has_ssh(void) { return access(env("HUB_SSH_SERVER", "/usr/share/hub/ssh"), X_OK) == 0; }
static int ssh_on(void) { return has_ssh() && setting_int("HUB_SSH", 1); }
static const char *own_login(void) { return env("HUB_LOGIN_FILE", "/data/login"); }
static int login_set;
static void login_says(char *out, size_t n)
{
    snprintf(out, n, login_set || access(own_login(), F_OK) == 0 ? "YOUR OWN" : "STILL \"HUB\"");
}
static const char *check_login(const char *s) { return strlen(s) < 6 ? "AT LEAST 6 LETTERS" : NULL; }
static void login_page(void)
{
    char s[64] = "";
    if (!type("SSH PASSWORD", "A NEW PASSWORD FOR \"ROOT\"", "KEYS AS ON A US KEYBOARD", s, sizeof(s), check_login))
        return;
    char c[200];
    snprintf(c, sizeof(c), "%s login", env("HUB_ENV_CMD", "/usr/sbin/hub-env"));
    FILE *p = popen(c, "w");    /* (through a pipe: nothing of it shows in the list of programs) */
    int bad = !p || fprintf(p, "%s\n", s) < 0;
    if (p)
        bad |= pclose(p) != 0;
    memset(s, 0, sizeof(s));
    if (bad) {
        message("SSH PASSWORD", "IT COULD NOT BE CHANGED", "", 1);
        return;
    }
    login_set = J.unsaved = 1;
    keep();
}

static void network(void)
{
    static const row r[] = {
        { R_PICK, "CABLE", NULL, "HUB_CABLE", "1", .options = ON_OFF, .net = 1 },
        { R_PAGE, "  ADDRESS", NULL, .open = cable_address, .says = cable_says, .here = cable_on },
        { R_PICK, "WI-FI", "OFF: NOTHING OF IT RUNS, NOT EVEN ITS DRIVER", "HUB_WIFI", "0", .options = ON_OFF, .net = 1 },
        { R_PAGE, "  NETWORK", NULL, .open = networks, .says = network_says, .here = wifi_on, .typed = 1 },
        { R_PAGE, "  ADDRESS", NULL, .open = wifi_address, .says = wifi_address_says, .here = wifi_on },
        { R_PAGE, "  COUNTRY", NULL, .open = country_page, .says = country_says, .here = wifi_on },
        { R_PAGE, "THE HUB'S NAME", NULL, .open = name_page, .says = name_says, .typed = 1 },
        { R_PICK, "SSH", "LOG IN FROM ANOTHER COMPUTER, AS \"ROOT\"", "HUB_SSH", "1", .options = ON_OFF, .net = 1, .here = has_ssh },
        { R_PAGE, "  PASSWORD", "ANYBODY IN YOUR NETWORK WHO KNOWS IT CAN LOG IN", .open = login_page, .says = login_says, .here = ssh_on },
        { .what = R_BACK, .label = "BACK" } };
    rows("NETWORK", r, COUNT(r), NULL);
    keep();
}

/* ---- */

static void cooling_says(char *out, size_t n)
{
    float cpu, ssd;
    sensors_warmth(&cpu, &ssd);
    warmth(out, n, cpu);
}
static void lights_says(char *out, size_t n)
{
    int i = option_at(STYLES, setting_of("HUB_LIGHTS_STYLE", "game"));
    snprintf(out, n, "%s", !setting_int("HUB_LIGHTS", 40) ? "OFF" : STYLES[i < 0 ? 0 : i].name);
}
static void front_says(char *out, size_t n) { snprintf(out, n, front_on() ? "ON" : "OFF"); }
static void net_says(char *out, size_t n)
{
    if (!address_of(0, out, n) || !address_of(1, out, n))
        out[strcspn(out, "/")] = 0;
    else
        snprintf(out, n, cable_on() || wifi_on() ? "NOT CONNECTED" : "OFF");
}

int main(void)
{
    static const option sound[] = { { "auto", "AUTOMATIC" }, { "hdmi", "HDMI" }, { "vc4hdmi0", "HDMI 1" }, { "vc4hdmi1", "HDMI 2" },
                                    { "usb", "USB" }, { NULL, NULL } };
    static const row home[] = {
        { R_PAGE, "COOLING", "THE FANS", .open = cooling, .says = cooling_says },
        { R_PAGE, "LIGHTS", "THE CASE'S COLORED LIGHTS", .open = lights, .says = lights_says },
        { R_PAGE, "FRONT SCREEN", "AND THE POWER BUTTON", .open = front, .says = front_says },
        { R_PAGE, "NETWORK", "CABLE, WI-FI, SSH", .open = network, .says = net_says },
        { R_PICK, "SOUND", "AUTOMATIC: A USB SOUND CARD IF THERE IS ONE, ELSE THE TV", "HUB_SOUND", "auto", .options = sound },
        { R_PAGE, "MOUSE", "ITS SPEED, AND WHICH HAND", .open = mouse_page, .says = mouse_says },
        { R_PAGE, "CLOCK", "THE TIME ZONE, AND 12 OR 24 HOURS", .open = clock_page, .says = clock_now },
        { .what = R_BACK, .label = "BACK TO THE MENU" } };
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGPIPE, SIG_IGN);
    if (settings_read(file()))
        fprintf(stderr, "settings: no %s\n", file());
    use_zone();
    if (open_screen()) {
        fprintf(stderr, "settings: no display\n");
        return 1;
    }
    ri_init();
    pointer_open();
    tell("open");
    begun = now();
    rows("SETTINGS", home, COUNT(home), NULL);
    keep();
    /* fades out, and waits until all of it is on the drive */
    left = now();
    J.net_at = 0;
    for (double t = left; now() - t < 30 && (busy() || (!stop && bright() > 0));) {
        jobs();
        fade(bright());
        if (!stop && now() - t < 0.3) {
            rv_wait_ready();
            rv_present32(fb);
        }
        usleep(10000);
    }
    wifi_close();
    pointer_close();
    ri_shutdown();
    rv_shutdown();
    return stop ? 1 : 0;
}
