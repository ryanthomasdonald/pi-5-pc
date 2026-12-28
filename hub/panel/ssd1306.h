/* ssd1306.h - the case's front screen: an SSD1306 at 0x3C on the Pi's I2C bus 1. */
#ifndef SSD1306_H
#define SSD1306_H

#include "frame.h"
#include <stddef.h>

typedef struct {
    /* Sends one I2C message; 0 on success. (The self-test puts its own here.) */
    int (*send)(void *ctx, const uint8_t *data, size_t n);
    void *ctx;
    uint8_t shown[FH / 8][FW]; /* what the screen has now */
    int known;                 /* `shown` is right */
} ssd1306;

int ssd_open(ssd1306 *s, const char *bus, int address); /* 0, or -1 with errno */
void ssd_close(ssd1306 *s);
int ssd_init(ssd1306 *s, int upside_down);
/* Sends the 8-pixel rows that changed. At 100 kHz a whole picture takes
 * about 95 ms, at 400 kHz (dtparam=i2c_arm_baudrate=400000) about 24. */
int ssd_show(ssd1306 *s, const frame *f);
int ssd_contrast(ssd1306 *s, int level); /* 0..255 */
int ssd_power(ssd1306 *s, int on);

#endif
