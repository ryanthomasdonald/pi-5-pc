/* games.c - see games.h. The same files the games' own launchers look for. */
#include "games.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

static int is_there(const char *data, const char *file)
{
    char p[512];
    snprintf(p, sizeof(p), "%s/%s", data, file);
    return access(p, R_OK) == 0;
}

/* How many files in a folder end like this. (Macs leave a "._name" beside each file they
 * copy: not those.) */
static int count(const char *data, const char *folder, const char *ending)
{
    char p[512];
    int n = 0;
    snprintf(p, sizeof(p), "%s/%s", data, folder);
    DIR *d = opendir(p);
    if (!d)
        return 0;
    for (struct dirent *e; (e = readdir(d));) {
        size_t l = strlen(e->d_name), m = strlen(ending);
        n += e->d_name[0] != '.' && l > m && !strcasecmp(e->d_name + l - m, ending);
    }
    closedir(d);
    return n;
}

static void doom(const char *data, game_note *n)
{
    int wads = count(data, "DOOM/WADs", ".wad");
    n->ready = 1;   /* the shareware episode is part of the hub */
    if (wads)
        snprintf(n->line[0], sizeof(n->line[0]), "%d WAD%s AND THE SHAREWARE EPISODE", wads,
                 wads == 1 ? "" : "S");
    else
        strcpy(n->line[0], "THE SHAREWARE EPISODE");
}

static void quake(const char *data, game_note *n)
{
    n->ready = 1;
    if (is_there(data, "Quake/id1/pak0.pak"))
        strcpy(n->line[0], is_there(data, "Quake/id1/pak1.pak") ? "ALL FOUR EPISODES"
                                                               : "THE SHAREWARE EPISODE");
    else if (count(data, "Quake/CD", ".cue"))
        strcpy(n->line[0], "READY TO UNPACK FROM YOUR CD");
    else {
        n->ready = 0;
        strcpy(n->line[0], "NOT HERE YET: COPY YOUR CD IMAGE (.CUE AND .BIN)");
        strcpy(n->line[1], "INTO QUAKE, CD ON THE HUBDATA DRIVE");
    }
}

static void half_life(const char *data, game_note *n)
{
    static const char *const need[] = { "halflife.wad", "gfx.wad", "liblist.gam", "maps/c0a0.bsp" };
    n->ready = 1;
    if (!is_there(data, "Half-Life/valve")) {
        n->ready = 0;
        strcpy(n->line[0], "NOT HERE YET: COPY YOUR VALVE FOLDER");
        strcpy(n->line[1], "INTO HALF-LIFE ON THE HUBDATA DRIVE");
        return;
    }
    for (int i = 0; i < 4 && n->ready; i++) {
        char p[64];
        snprintf(p, sizeof(p), "Half-Life/valve/%s", need[i]);
        if (is_there(data, p))
            continue;
        n->ready = 0;
        snprintf(n->line[0], sizeof(n->line[0]), "VALVE/%s IS MISSING:", need[i]);
        strcpy(n->line[1], "WAS THE WHOLE FOLDER COPIED?");
    }
    if (!n->ready)
        return;
    int saves = count(data, "Half-Life/valve/save", ".sav");
    if (saves)
        snprintf(n->line[0], sizeof(n->line[0]), "%d SAVED GAME%s", saves, saves == 1 ? "" : "S");
    else
        strcpy(n->line[0], "READY FOR A NEW GAME");
}

/* ---- the N64 ---- */

int mario_rom(const char *path)
{
    unsigned char b[64], h[64];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(b, 1, sizeof(b), f) : 0;
    long size = f && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : 0;
    if (f)
        fclose(f);
    if (n != sizeof(b))
        return 0;
    /* (.v64 has each pair of bytes the other way round, .n64 each four) */
    int turned = b[0] == 0x37 && b[1] == 0x80 ? 1 : b[0] == 0x40 && b[3] == 0x80 ? 3 : 0;
    for (size_t i = 0; i < sizeof(b); i++)
        h[i] = b[i ^ turned];
    if (h[0] != 0x80 || strncasecmp((const char *)h + 0x20, "SUPER MARIO 64", 14))
        return 0;
    return h[0x3e] == 'E' && size == 8 << 20 ? 1 : 2;
}

/* The most stars that one of the four saved games has; -1: there are none. (512 bytes as on the cartridge: each file
 * twice, 56 bytes, "DA" near its end. In it, what was done in the castle, and a byte for each course.) */
static int stars(const char *data)
{
    unsigned char b[512];
    char p[512];
    int most = -1;
    snprintf(p, sizeof(p), "%s/Mario-64/Saves/mario64.eep", data);
    FILE *f = fopen(p, "rb");
    size_t n = f ? fread(b, 1, sizeof(b), f) : 0;
    if (f)
        fclose(f);
    for (size_t i = 0; n == sizeof(b) && i < 8; i++) {
        const unsigned char *s = b + i * 56;
        int count = 0;
        if (s[52] != 0x44 || s[53] != 0x41 || !(s[11] & 1))    /* (flag 1: somebody has played it) */
            continue;
        count += __builtin_popcount(s[8] & 0x7f);
        for (int c = 0; c < 25; c++)
            count += __builtin_popcount(s[12 + c] & 0x7f);      /* (the eighth: its cannon is open) */
        most = count > most ? count : most;
    }
    return most;
}

static void mario_64(const char *data, game_note *n)
{
    static const char *const program = "/usr/share/rm64/rm64.parts";
    const char *other = getenv("HUB_MARIO");    /* (tests) */
    char p[512], f[800];
    int best = 0;
    if (access(other ? other : program, R_OK)) {
        strcpy(n->line[0], "THIS HUB WAS BUILT WITHOUT IT");
        return;
    }
    snprintf(p, sizeof(p), "%s/Mario-64", data);
    DIR *d = opendir(p);
    for (struct dirent *e; d && (e = readdir(d));) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || strcasecmp(e->d_name + l - 2, "64") || e->d_name[l - 4] != '.')
            continue;
        snprintf(f, sizeof(f), "%s/%s", p, e->d_name);
        int is = mario_rom(f);
        best = is == 1 || !best ? is : best;
    }
    if (d)
        closedir(d);
    if (best != 1) {
        strcpy(n->line[0], best ? "THIS IS NOT THE NORTH AMERICAN VERSION: COPY THAT ONE" : "NOT HERE YET: COPY YOUR SUPER MARIO 64 (.Z64)");
        strcpy(n->line[1], "INTO MARIO-64 ON THE HUBDATA DRIVE");
        return;
    }
    n->ready = 1;
    int s = stars(data);
    if (s >= 0)
        snprintf(n->line[0], sizeof(n->line[0]), "%d STAR%s", s, s == 1 ? "" : "S");
    else
        strcpy(n->line[0], "READY FOR A NEW GAME");
}

void game_look(const char *id, const char *data, game_note *n)
{
    memset(n, 0, sizeof(*n));
    if (!strcmp(id, "doom"))
        doom(data, n);
    else if (!strcmp(id, "quake"))
        quake(data, n);
    else if (!strcmp(id, "half-life"))
        half_life(data, n);
    else if (!strcmp(id, "mario-64"))
        mario_64(data, n);
}
