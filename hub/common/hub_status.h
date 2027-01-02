/*
 * hub_status.h - what a game tells the hub while it is played: for the front of the case.
 *
 * A few numbers in memory that both share (a file in RAM, named by HUB_STATUS). The game stores
 * them after each picture it has shown: no files and no system calls, but for opening it
 * once. Without HUB_STATUS (a game on its own card, or on a PC) nothing happens at all.
 *
 *     hub_status *hub = hub_status_open();
 *     if (hub) {
 *         hub->frames++;
 *         hub->health = 87;
 *     }
 *
 * Mario 64 has other things to count: armour is his stars, ammo his coins, cd_track his lives.
 *
 * Whoever reads makes the rest out of it: the frame rate, that the player was hurt.
 *
 * SPDX-License-Identifier: MIT
 * (It becomes part of games under versions 2 and 3 of the GPL, which don't mix.)
 */
#ifndef HUB_STATUS_H
#define HUB_STATUS_H

#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define HUB_STATUS_MAGIC 0x31425548u    /* "HUB1": this layout */

typedef struct {
    uint32_t magic;             /* set when the game has opened it */
    uint32_t frames;            /* pictures shown so far */
    int32_t playing;            /* 0: a title, a demo, loading: the rest means nothing */
    int32_t health, armour;
    int32_t ammo;               /* of the weapon in hand; -1: it needs none */
    int32_t cd_track;           /* playing now; 0: none */
    char map[16];
} hub_status;

static inline hub_status *hub_status_open(void)
{
    static hub_status *hub;
    static int tried;
    if (!tried) {
        const char *path = getenv("HUB_STATUS");
        struct stat st;
        int fd = path && *path ? open(path, O_RDWR | O_CLOEXEC) : -1;
        tried = 1;
        if (fd >= 0) {
            void *m = MAP_FAILED;
            if (fstat(fd, &st) == 0 && st.st_size >= (off_t)sizeof(hub_status))
                m = mmap(NULL, sizeof(hub_status), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            close(fd);
            if (m != MAP_FAILED) {
                hub = (hub_status *)m;
                hub->magic = HUB_STATUS_MAGIC;
            }
        }
    }
    return hub;
}

/* The map's name, as much of it as fits, when it isn't that one already. */
static inline void hub_status_map(hub_status *hub, const char *name)
{
    size_t n = strcspn(name, "./");
    if (n >= sizeof(hub->map))
        n = sizeof(hub->map) - 1;
    if (strncmp(hub->map, name, n) || hub->map[n]) {
        memset(hub->map, 0, sizeof(hub->map));
        memcpy(hub->map, name, n);
    }
}

#endif
