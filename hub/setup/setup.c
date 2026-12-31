/*
 * hub-setup - the hub's pages about drives: copying games from a USB stick, installing the hub on
 * the SSD.
 *
 *     hub-setup usb|ssd
 *
 * The work itself is done by scripts, hub-usb and hub-install. This one starts them, shows
 * what they say, and asks. They are run with "look" (what is there, what would happen), then, if
 * the answer is yes, "run", and at the end "done" (tidy up). What they say, a line each:
 *
 *     line TEXT        to show (empty: a gap)
 *     warn TEXT        the same, in red
 *     progress N TEXT  N percent of it are done
 *     ask TEXT         look: what a "yes" is called. "Back" is the other choice, and lit first
 *     say TEXT         nothing to choose: what the way out is called
 *     off TEXT         the same, and it shuts the hub down
 *     fail TEXT        it didn't work
 *
 * Environment: HUB_CHOICE (menu.c: "off" goes there), HUB_NOW ("setup N" for the front of the case),
 * HUB_WORKER (another script, for tests), HUB_REDRAW.
 */
#define _GNU_SOURCE
#include "font.h"
#include "input.h"
#include "pointer.h"
#include "screen.h"
#include "settings.h"
#include "video.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define LINES 12
#define LINE_H 22

typedef enum { LOOKING, ASKING, RUNNING, ENDED } state;

static struct {
    const char *title, *worker;
    state at;
    /* the script that runs now */
    pid_t pid;
    int pipe;
    char in[512];
    size_t in_n;
    /* what it said */
    struct { char text[96]; int warn; } line[LINES];
    int n;
    char doing[64], yes[48], out[48];
    int percent;                /* -1: not known */
    int asks, off, failed;
    int lit;                    /* the button: 0 the way out, 1 yes */
} S;

static const rgb BLUE = { 120, 170, 255 };
static volatile sig_atomic_t stop;
static void on_signal(int n) { (void)n; stop = 1; }

static const char *setting(const char *name, const char *otherwise)
{
    const char *e = getenv(name);
    return e && *e ? e : otherwise;
}

static void write_line(const char *path, const char *s)
{
    FILE *f = path ? fopen(path, "w") : NULL;
    if (!f)
        return;
    fprintf(f, "%s\n", s);
    fclose(f);
}

static void tell(void)
{
    char s[32];
    if (S.at == RUNNING && S.percent >= 0)
        snprintf(s, sizeof(s), "setup %d", S.percent);
    else
        snprintf(s, sizeof(s), "setup");
    write_line(setting("HUB_NOW", NULL), s);
}

/* ---- the script ---- */

static int start(const char *what)
{
    int p[2];
    S.n = S.asks = S.off = S.lit = 0;
    S.in_n = 0;
    S.percent = -1;
    S.yes[0] = S.doing[0] = 0;
    strcpy(S.out, "BACK");
    if (pipe2(p, O_CLOEXEC))
        return -1;
    S.pid = fork();
    if (S.pid == 0) {
        setpgid(0, 0);          /* (to end it with all that it started) */
        dup2(p[1], 1);
        signal(SIGTERM, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        execl(S.worker, S.worker, what, (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    if (S.pid < 0) {
        close(p[0]);
        return -1;
    }
    S.pipe = p[0];
    fcntl(S.pipe, F_SETFL, O_NONBLOCK);
    return 0;
}

static void say(const char *t, int warn)
{
    if (S.n == LINES)
        return;
    snprintf(S.line[S.n].text, sizeof(S.line[0].text), "%s", t);
    S.line[S.n++].warn = warn;
}

static void heard(char *s)
{
    char *t = strchr(s, ' ');
    if (t)
        *t++ = 0;
    else
        t = s + strlen(s);
    if (!strcmp(s, "line") || !strcmp(s, "warn"))
        say(t, s[0] == 'w');
    else if (!strcmp(s, "progress")) {
        int skip = 0;
        if (sscanf(t, "%d %n", &S.percent, &skip) == 1)
            snprintf(S.doing, sizeof(S.doing), "%s", t + skip);
        tell();
    } else if (!strcmp(s, "ask")) {
        snprintf(S.yes, sizeof(S.yes), "%s", t);
        S.asks = 1;
    } else if (!strcmp(s, "say") || !strcmp(s, "off")) {
        snprintf(S.out, sizeof(S.out), "%s", t);
        S.off = s[0] == 'o';
    } else if (!strcmp(s, "fail")) {
        S.n = 0;
        say("IT DIDN'T WORK.", 1);
        say("", 0);
        say(t, 1);
        S.failed = 1;
    }
}

/* What it said since. 1: something; -1: it has ended. */
static int listen(void)
{
    int any = 0;
    ssize_t n;
    for (;;) {
        size_t have = S.in_n < sizeof(S.in) - 1 ? S.in_n : 0;   /* (no line is that long) */
        S.in_n = have;
        n = read(S.pipe, S.in + have, sizeof(S.in) - 1 - have);
        if (n <= 0)
            break;
        char *from = S.in, *end;
        any = 1;
        S.in_n += (size_t)n;
        S.in[S.in_n] = 0;
        while ((end = strchr(from, '\n'))) {
            *end = 0;
            heard(from);
            from = end + 1;
        }
        S.in_n -= (size_t)(from - S.in);
        memmove(S.in, from, S.in_n + 1);
    }
    if (n < 0 && (errno == EAGAIN || errno == EINTR))
        return any;
    int status = 0;
    close(S.pipe);
    waitpid(S.pid, &status, 0);
    S.pid = 0;
    if (status && !S.failed) {
        char t[64];
        snprintf(t, sizeof(t), "fail THE PROGRAM ENDED WITH STATUS %d",
                 WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status));
        heard(t);
    }
    return -1;
}

/* Runs it to its end, whatever it says: to tidy up. */
static void finish(void)
{
    if (S.pid > 0) {
        kill(-S.pid, SIGTERM);
        for (int i = 0; i < 100 && waitpid(S.pid, NULL, WNOHANG) == 0; i++) {
            usleep(50000);
            if (i == 80)
                kill(-S.pid, SIGKILL);
        }
        close(S.pipe);
    }
    if (start("done") == 0) {
        fcntl(S.pipe, F_SETFL, 0);
        while (listen() != -1)
            ;
    }
}

/* ---- the page ---- */

static int button(int x, const char *s, int which)
{
    int w = font_width(s) * 3 + 36, lit = S.lit == which;
    box(x, H - 82, w, 38, lit ? BLUE : GREY, lit ? 0.9f : 0.25f);
    text(x + w / 2, H - 70, 3, s, lit ? DARK : LIGHT, 1);
    spot(x, H - 82, w, 38, which, 0);
    return w;
}

static void draw(double t, float bright)
{
    clear();
    spots_clear();
    glow(76, 70, BLUE, 0.7f);
    text(W / 2, 60, 5, S.title, WHITE, 1);
    int y = 150 + (H - 540) / 3;
    if (S.at == RUNNING || S.at == LOOKING) {
        const char *s = S.doing[0] ? S.doing : S.at == LOOKING ? "LOOKING" : "WORKING";
        char p[16];
        if (S.percent >= 0) {
            snprintf(p, sizeof(p), "%d%%", S.percent);
            text(W / 2, y + 40, 6, p, WHITE, 1);
            box(W / 2 - 240, y + 100, 480, 10, GREY, 0.5f);
            box(W / 2 - 240, y + 100, 480 * S.percent / 100, 10, BLUE, 1);
            text(W / 2, y + 130, 2, s, LIGHT, 1);
        } else
            text(W / 2, y + 60, 3, s, LIGHT, 0.6f + 0.4f * (float)((int)(t * 2) % 2));
        if (S.at == RUNNING)
            text(W / 2, H - 60, 2, "PLEASE LEAVE THE POWER ON", GREY, 1);
    } else {
        for (int i = 0; i < S.n; i++)
            text(W / 2, y + i * LINE_H, 2, S.line[i].text, S.line[i].warn ? RED : LIGHT, 1);
        int w = font_width(S.out) * 3 + 36, w2 = S.asks ? font_width(S.yes) * 3 + 36 + 40 : 0;
        int x = (W - w - w2) / 2;
        button(x, S.out, 0);
        if (S.asks)
            button(x + w + 40, S.yes, 1);
    }
    fade(bright);
    pointer_draw(bright);
}

int main(int argc, char **argv)
{
    int usb = argc == 2 && !strcmp(argv[1], "usb"), leave = 0, changed = 1;
    if (argc != 2 || (!usb && strcmp(argv[1], "ssd"))) {
        fprintf(stderr, "usage: hub-setup usb|ssd\n");
        return 2;
    }
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGPIPE, SIG_IGN);
    S.title = usb ? "COPY GAMES FROM USB" : "INSTALL ON THE SSD";
    S.worker = setting("HUB_WORKER", usb ? "/usr/sbin/hub-usb" : "/usr/sbin/hub-install");
    if (open_screen()) {
        fprintf(stderr, "setup: no display\n");
        return 1;
    }
    ri_init();
    settings_read(setting("HUB_ENV", SETTINGS_NOW));
    pointer_open();
    S.at = LOOKING;
    tell();
    if (start("look"))
        heard((char[]){ "fail THE HUB COULD NOT START ITS TOOLS" }), S.at = ENDED;

    double begun = now(), left = 0, blinked = 0;
    int always = atoi(setting("HUB_REDRAW", "0"));
    while (!stop) {
        ri_event ev;
        double t = now();
        rv_wait_ready();
        while (ri_poll(&ev)) {
            int key = ev.type == RI_KEY_DOWN ? ev.code : 0, part;
            int busy = S.at == LOOKING || S.at == RUNNING;
            pointer_what mouse = pointer_event(&ev);
            if (!busy && !leave && (mouse == P_MOVED || mouse == P_PRESSED)) {
                int over = pointer_spot(&part);
                if (over >= 0 && over != S.lit)
                    S.lit = over, changed = 1;
                /* (only on a button: this one may erase a drive) */
                key = mouse == P_PRESSED && over >= 0 ? KEY_ENTER : 0;
            } else if (mouse == P_BACK)
                key = KEY_ESC;
            if (busy || leave || !key)
                continue;       /* (whatever is pressed meanwhile doesn't count) */
            changed = 1;
            if (S.asks && (key == KEY_LEFT || key == KEY_UP))
                S.lit = 0;
            else if (S.asks && (key == KEY_RIGHT || key == KEY_DOWN || key == KEY_TAB))
                S.lit = 1;
            else if (key == KEY_ESC || key == KEY_BACKSPACE)
                leave = 1, S.lit = 0, S.off = 0;
            else if (key == KEY_ENTER || key == KEY_KPENTER || key == KEY_SPACE) {
                if (S.lit == 1) {
                    S.at = RUNNING;
                    if (start("run")) {
                        heard((char[]){ "fail THE HUB COULD NOT START ITS TOOLS" });
                        S.at = ENDED;
                    }
                    tell();
                } else {
                    leave = 1;
                    if (S.off)
                        write_line(setting("HUB_CHOICE", "/tmp/hub-choice"), "off");
                }
            }
            if (leave)
                left = t;
        }
        if (S.pid > 0) {
            int h = listen();
            if (h == -1) {
                S.at = S.at == LOOKING && S.asks && !S.failed ? ASKING : ENDED;
                if (S.at == ENDED)
                    S.asks = 0;
                tell();
            }
            changed |= h != 0;
        }
        float bright = leave ? 1 - (float)((t - left) / 0.25) : (float)((t - begun) / 0.25);
        bright = bright < 0 ? 0 : bright > 1 ? 1 : bright;
        if (S.pid > 0 && t - blinked >= 0.5)
            changed = 1, blinked = t;
        static float was = -1;
        if (!changed && bright == was && !always) {
            if (pointer_moved()) {
                pointer_redraw();
                rv_present32(fb);
            } else
                usleep(4000);
            continue;
        }
        draw(t, bright);
        rv_present32(fb);
        changed = 0;
        was = bright;
        if (leave && bright == 0)
            break;
    }
    finish();
    pointer_close();
    ri_shutdown();
    rv_shutdown();
    return stop ? 1 : 0;
}
