/*
 * pi.h - what the parts of the console stand-in know of each other.
 *
 *   console.c     the N64's operating system, as far as the game calls it; the frame loop
 *   rsp_audio.c   the audio microcode          sound.c   its output, to the sound card
 *   rsp_gfx.c     the graphics microcode       rdp.c     the drawing, on all cores
 *   pads.c        controllers and keyboard     save.c    the cartridge's 512 bytes
 *   slow.c        notes of what was slow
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

/* rsp_gfx.c: draws one display list into w x h pixels (XRGB8888). */
void pi_gfx_start(void);
void pi_gfx_run(const void *list, uint32_t *to, int w, int h);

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
    double world, sound, list, drawing;     /* seconds */
    rdp_stats d;
    int late;
} pi_turn;
void pi_slow_turn(const pi_turn *t, int w, int h);
void pi_slow_end(void);
const char *pi_level_name(void);

double pi_now(void);            /* seconds */
int pi_setting(const char *name, int otherwise);

#endif
