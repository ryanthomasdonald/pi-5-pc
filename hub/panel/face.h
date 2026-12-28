/* face.h - the marine's face from the player's own DOOM WAD, for the front screen. */
#ifndef FACE_H
#define FACE_H

#include <stdint.h>

#define FACE_MAX 40

typedef struct {
    int w, h; /* 0: none */
    uint8_t grey[FACE_MAX * FACE_MAX], alpha[FACE_MAX * FACE_MAX];
} face;

/* The status bar's face for this health (0: dead), looking ahead.
 * 0 on success; the WAD isn't trusted: anything odd in it is an error. */
int face_load(face *f, const char *wad, int health);

#endif
