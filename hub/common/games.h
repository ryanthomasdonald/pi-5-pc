/* games.h - which games are on the data drive, and what is missing from the others. */
#ifndef HUB_GAMES_H
#define HUB_GAMES_H

#define NGAMES 4

typedef struct {
    int ready;
    char line[2][64];   /* to show under the title */
} game_note;

/* id: "doom", "quake", "half-life" or "mario-64"; data: where the drive is. */
void game_look(const char *id, const char *data, game_note *n);

/* Is this file (.z64, .n64, .v64) Super Mario 64? 0: no; 1: yes; 2: another country's version. */
int mario_rom(const char *path);

#endif
