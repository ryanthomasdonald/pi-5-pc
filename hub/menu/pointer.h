/* pointer.h - the mouse on the TV: an arrow, and the places on a page that it can touch.
 *
 * The mouse comes through the games' own input layer (input.h): asked 1000 times a second, all that
 * it did since the last picture added up, and the picture is shown at the next refresh. While only the
 * arrow moves, only the arrow is drawn again.
 *
 * A page names its places while it draws them (spot). The arrow hides when somebody presses a key,
 * and comes back when the mouse moves; without it a click is Enter, for what is lit. */
#ifndef HUB_POINTER_H
#define HUB_POINTER_H

#include "input.h"

/* After open_screen and settings_read. Where it was in the program before, it is again. */
void pointer_open(void);
void pointer_close(void);
void pointer_settings(void);            /* HUB_POINTER_SPEED, HUB_MOUSE_LEFT: read them (again) */

typedef enum { P_NOTHING, P_MOVED, P_PRESSED, P_BACK, P_WHEEL } pointer_what;
/* Each of ri_poll's events; a key hides the arrow. */
pointer_what pointer_event(const ri_event *ev);
int pointer_wheel(void);                /* P_WHEEL: how far; above 0 is up */
int pointer_on(void);                   /* it can be seen */
void pointer_hide(void);
int pointer_x(void);
int pointer_y(void);

/* The places on this page. The one that was named last is on top. */
void spots_clear(void);
void spot(int x, int y, int w, int h, int id, int part);
int pointer_spot(int *part);            /* the id of the one under the arrow, or -1 */

/* The left button is still down. pointer_again: for so long that it counts once more, as a key
 * that is held. */
int pointer_held(void);
int pointer_again(void);

/* For a new picture in fb: puts the arrow on it. bright: as the picture (fade). */
void pointer_draw(float bright);
/* The arrow moved, came or went since then. */
int pointer_moved(void);
/* And only that has to be drawn: in fb, ready to be shown. */
void pointer_redraw(void);

#endif
