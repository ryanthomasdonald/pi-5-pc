/* frame.h - the front screen's picture: 128x64, on or off, and what draws in it. */
#ifndef FRAME_H
#define FRAME_H

#include <stdint.h>

#define FW 128
#define FH 64
#define DEG "\x01" /* the degree sign, in text */

typedef struct {
    uint8_t px[FH][FW]; /* 0 or 1 */
} frame;

void fr_clear(frame *f);
void fr_set(frame *f, int x, int y, int on); /* outside the picture: ignored */
void fr_fill(frame *f, int x, int y, int w, int h, int on);
void fr_box(frame *f, int x, int y, int w, int h);
void fr_line(frame *f, int x0, int y0, int x1, int y1);
void fr_ring(frame *f, int cx, int cy, int r, int thick);
/* A bar with a border, filled to `percent`. */
void fr_bar(frame *f, int x, int y, int w, int h, int percent);
/* A grey picture (0..255; `alpha` 0 = leave alone, may be NULL), `sc` times
 * its size, in dots. */
void fr_grey(frame *f, int x, int y, int w, int h, int sc, const uint8_t *grey,
             const uint8_t *alpha);

/* Text, `sc` pixels per font pixel; 5 font pixels high. Lower case is drawn
 * as upper case. Returns the x after the text. */
int fr_text(frame *f, int x, int y, int sc, const char *s, int on);
int fr_text_width(int sc, const char *s);
void fr_text_right(frame *f, int x1, int y, int sc, const char *s);
void fr_text_centre(frame *f, int cx, int y, int sc, const char *s);

/* As the SSD1306 wants it: 8 rows of 128 bytes, each 8 pixels high, bit 0 on top. */
void fr_pack(const frame *f, uint8_t out[FH / 8][FW]);
int fr_write_pgm(const frame *f, const char *path); /* 0 on success */

#endif
