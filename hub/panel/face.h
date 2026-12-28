/* face.h - the marine's face from the player's own DOOM WAD, for the front screen. */
#ifndef FACE_H
#define FACE_H

#include <stdint.h>

#define FACE_MAX 40

typedef struct {
    int w, h; /* 0: none */
    uint8_t grey[FACE_MAX * FACE_MAX], alpha[FACE_MAX * FACE_MAX];
} face;

/* The status bar's face for this health (0: dead), looking ahead, or hurt just now.
 * 0 on success; the WAD isn't trusted: anything odd in it is an error. */
int face_load(face *f, const char *wad, int health, int hurt);
/* All of them, read once; face_pick then finds one without the WAD. */
#define FACE_LEVELS 5
typedef struct { face well[FACE_LEVELS], hurt[FACE_LEVELS], dead; } faces;
void faces_load(faces *f, const char *wad);
const face *face_pick(const faces *f, int health, int hurt);

#endif
