/* face.c - see face.h. WADs: a directory of named lumps; pictures are
 * columns of runs ("posts") of pixels, each a number in PLAYPAL's colours. */
#include "face.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t le32(const uint8_t *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

/* A lump by name, in memory (free it); NULL if it isn't there. */
static uint8_t *lump(FILE *f, const char *name, uint32_t *size)
{
    uint8_t h[12], e[16];
    char want[8] = { 0 };
    memcpy(want, name, strnlen(name, 8));
    if (fseek(f, 0, SEEK_SET) || fread(h, 12, 1, f) != 1 || memcmp(h + 1, "WAD", 3))
        return NULL;
    uint32_t n = le32(h + 4);
    if (fseek(f, (long)le32(h + 8), SEEK_SET))
        return NULL;
    for (; n; n--) {
        if (fread(e, 16, 1, f) != 1)
            return NULL;
        if (!strncmp((char *)e + 8, want, 8))
            break;
    }
    *size = le32(e + 4);
    if (!n || *size == 0 || *size > 1 << 20 || fseek(f, (long)le32(e), SEEK_SET))
        return NULL;
    uint8_t *d = malloc(*size);
    if (d && fread(d, *size, 1, f) != 1) {
        free(d);
        d = NULL;
    }
    return d;
}

static int decode(face *f, const uint8_t *d, uint32_t size, const uint8_t *pal)
{
    if (size < 8)
        return -1;
    int w = d[0] | d[1] << 8, h = d[2] | d[3] << 8, count[256] = { 0 }, all = 0;
    if (w < 1 || h < 1 || w > FACE_MAX || h > FACE_MAX || size < 8 + 4 * (uint32_t)w)
        return -1;
    for (int x = 0; x < w; x++) {
        uint32_t at = le32(d + 8 + 4 * x);
        while (at < size && d[at] != 0xFF) {
            /* where it starts, how many, one unused, the pixels, one unused */
            if (size - at < 4 || size - at < 4u + d[at + 1])
                return -1;
            for (int i = 0; i < d[at + 1]; i++) {
                int y = d[at] + i;
                if (y >= h)
                    return -1;
                const uint8_t *c = pal + 3 * d[at + 3 + i];
                int g = (c[0] * 77 + c[1] * 150 + c[2] * 29) >> 8;
                f->grey[y * w + x] = g;
                f->alpha[y * w + x] = 1;
                count[g]++;
                all++;
            }
            at += 4u + d[at + 1];
        }
        if (at >= size)
            return -1;
    }
    /* The screen has two shades, and the face is all mid-browns: a quarter of it black, a
     * fifth white, and the rest in between, so that eyes, brows and mouth stand out. */
    int lo = 0, hi = 255, sum = 0;
    while (lo < 255 && (sum += count[lo]) < all / 4)
        lo++;
    for (sum = 0; hi > lo + 1 && (sum += count[hi]) < all / 5;)
        hi--;
    for (int i = 0; i < w * h; i++) {
        int g = f->alpha[i] && hi > lo ? (f->grey[i] - lo) * 255 / (hi - lo) : 0;
        f->grey[i] = g < 0 ? 0 : g > 255 ? 255 : g;
    }
    f->w = w;
    f->h = h;
    return 0;
}

/* five faces, from well to nearly dead, as DOOM picks them */
static int level(int health) { return health >= 80 ? 0 : (100 - health) * FACE_LEVELS / 101; }

int face_load(face *f, const char *wad, int health, int hurt)
{
    char name[9] = "STFDEAD0";
    memset(f, 0, sizeof(*f));
    if (health > 0)
        snprintf(name, sizeof(name), hurt ? "STFOUCH%d" : "STFST%d1", level(health));
    FILE *o = fopen(wad, "rb");
    if (!o)
        return -1;
    uint32_t np = 0, nf = 0;
    uint8_t *pal = lump(o, "PLAYPAL", &np), *pic = lump(o, name, &nf);
    int r = pal && pic && np >= 768 ? decode(f, pic, nf, pal) : -1;
    free(pal);
    free(pic);
    fclose(o);
    return r;
}

void faces_load(faces *f, const char *wad)
{
    static const int health[FACE_LEVELS] = { 100, 70, 50, 30, 10 };
    face_load(&f->dead, wad, 0, 0);
    for (int i = 0; i < FACE_LEVELS; i++) {
        face_load(&f->well[level(health[i])], wad, health[i], 0);
        face_load(&f->hurt[level(health[i])], wad, health[i], 1);
    }
}

const face *face_pick(const faces *f, int health, int hurt)
{
    return health <= 0 ? &f->dead : hurt ? &f->hurt[level(health)] : &f->well[level(health)];
}
