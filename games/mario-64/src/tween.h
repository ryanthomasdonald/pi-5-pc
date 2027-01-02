/*
 * tween.h - 60 pictures a second from a world that moves 30 times (tween.c): what the game's drawing
 * code tells of each matrix it makes, so that the same thing can be found in the picture before.
 */
#ifndef PI_TWEEN_H
#define PI_TWEEN_H

#include <PR/ultratypes.h>
#include <PR/gbi.h>

/* An object is about to be drawn, and where it is; one that was just made (or an old one's place in memory was). */
/* alive: with an animation: Mario, those he meets, doors. */
void pi_tween_object(const void *object, const f32 pos[3], int alive);
void pi_tween_new(const void *object);
/* A matrix from a model to the camera's space: of this node, in this object (or none), held by that one (or none). */
void pi_tween_matrix(const Mtx *m, const void *node, const void *object, const void *held);
/* A shadow: where is it halfway from the last step, if it moves? Then another one is made for there, and here are both.
 * ground: the object it lies on, if that is one (it may move, too), and where that is now; height: of the spot below. */
int pi_tween_shadow_at(const void *node, const void *object, const void *held, const f32 pos[3], f32 at[3],
                       const void *ground, const f32 ground_now[4][4], f32 height);
void pi_tween_shadow(const Mtx *m, const void *node, const void *object, const void *held, const f32 pos[3],
                     const void *list, const f32 at[3], const void *list_there);
/* Snow, bubbles: a list whose corners are the particles themselves, in the world, three each. */
void pi_tween_particles(const Mtx *m, const void *node, const void *list);
/* The world to the camera's space; and the lens: these say what the others are made of. */
void pi_tween_camera(const Mtx *m, const void *node, const f32 pos[3], const f32 focus[3]);
void pi_tween_lens(const Mtx *m, const void *node);
/* The sky's piece of the picture that is in view: x of 1280 around, y. */
void pi_tween_sky(const Mtx *m, f32 x, f32 y);

#endif
