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
 * The middle of two matrices is their mean: each corner is then in the middle of where it was and is. But in the
 * world, without the camera, which has a middle of its own: or else, when both move, what lies on the ground would be a
 * little under it. What turns fast would shrink, so its axes get their length back. Shadows follow the ground
 * below them, so halfway they are not just a mean: the game makes another one, for that place. On a lift or a wheel that
 * place is found on it, as it is now (that is the one that the game knows the ground of), and goes back with it by half a step.
 * And snow has no matrices: its corners are the flakes, so theirs is the mean to take.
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

enum { MODEL, CAMERA, LENS, SKY, SHADOW };

typedef struct {
    const Mtx *m;
    uint64_t key;
    int kind;
    f32 x, y, z;                /* SKY; SHADOW: where it is in the world */
    f32 at[3];                  /* SHADOW: and halfway, */
    const void *list, *instead; /* its list of corners, and the one for there; or MODEL: that of particles */
    const void *ground;         /* SHADOW: the object it lies on */
    int fresh;                  /* nothing to do with the one before */
    int alive;                  /* of something that moves its limbs */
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
static const void *jumped, *living;
static int ready, cut;
static float shift[4][4];       /* from the camera's space now to that in between */
static float middle[4][4];      /* the camera's in between */
static double out_now[4][4], out_before[4][4];  /* from the camera's space to the world */
static const void *list, *instead, *twin;   /* of the last matrix */
static const void *on;          /* what the shadow at hand lies on */
static int wanted;
static uint16_t by_address[SLOTS];  /* of this step */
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
    i = (unsigned)(mix((uintptr_t)m) % SLOTS);
    while (by_address[i])
        i = (i + 1) % SLOTS;
    by_address[i] = (uint16_t)now->n;
    return t;
}

static uint64_t key_of(const void *node, const void *object, const void *held)
{
    return mix(mix(mix((uintptr_t)node) + (uintptr_t)object) + (uintptr_t)held);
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

void pi_tween_object(const void *object, const f32 pos[3], int alive)
{
    living = alive ? object : NULL;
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
    tag *t = add(m, MODEL, key_of(node, object, held));
    if (t) {
        t->fresh = object && object == jumped;
        t->alive = object && object == living;
    }
}

void pi_tween_particles(const Mtx *m, const void *node, const void *its_list)
{
    tag *t = add(m, MODEL, key_of(node, NULL, NULL));
    if (t)
        t->list = its_list;
}

/* A camera's matrix only turns and moves: the way back is easily found. */
static void way_out(const float (*v)[4], double to[4][4])
{
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++)
            to[i][k] = v[k][i];
        to[i][3] = 0;
    }
    for (int k = 0; k < 3; k++)
        to[3][k] = -(v[3][0] * to[0][k] + v[3][1] * to[1][k] + v[3][2] * to[2][k]);
    to[3][3] = 1;
}

static void to_world(const float (*m)[4], const double out[4][4], float to[4][4])
{
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++)
            to[i][k] = (float)(m[i][0] * out[0][k] + m[i][1] * out[1][k] + m[i][2] * out[2][k] + m[i][3] * out[3][k]);
}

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

/* from the world into a model, which may be of another size. 0: that has none */
static int way_in(const float (*m)[4], double to[4][4])
{
    double det = 0;
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) {
            const int a = (k + 1) % 3, b = (k + 2) % 3, c = (i + 1) % 3, d = (i + 2) % 3;
            to[i][k] = (double)m[a][c] * m[b][d] - (double)m[a][d] * m[b][c];
        }
    for (int k = 0; k < 3; k++)
        det += m[0][k] * to[k][0];
    if (fabs(det) < 1e-9)
        return 0;
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++)
            to[i][k] /= det;
        to[i][3] = 0;
    }
    for (int k = 0; k < 3; k++)
        to[3][k] = -(m[3][0] * to[0][k] + m[3][1] * to[1][k] + m[3][2] * to[2][k]);
    to[3][3] = 1;
    return 1;
}

static void into(const double p[3], const double m[4][4], double to[3])
{
    for (int k = 0; k < 3; k++)
        to[k] = p[0] * m[0][k] + p[1] * m[1][k] + p[2] * m[2][k] + m[3][k];
}

/* Where is this shadow halfway? 0: nowhere else than it is now. */
int pi_tween_shadow_at(const void *node, const void *object, const void *held, const f32 pos[3], f32 at[3],
                       const void *ground, const f32 ground_now[4][4], f32 height)
{
    uint64_t key = key_of(node, object, held);
    on = NULL;
    if (!wanted || (object && object == jumped))
        return 0;
    while (find(now, key))
        key = mix(key + 1);
    int was = find(before, key);
    if (!was || before->tags[was - 1].kind != SHADOW)
        return 0;
    const tag *b = &before->tags[was - 1];
    at[0] = (b->x + pos[0]) / 2;
    at[1] = (b->y + pos[1]) / 2;
    at[2] = (b->z + pos[2]) / 2;
    int g = ground && before->camera ? find(before, key_of(ground, ground, NULL)) : 0;
    if (g) {
        /* On something that was drawn before, and will be halfway: that place is below it there. Where is it on the same thing now? */
        double out[4][4], in[4][4], p[3] = { at[0], height, at[2] }, q[3];
        float then[4][4], half[4][4], far = 0;
        way_out(before->tags[before->camera - 1].m->m, out);
        to_world(before->tags[g - 1].m->m, out, then);
        halfway((const float (*)[4])then, ground_now, half);
        for (int k = 0; k < 3; k++)
            far += fabsf(then[3][k] - ground_now[3][k]);
        if (far < 400 && way_in((const float (*)[4])half, in)) {
            into(p, in, q);
            for (int k = 0; k < 3; k++)
                at[k] = (float)(q[0] * ground_now[0][k] + q[1] * ground_now[1][k] + q[2] * ground_now[2][k] + ground_now[3][k]);
            at[1] += pos[1] - height;
            on = ground;
            return 1;
        }
    }
    return fabsf(b->x - pos[0]) + fabsf(b->y - pos[1]) + fabsf(b->z - pos[2]) > 0.01f;
}

void pi_tween_shadow(const Mtx *m, const void *node, const void *object, const void *held, const f32 pos[3],
                     const void *its_list, const f32 at[3], const void *list_there)
{
    tag *t = add(m, SHADOW, key_of(node, object, held));
    if (!t)
        return;
    t->x = pos[0];
    t->y = pos[1];
    t->z = pos[2];
    t->list = its_list;
    t->instead = list_there;
    t->ground = list_there ? on : NULL;
    on = NULL;
    if (list_there)
        memcpy(t->at, at, sizeof(t->at));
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

static void multiply(const float (*a)[4], const float (*b)[4], float to[4][4])
{
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++)
            to[i][k] = a[i][0] * b[0][k] + a[i][1] * b[1][k] + a[i][2] * b[2][k] + a[i][3] * b[3][k];
}

int pi_tween_ready(void)
{
    ready = cut = 0;
    wanted = 1;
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

    const float (*v)[4] = now->tags[now->camera - 1].m->m, (*u)[4] = before->tags[before->camera - 1].m->m;
    way_out(v, out_now);
    way_out(u, out_before);
    halfway(u, v, middle);
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++) {
            double x = 0;
            for (int j = 0; j < 4; j++)
                x += out_now[i][j] * middle[j][k];
            shift[i][k] = (float)x;
        }

    ready = 1;
    return 1;
}

int pi_tween_cut(void)
{
    return cut;
}

static const tag *tag_of(const void *m)
{
    for (unsigned at = (unsigned)(mix((uintptr_t)m) % SLOTS); by_address[at]; at = (at + 1) % SLOTS)
        if (now->tags[by_address[at] - 1].m == m)
            return &now->tags[by_address[at] - 1];
    return NULL;
}

int pi_tween_is_level(const void *m)
{
    const tag *t = tag_of(m);
    return t && (t->kind == CAMERA || t->kind == MODEL) && !t->alive;
}

/* The display list to draw in between, for this one: another only for a shadow, after its matrix. */
const void *pi_tween_list(const void *l)
{
    return instead && l == list ? instead : l;
}

const void *pi_tween_twin(const void *l)
{
    return twin && l == list ? twin : NULL;
}

/* what faces the camera, and still does in between */
static int faces(const float (*m)[4])
{
    return m[0][2] == 0 && m[1][2] == 0;
}

const float (*pi_tween_of(const void *m))[4]
{
    static float to[4][4];

    list = instead = twin = NULL;
    if (!ready)
        return NULL;
    const tag *t = tag_of(m);
    if (!t)
        return NULL;
    int was = find(before, t->key);
    const tag *b = was ? &before->tags[was - 1] : NULL;
    if (t->kind == SHADOW && t->instead) {
        float there[4][4] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { t->at[0], t->at[1], t->at[2], 1 } };
        /* (what it lies on, as it is now, and as it is drawn in between) */
        int g = t->ground ? find(now, key_of(t->ground, t->ground, NULL)) : 0, h = g ? find(before, now->tags[g - 1].key) : 0;
        double in[4][4];
        float x[4][4], y[4][4], half[4][4];
        if (h && !now->tags[g - 1].fresh) {
            to_world(before->tags[h - 1].m->m, out_before, x);
            to_world(now->tags[g - 1].m->m, out_now, y);
            if (way_in((const float (*)[4])y, in)) {
                halfway((const float (*)[4])x, (const float (*)[4])y, half);
                double back[4][4];
                for (int i = 0; i < 4; i++)
                    for (int k = 0; k < 4; k++)
                        back[i][k] = in[i][0] * half[0][k] + in[i][1] * half[1][k] + in[i][2] * half[2][k] + in[i][3] * half[3][k];
                memcpy(x, there, sizeof(x));
                to_world((const float (*)[4])x, (const double (*)[4])back, there);
            }
        }
        multiply((const float (*)[4])there, (const float (*)[4])middle, to);
        list = t->list;
        instead = t->instead;
        return (const float (*)[4])to;
    }
    if (t->kind == SHADOW || (t->kind == MODEL && (!b || t->fresh))) {      /* where it is now, but seen from in between */
        multiply(t->m->m, (const float (*)[4])shift, to);
        if (t->kind == MODEL && faces(t->m->m))
            for (int i = 0; i < 3; i++)
                memcpy(to[i], t->m->m[i], sizeof(to[i]));
        return (const float (*)[4])to;
    }
    if (!b)
        return NULL;
    if (t->kind == SKY && (fabsf(t->x - b->x) > 300 || fabsf(t->y - b->y) > 300))
        return NULL;                                /* (all the way round: from 1280 to 0) */
    if (t->kind == MODEL && t->list && b->list) {
        list = t->list;
        twin = b->list;
    }
    if (t->kind == CAMERA)
        memcpy(to, middle, sizeof(to));
    else if (t->kind == MODEL) {
        float x[4][4], y[4][4], there[4][4];
        to_world(b->m->m, out_before, x);
        to_world(t->m->m, out_now, y);
        halfway((const float (*)[4])x, (const float (*)[4])y, there);
        multiply((const float (*)[4])there, (const float (*)[4])middle, to);
        if (faces(b->m->m) && faces(t->m->m))
            for (int i = 0; i < 3; i++)
                for (int k = 0; k < 4; k++)
                    to[i][k] = (b->m->m[i][k] + t->m->m[i][k]) / 2;
    }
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
    memset(by_address, 0, sizeof(by_address));
    jumped = living = NULL;
    count++;
    ready = 0;
    list = instead = twin = on = NULL;
}
