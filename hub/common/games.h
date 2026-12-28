/* games.h - which games are on the data drive, and what is missing from the others. */
#ifndef HUB_GAMES_H
#define HUB_GAMES_H

#define NGAMES 3

typedef struct {
    int ready;
    char line[2][64];   /* to show under the title */
} game_note;

/* id: "doom", "quake" or "half-life"; data: where the drive is. */
void game_look(const char *id, const char *data, game_note *n);

#endif
