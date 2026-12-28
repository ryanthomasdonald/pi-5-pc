/* games.c - see games.h. The same files the games' own launchers look for. */
#include "games.h"

#include <dirent.h>
#include <stdio.h>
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
    int wads = count(data, "WADs", ".wad");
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
    else if (count(data, "CD", ".cue"))
        strcpy(n->line[0], "READY TO UNPACK FROM YOUR CD");
    else {
        n->ready = 0;
        strcpy(n->line[0], "NOT HERE YET: COPY YOUR CD IMAGE (.CUE AND .BIN)");
        strcpy(n->line[1], "INTO THE CD FOLDER OF THE HUBDATA DRIVE");
    }
}

static void half_life(const char *data, game_note *n)
{
    static const char *const need[] = { "halflife.wad", "gfx.wad", "liblist.gam", "maps/c0a0.bsp" };
    n->ready = 1;
    if (!is_there(data, "Half-Life/valve")) {
        n->ready = 0;
        strcpy(n->line[0], "NOT HERE YET: COPY YOUR VALVE FOLDER");
        strcpy(n->line[1], "INTO THE HALF-LIFE FOLDER OF THE HUBDATA DRIVE");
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

void game_look(const char *id, const char *data, game_note *n)
{
    memset(n, 0, sizeof(*n));
    if (!strcmp(id, "doom"))
        doom(data, n);
    else if (!strcmp(id, "quake"))
        quake(data, n);
    else if (!strcmp(id, "half-life"))
        half_life(data, n);
}
