/* screen.h - the hub's look on the TV: what its menu and its other pages draw with. */
#ifndef HUB_SCREEN_H
#define HUB_SCREEN_H

#include <stdint.h>

typedef struct { float r, g, b; } rgb;
extern const rgb DARK, GREY, LIGHT, WHITE, RED;

/* The picture, W x H (about 960 x 540); show it with rv_present32(fb). */
extern uint32_t *fb;
extern int W, H;
int open_screen(void);          /* 0 on success; rv_shutdown() closes it */

double now(void);               /* seconds */
rgb mix(rgb a, rgb b, float t);

void clear(void);
void blend(int x, int y, rgb c, float a);
void box(int x, int y, int w, int h, rgb c, float a);
void text(int cx, int y, int sc, const char *s, rgb c, float a); /* centred at cx */
/* From x on; where the next letter would go. text_at: in capitals. typed_at: as it is written. */
int text_at(int x, int y, int sc, const char *s, rgb c, float a);
int typed_at(int x, int y, int sc, const char *s, rgb c, float a);
void glow(int cy, int half, rgb c, float a); /* a soft light across the screen */
void fade(float bright);        /* the whole picture: 0 (black) to 1 */

#endif
