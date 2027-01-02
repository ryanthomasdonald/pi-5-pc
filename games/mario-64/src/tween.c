/*
 * tween.c - the picture halfway between two of the game's steps.
 *
 * The world moves 30 times a second, and that stays: all that Mario does depends on it. But each step's list of
 * things to draw can be drawn twice, once with all matrices halfway between where things were and where they
 * are. So what is seen moves 60 times a second, and no later than before: the picture of the step itself comes
 * when it always came, the one between fills the time that the one before was shown twice.
 *
 * The game's drawing code says of each matrix what it belongs to (tween.h). The step before is still in
 * memory (the game has two places for its lists, in turns), so its matrix of the same thing is at hand.
 * The middle of two matrices is their mean: each corner is then in the middle of where it was and is, in
 * the camera's space, and whatever stands on the ground stays on it. Only what turns fast would shrink, so
 * its axes get their length back.
 *
 * Not in between: after a cut of the camera, and for what was just made, or has jumped.
 */
#include <math.h>
#include <string.h>
#include "sm64.h"
#include "pi.h"
#include "tween.h"

#define MOST 4096               /* matrices in a step (a busy level has 500) */
#define SLOTS 8192
#define OBJECTS 1024

enum { MODEL, CAMERA, LENS, SKY };

typedef struct {
    const Mtx *m;
    uint64_t key;
    int kind;
    f32 x, y;                   /* SKY */
    int fresh;                  /* nothing to do with the one before */
} tag;

typedef struct {
    tag tags[MOST];
    int n;
    uint16_t by_key[SLOTS];     /* number + 1 */
    f32 pos[3], look[3];        /* the camera's place and direction */
    int camera;                 /* number + 1 */
} step;

static step steps[2], *now = &steps[0], *before = &steps[1];
static struct { const void *who; f32 pos[3]; unsigned at; } objects[OBJECTS];
static unsigned count = 1;
static const void *jumped;
static int ready, cut;
static float shift[4][4];       /* from the camera's space now to that in between */
static uint16_t by_address[SLOTS];
static struct { const Mtx *m; } none;

static uint64_t mix(uint64_t x)
{
    x ^= x >> 31;
    x *= 0x9e3779b97f4a7c15u;
    return x ^ x >> 29;
}

static int find(const step *s, uint64_t key)
{
    for (unsigned i = (unsigned)(key % SLOTS); s->by_key[i]; i = (i + 1) % SLOTS)
        if (s->tags[s->by_key[i] - 1].key == key)
            return s->by_key[i];
    return 0;
}

static tag *add(const Mtx *m, int kind, uint64_t key)
{
    if (!m || now->n >= MOST)
        return NULL;
    while (find(now, key))      /* (the same model twice in one object: the second one is the second one) */
        key = mix(key + 1);
    tag *t = &now->tags[now->n++];
    *t = (tag){ .m = m, .key = key, .kind = kind };
    unsigned i = (unsigned)(key % SLOTS);
    while (now->by_key[i])
        i = (i + 1) % SLOTS;
    now->by_key[i] = (uint16_t)now->n;
    return t;
}

static unsigned object_slot(const void *who)
{
    unsigned i = (unsigned)(mix((uintptr_t)who) % OBJECTS);
    for (unsigned tried = 0; tried < OBJECTS && objects[i].who && objects[i].who != who; tried++)
        i = (i + 1) % OBJECTS;
    return i;
}

void pi_tween_new(const void *object)
{
    unsigned i = object_slot(object);
    objects[i].who = object;
    objects[i].at = 0;
}

void pi_tween_object(const void *object, const f32 pos[3])
{
    unsigned i = object_slot(object);
    f32 d = 0;
    for (int k = 0; k < 3; k++)
        d += (pos[k] - objects[i].pos[k]) * (pos[k] - objects[i].pos[k]);
    /* (nothing in the game flies 400 in a step; what does was put somewhere else) */
    jumped = objects[i].who != object || objects[i].at + 1 != count || d > 400.0f * 400.0f ? object : NULL;
    objects[i].who = object;
    objects[i].at = count;
    memcpy(objects[i].pos, pos, sizeof(objects[i].pos));
}

void pi_tween_matrix(const Mtx *m, const void *node, const void *object, const void *held)
{
    uint64_t key = mix(mix(mix((uintptr_t)node) + (uintptr_t)object) + (uintptr_t)held);
    tag *t = add(m, MODEL, key);
    if (t)
        t->fresh = object && object == jumped;
}

void pi_tween_camera(const Mtx *m, const void *node, const f32 pos[3], const f32 focus[3])
{
    f32 n = 0;
    tag *t = add(m, CAMERA, mix((uintptr_t)node));
    if (!t)
        return;
    for (int k = 0; k < 3; k++) {
        now->pos[k] = pos[k];
        now->look[k] = focus[k] - pos[k];
        n += now->look[k] * now->look[k];
    }
    n = n > 0 ? 1 / sqrtf(n) : 0;
    for (int k = 0; k < 3; k++)
        now->look[k] *= n;
    now->camera = now->n;
}

void pi_tween_lens(const Mtx *m, const void *node)
{
    add(m, LENS, mix((uintptr_t)node));
}

void pi_tween_sky(const Mtx *m, f32 x, f32 y)
{
    tag *t = add(m, SKY, mix((uintptr_t)&none));
    if (t) {
        t->x = x;
        t->y = y;
    }
}

/* ------------------------------------------------------------ in between */

static void halfway(const float (*a)[4], const float (*b)[4], float to[4][4])
{
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++)
            to[i][k] = (a[i][k] + b[i][k]) / 2;
    for (int i = 0; i < 3; i++) {
        float la = 0, lb = 0, l = 0;
        for (int k = 0; k < 3; k++) {
            la += a[i][k] * a[i][k];
            lb += b[i][k] * b[i][k];
            l += to[i][k] * to[i][k];
        }
        float want = (sqrtf(la) + sqrtf(lb)) / 2, is = sqrtf(l);
        if (is < want * 0.5f)           /* (turned by more than 120 degrees: there is no middle) */
            memcpy(to[i], b[i], sizeof(to[i]));
        else if (is < want * 0.97f)
            for (int k = 0; k < 3; k++)
                to[i][k] *= want / is;
    }
}

static void multiply(const float (*a)[4], const float (*b)[4], float to[4][4])
{
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++)
            to[i][k] = a[i][0] * b[0][k] + a[i][1] * b[1][k] + a[i][2] * b[2][k] + a[i][3] * b[3][k];
}

int pi_tween_ready(void)
{
    ready = cut = 0;
    if (!now->camera || !before->camera || now->tags[now->camera - 1].key != before->tags[before->camera - 1].key)
        return 0;
    float far = 0, same = 0;
    for (int k = 0; k < 3; k++) {
        far += (now->pos[k] - before->pos[k]) * (now->pos[k] - before->pos[k]);
        same += now->look[k] * before->look[k];
    }
    if (far > 500.0f * 500.0f || same < 0.85f) {        /* (30 degrees) */
        cut = 1;
        return 0;
    }

    /* The camera's matrix only turns and moves: the way back is easily found. */
    const float (*v)[4] = now->tags[now->camera - 1].m->m, (*u)[4] = before->tags[before->camera - 1].m->m;
    float back[4][4] = { { 0 } }, middle[4][4];
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++)
            back[i][k] = v[k][i];
    for (int k = 0; k < 3; k++)
        back[3][k] = -(v[3][0] * back[0][k] + v[3][1] * back[1][k] + v[3][2] * back[2][k]);
    back[3][3] = 1;
    halfway(u, v, middle);
    multiply((const float (*)[4])back, (const float (*)[4])middle, shift);

    memset(by_address, 0, sizeof(by_address));
    for (int i = 0; i < now->n; i++) {
        unsigned at = (unsigned)(mix((uintptr_t)now->tags[i].m) % SLOTS);
        while (by_address[at])
            at = (at + 1) % SLOTS;
        by_address[at] = (uint16_t)(i + 1);
    }
    ready = 1;
    return 1;
}

int pi_tween_cut(void)
{
    return cut;
}

const float (*pi_tween_of(const void *m))[4]
{
    static float to[4][4];
    const tag *t = NULL;

    if (!ready)
        return NULL;
    for (unsigned at = (unsigned)(mix((uintptr_t)m) % SLOTS); by_address[at]; at = (at + 1) % SLOTS)
        if (now->tags[by_address[at] - 1].m == m) {
            t = &now->tags[by_address[at] - 1];
            break;
        }
    if (!t)
        return NULL;
    int was = find(before, t->key);
    const tag *b = was ? &before->tags[was - 1] : NULL;
    if (t->kind == MODEL && (!b || t->fresh)) {     /* where it is now, but seen from in between */
        multiply(t->m->m, (const float (*)[4])shift, to);
        return (const float (*)[4])to;
    }
    if (!b)
        return NULL;
    if (t->kind == SKY && (fabsf(t->x - b->x) > 300 || fabsf(t->y - b->y) > 300))
        return NULL;                                /* (all the way round: from 1280 to 0) */
    if (t->kind == MODEL || t->kind == CAMERA)
        halfway(b->m->m, t->m->m, to);
    else
        for (int i = 0; i < 4; i++)
            for (int k = 0; k < 4; k++)
                to[i][k] = (b->m->m[i][k] + t->m->m[i][k]) / 2;
    return (const float (*)[4])to;
}

/* (when a step's pictures are done) */
void pi_tween_next(void)
{
    step *s = before;
    before = now;
    now = s;
    now->n = now->camera = 0;
    memset(now->by_key, 0, sizeof(now->by_key));
    jumped = NULL;
    count++;
    ready = 0;
}
