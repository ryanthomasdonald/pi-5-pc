/* pages.h - what the front screen shows. */
#ifndef PAGES_H
#define PAGES_H

#include "face.h"
#include "frame.h"

#define LOADS 126               /* a dot each, and each a second */

typedef struct {
    /* the machine; negative or empty: not known, and left out */
    char clock[8], half[4], date[32]; /* "21:47"; or "9:47" and "PM"; "FRIDAY, JANUARY 1" */
    int twelve;                 /* ...as somebody wants it */
    char ip[24], wifi[33];      /* address; the Wi-Fi's name */
    enum { NO_LINK, CABLE, WIFI } link; /* how it is connected, at that address */
    int dbm;                    /* Wi-Fi: -40 is next to it, -85 barely; 0: not known */
    int cpu_temp, cpu_load, cpu_mhz, core[4]; /* core: each one's load */
    int ram_mb, ram_used_mb;
    int fan_rpm, fan_percent;   /* the cooler's */
    int case_fans;              /* percent; those that are only on or off: 0 or 100 */
    int case_speed;             /* they have any speed */
    int fahrenheit;             /* how to show temperatures (they are in C here) */
    int ssd_temp, ssd_used_gb, ssd_size_gb; /* where the games are: */
    int on_ssd;                             /* ...an SSD, or a card */
    int style;                  /* how the machine is shown: one of STATS */
    float turn;                 /* the fan in the picture: 0 to 1, from one blade to the next */
    int8_t loads[LOADS];        /* cpu_load, the last ones, now at the end; -1: not known */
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

/* The machine's page (stats.c), in several ways. */
extern const page STATS[];
extern const int NSTATS;
int stats_named(const char *name);      /* 0, the first, if there is none of this name */
void stats(frame *f, const hub_state *s);
int stats_turn(const hub_state *s);     /* there is a fan in it, which turns */

/* Parts of pages: */
void page_number(char out[16], int v, const char *unit);        /* "-" if it isn't known */
void page_warmth(char out[16], const hub_state *s, int c);
void page_name(frame *f, int x, int y, int room, const char *name, int on);     /* as much as fits */
void page_link(frame *f, int x1, int y, const hub_state *s);

#endif
