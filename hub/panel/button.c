/* button.c - see button.h. */
#include "button.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

button_did button_report(button *b, int pressed, double t, double hold_s)
{
    if (pressed) {
        if (!b->since)
            *b = (button){ .since = t };
        return B_NOTHING;
    }
    button was = *b;
    *b = (button){ 0 };
    if (!was.since || was.held)
        return B_NOTHING;
    return t - was.since >= hold_s ? B_HOLD : B_CLICK;
}

button_did button_wait(button *b, double t, double hold_s)
{
    if (!b->since || b->held || t - b->since < hold_s)
        return B_NOTHING;
    b->held = 1;
    return B_HOLD;
}

int button_open(void)
{
    for (int i = 0; i < 32; i++) {
        char path[32], name[64] = "";
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
        if (!strcmp(name, "pwr_button") || !strcmp(name, "gpio-keys"))
            return fd;
        close(fd);
    }
    return -1;
}

int button_read(int fd)
{
    struct input_event e;
    ssize_t n;
    while ((n = read(fd, &e, sizeof(e))) == (ssize_t)sizeof(e))
        if (e.type == EV_KEY && e.code == KEY_POWER && e.value != 2)
            return e.value;
    return n < 0 && (errno == EAGAIN || errno == EINTR) ? -1 : -2;
}
