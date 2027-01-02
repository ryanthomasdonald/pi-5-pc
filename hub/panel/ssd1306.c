/* ssd1306.c - see ssd1306.h.
 *
 * Through /dev/i2c-1 and not the kernel's own driver (ssd130x) on purpose:
 * that one makes the front screen a display like any other, /dev/dri/cardN,
 * and the games take the first card with a screen connected.
 */
#include "ssd1306.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int i2c_send(void *ctx, const uint8_t *data, size_t n)
{
    ssize_t r = write((int)(intptr_t)ctx, data, n);
    if (r >= 0 && (size_t)r != n)
        errno = EIO;
    return r == (ssize_t)n ? 0 : -1;
}

int ssd_open(ssd1306 *s, const char *bus, int address)
{
    memset(s, 0, sizeof(*s));
    int fd = open(bus, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return -1;
    if (ioctl(fd, I2C_SLAVE, address) < 0) {
        int e = errno;
        close(fd);
        errno = e;
        return -1;
    }
    s->send = i2c_send;
    s->ctx = (void *)(intptr_t)fd;
    return 0;
}

void ssd_close(ssd1306 *s)
{
    if (s->send == i2c_send)
        close((int)(intptr_t)s->ctx);
    memset(s, 0, sizeof(*s));
}

/* The first byte of a message says what follows: 0x00 commands, 0x40 pixels. */
static int commands(ssd1306 *s, const uint8_t *c, size_t n)
{
    uint8_t msg[32] = { 0x00 };
    memcpy(msg + 1, c, n);
    return s->send(s->ctx, msg, n + 1);
}

int ssd_init(ssd1306 *s, int upside_down)
{
    /* (the values of SunFounder's driver, pm_auto/libs/ssd1306.py) */
    const uint8_t c[] = {
        0xAE,       /* off */
        0xD5, 0x80, /* clock */
        0xA8, 0x3F, /* 64 lines */
        0xD3, 0x00, /* no offset */
        0x40,       /* from line 0 */
        0x8D, 0x14, /* its own voltage converter */
        0x20, 0x00, /* bytes go along a row, then to the next */
        upside_down ? 0xA0 : 0xA1, upside_down ? 0xC0 : 0xC8,
        0xDA, 0x12, /* how the glass is wired */
        0x81, 0xCF, /* contrast */
        0xD9, 0xF1, 0xDB, 0x40,
        0xA4, 0xA6, /* show the memory, not inverted */
    };
    s->known = 0;
    frame black;
    fr_clear(&black);
    /* (black before it goes on: its memory holds noise at power-on) */
    if (commands(s, c, sizeof(c)) || ssd_show(s, &black))
        return -1;
    return ssd_power(s, 1);
}

int ssd_show(ssd1306 *s, const frame *f)
{
    uint8_t now[FH / 8][FW], msg[1 + FW] = { 0x40 };
    fr_pack(f, now);
    for (int r = 0; r < FH / 8; r++) {
        if (s->known && !memcmp(now[r], s->shown[r], FW))
            continue;
        int a = 0, b = FW - 1;          /* only from the first to the last that changed */
        while (s->known && now[r][a] == s->shown[r][a])
            a++;
        while (s->known && now[r][b] == s->shown[r][b])
            b--;
        const uint8_t where[] = { 0x21, (uint8_t)a, (uint8_t)b, 0x22, (uint8_t)r, FH / 8 - 1 };
        memcpy(msg + 1, now[r] + a, (size_t)(b - a + 1));
        if (commands(s, where, sizeof(where)) || s->send(s->ctx, msg, (size_t)(b - a + 2))) {
            s->known = 0;
            return -1;
        }
    }
    memcpy(s->shown, now, sizeof(now));
    s->known = 1;
    return 0;
}

int ssd_contrast(ssd1306 *s, int level)
{
    const uint8_t c[] = { 0x81, level };
    return commands(s, c, sizeof(c));
}

int ssd_power(ssd1306 *s, int on)
{
    const uint8_t c[] = { on ? 0xAF : 0xAE };
    return commands(s, c, sizeof(c));
}
