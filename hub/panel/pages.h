/* pages.h - what the front screen shows. */
#ifndef PAGES_H
#define PAGES_H

#include "face.h"
#include "frame.h"

typedef struct {
    /* the machine; negative or empty: not known, and left out */
    char clock[8], half[4], ip[24]; /* "21:47"; or "9:47" and "PM" */
    int twelve;                 /* ...as somebody wants it */
    int cpu_temp, cpu_load, fan_rpm;
    int fahrenheit;             /* how to show temperatures (they are in C here) */
    int ssd_temp, ssd_used_gb, ssd_size_gb; /* where the games are: */
    int on_ssd;                             /* ...an SSD, or a card */
    /* the menu */
    char selected[24];
    int missing;                /* ...and its files aren't there */
    int not_a_game;             /* ...or it is something else in the menu */
    int games;
    int percent;                /* copying; -1: not known */
    /* the game being played */
    char map[24];
    int seconds, fps;
    int health, armour, ammo, cd_track; /* health < 0: the game doesn't tell (yet) */
    const face *marine; /* may be NULL */
} hub_state;

typedef struct {
    const char *name;
    void (*draw)(frame *f, const hub_state *s);
} page;

extern const page PAGES[];
extern const int NPAGES;
const page *page_named(const char *name);

#endif
