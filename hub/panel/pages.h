/* pages.h - what the front screen shows. */
#ifndef PAGES_H
#define PAGES_H

#include "face.h"
#include "frame.h"

typedef struct {
    /* the machine; negative or empty: not known, and left out */
    char clock[8], half[4], date[32]; /* "21:47"; or "9:47" and "PM"; "FRIDAY, JANUARY 1" */
    int twelve;                 /* ...as somebody wants it */
    char ip[24], name[32], wifi[33]; /* address; the hub's name; the Wi-Fi's */
    enum { NO_LINK, CABLE, WIFI } link; /* how it is connected, at that address */
    int dbm;                    /* Wi-Fi: -40 is next to it, -85 barely; 0: not known */
    int cpu_temp, cpu_load, cpu_mhz, core[4]; /* core: each one's load */
    int ram_mb, ram_used_mb;
    enum { POWER_UNKNOWN, POWER_FINE, POWER_LOW, POWER_WAS_LOW, TOO_HOT } power;
    long up_s;
    int fan_rpm, fan_percent;   /* the cooler's */
    int case_fans;              /* percent; those that are only on or off: 0 or 100 */
    int case_speed;             /* they have any speed */
    int fahrenheit;             /* how to show temperatures (they are in C here) */
    int ssd_temp, ssd_used_gb, ssd_size_gb; /* where the games are: */
    int on_ssd;                             /* ...an SSD, or a card */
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
