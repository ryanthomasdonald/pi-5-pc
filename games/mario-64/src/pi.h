/*
 * pi.h - what the parts of the console stand-in know of each other.
 *
 *   console.c     the N64's operating system, as far as the game calls it; the frame loop
 *   rsp_audio.c   the audio microcode          sound.c   its output, to the sound card
 *   rsp_gfx.c     the graphics microcode       rdp.c     the drawing, on all cores
 *   pads.c        controllers and keyboard     save.c    the cartridge's 512 bytes
 *   slow.c        notes of what was slow       tween.c   the pictures between the game's steps
 */
#ifndef PI_H
#define PI_H

#include <stddef.h>
#include <stdint.h>
#include "rdp.h"

/* rsp_audio.c: works through one list of audio commands */
void pi_audio_list(const void *list, size_t commands);

/* sound.c. The game makes sound at 32000 Hz or so, in pieces; frames: one sample left, one right. */
void pi_sound_start(void);
void pi_sound_stop(void);
void pi_sound_rate(int hz);
void pi_sound_put(const int16_t *lr, int frames);
int pi_sound_waiting(void);     /* frames that have not been played yet */
/* How often there was nothing to play, or too much; and the least that was waiting. */
void pi_sound_health(int *empty, int *over, int *lowest);

/* rsp_gfx.c: draws one display list into w x h pixels (XRGB8888); or the picture halfway from the
 * step before to this one. */
void pi_gfx_start(void);
void pi_gfx_run(const void *list, uint32_t *to, int w, int h, int between);

/* tween.c: what is halfway. ready: after a step, whether there is a halfway; cut: no, as the camera jumped.
 * of: the matrix to take for this one (NULL: itself). next: the step is done with. */
int pi_tween_ready(void);
int pi_tween_cut(void);
const float (*pi_tween_of(const void *matrix))[4];
/* and this display list (a shadow's is another) */
const void *pi_tween_list(const void *list);
/* the same list of the step before: its corners are somewhere else, and the middle is between them (or NULL) */
const void *pi_tween_twin(const void *list);
/* of the level itself, or a part of it that moves as a whole (not Mario, and not what isn't in the world) */
int pi_tween_is_level(const void *matrix);
void pi_tween_next(void);

/* pads.c */
typedef struct {
    uint16_t buttons;           /* as the N64's controller has them: PR/os_cont.h */
    int8_t x, y;                /* -80 to 80, right and up */
    int present;
} pi_pad;
void pi_pads_start(void);
void pi_pads_stop(void);
void pi_pads_read(pi_pad *p);   /* all controllers and the keyboard as one */
int pi_pads_quit(void);         /* Esc, or L+R+Z+Start held: the end */
int pi_pads_stats(void);        /* F3 was pressed: the statistics on or off */

/* save.c */
void pi_save_start(void);
void pi_save_read(int at, void *to, int n);
void pi_save_write(int at, const void *from, int n);
void pi_save_stop(void);        /* waits until all is on the card */
/* Writes a text into the folder RM64_LOGS, by the same thread; it frees it. The one from the last
 * time the game ran is kept beside it, as "before-NAME". */
void pi_keep_text(const char *name, char *text);

/* slow.c: where the time goes, for each level */
typedef struct {
    double world, sound, list, drawing;     /* seconds; list and drawing: of one picture, the slower if there were two */
    double total;                           /* to the slower picture, all that had to be done before it */
    rdp_stats d;
    int late;                               /* one came later than it should have */
    int alone;                              /* there was no time for one in between */
} pi_turn;
void pi_slow_turn(const pi_turn *t, int w, int h, double budget);
void pi_slow_end(void);
const char *pi_level_name(void);

double pi_now(void);            /* seconds */
int pi_setting(const char *name, int otherwise);

#endif
