/*
 * hub-copy - games onto a data drive (HUBDATA).
 *
 *     hub-copy look stick|card FROM TO   what there is to copy
 *     hub-copy run stick|card FROM TO    copies it
 *
 * card: FROM is another HUBDATA: all of its folders. stick: whatever a person may have put on a
 * USB stick: folders as on HUBDATA or on a game's own card, or just a "valve" or "id1" folder, WADs,
 * soundfonts, a CD image (.cue and .bin) or Super Mario 64 (.z64) lying around, also in a folder called DOOM,
 * Quake or Mario-64.
 *
 * What is on TO already stays as it is: a saved game is never overwritten. Files are written
 * under another name first, and get their own when they are on the disk for sure: a batch at a time, as
 * waiting for each of Half-Life's 4,400 would take minutes. So there are no half files; and if the power went while many were
 * being copied (COPYING is still there), files of another size than the original are
 * copied again: they may never have got to the disk.
 *
 * It talks to hub-setup, in lines: see setup.c.
 */
#define _GNU_SOURCE
#include "games.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define COPYING ".hub-copying"
#define PART ".hubpart"
#define DEPTH 16
#define BATCH 256                       /* files, or... */
#define BATCH_BYTES (64u << 20)

enum { DOOM, QUAKE, HALF_LIFE, MARIO_64, OTHER, GAMES };

typedef struct {
    char *from, *to;    /* to: below the data drive */
    uint64_t size;
    struct timespec changed;
    mode_t mode;
    int game;
} job;

static struct {
    const char *from, *to;
    int stick, redo;            /* redo: the last time was cut short */
    job *jobs;
    size_t n, room;
    uint64_t bytes;
    int there, wads, cue, failed;       /* files that are on TO already; ... */
    uint64_t of[GAMES];
} C;

static int is_junk(const char *n)
{
    size_t l = strlen(n);
    return !strcmp(n, ".") || !strcmp(n, "..") || !strncmp(n, "._", 2) || !strcmp(n, COPYING) ||
           !strcasecmp(n, ".DS_Store") || !strncasecmp(n, ".Spotlight", 10) ||
           !strncasecmp(n, ".Trash", 6) || !strcasecmp(n, ".fseventsd") ||
           !strcasecmp(n, "System Volume Information") || !strcasecmp(n, "$RECYCLE.BIN") ||
           (l > 8 && !strcmp(n + l - 8, PART)) || (l > 7 && !strcmp(n + l - 7, ".rhltmp"));
}

static int ends(const char *n, const char *with)
{
    size_t l = strlen(n), m = strlen(with);
    return l > m && !strcasecmp(n + l - m, with);
}

static void add(const char *from, const char *to, const struct stat *s, int game)
{
    char p[PATH_MAX];
    struct stat t;
    snprintf(p, sizeof(p), "%s/%s", C.to, to);
    if (stat(p, &t) == 0 && !(C.redo && t.st_size != s->st_size)) {
        C.there++;
        return;
    }
    if (C.n == C.room) {
        C.room = C.room ? C.room * 2 : 256;
        if (!(C.jobs = realloc(C.jobs, C.room * sizeof(job))))
            abort();
    }
    C.jobs[C.n++] = (job){ strdup(from), strdup(to), (uint64_t)s->st_size, s->st_mtim, s->st_mode, game };
    C.bytes += (uint64_t)s->st_size;
    C.of[game] += (uint64_t)s->st_size;
    C.wads += game == DOOM && ends(to, ".wad");
    C.cue |= game == QUAKE && ends(to, ".cue");
}

/* A file, or a folder with all that is in it. */
static void take(const char *from, const char *to, int game, int depth)
{
    struct stat s;
    if (stat(from, &s))
        return;
    if (S_ISREG(s.st_mode)) {
        add(from, to, &s, game);
        return;
    }
    DIR *d = S_ISDIR(s.st_mode) && depth < DEPTH ? opendir(from) : NULL;
    if (!d)
        return;
    for (struct dirent *e; (e = readdir(d));) {
        char f[PATH_MAX], t[PATH_MAX];
        if (is_junk(e->d_name) ||
            snprintf(f, sizeof(f), "%s/%s", from, e->d_name) >= (int)sizeof(f) ||
            snprintf(t, sizeof(t), "%s/%s", to, e->d_name) >= (int)sizeof(t))
            continue;
        take(f, t, game, depth + 1);
    }
    closedir(d);
}

/* Of a Half-Life folder straight from a PC, only the games: not the program and its parts. */
static int half_life_part(const char *n)
{
    return !strncasecmp(n, "valve", 5) || !strncasecmp(n, "gearbox", 7) || !strncasecmp(n, "bshift", 6);
}

/* Where things go on HUBDATA, by their names: folders as they are there, as they were on hubs before
 * 30 December 2026, and as they are on the games' own cards (the same as the older ones). */
static const struct { const char *name, *to; int game; } folders[] = {
    { "WADs", "DOOM/WADs", DOOM }, { "SoundFonts", "DOOM/SoundFonts", DOOM }, { "rdoom", "DOOM/rdoom", DOOM },
    { "CD", "Quake/CD", QUAKE }, { "id1", "Quake/id1", QUAKE },
    { "Saves", "Mario-64/Saves", MARIO_64 },
}, files[] = {
    { "rdoom.env", "DOOM/rdoom.env", OTHER }, { "rquake.env", "Quake/rquake.env", OTHER },
    { "rhl.env", "Half-Life/rhl.env", OTHER }, { "rm64.env", "Mario-64/rm64.env", OTHER },
    { "hub.env", "hub.env", OTHER },
};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* Is there a file with this ending right in the folder? */
static int has(const char *folder, const char *ending)
{
    int yes = 0;
    DIR *d = opendir(folder);
    if (!d)
        return 0;
    for (struct dirent *e; (e = readdir(d));)
        yes |= ends(e->d_name, ending) && !is_junk(e->d_name);
    closedir(d);
    return yes;
}

/* TOP: the drive itself. Or its folder for a game, where on a stick things may lie in any order. */
enum { TOP, IN_DOOM, IN_QUAKE, IN_HALF_LIFE, IN_MARIO_64 };
static int inside_of(const char *n)
{
    return !strcasecmp(n, "DOOM") ? IN_DOOM : !strcasecmp(n, "Quake") ? IN_QUAKE
         : !strcasecmp(n, "Half-Life") ? IN_HALF_LIFE
         : !strcasecmp(n, "Mario-64") || !strcasecmp(n, "Mario 64") || !strcasecmp(n, "Super Mario 64") ? IN_MARIO_64 : -1;
}

static void find(const char *folder, int where)
{
    DIR *d = opendir(folder);
    int cue = has(folder, ".cue");      /* a .bin alone could be anything */
    if (!d)
        return;
    for (struct dirent *e; (e = readdir(d));) {
        const char *n = e->d_name;
        char f[PATH_MAX], t[PATH_MAX] = "";
        struct stat s;
        int game = OTHER, inside = -1;
        if (is_junk(n) || snprintf(f, sizeof(f), "%s/%s", folder, n) >= (int)sizeof(f) || stat(f, &s))
            continue;
        if (S_ISDIR(s.st_mode)) {
            for (size_t i = 0; i < COUNT(folders); i++)
                if (!strcasecmp(n, folders[i].name)) {
                    snprintf(t, sizeof(t), "%s", folders[i].to);
                    game = folders[i].game;
                }
            if (t[0])
                ;
            else if (!C.stick && where == TOP && inside_of(n) >= 0)     /* (the hub's own: all of it) */
                snprintf(t, sizeof(t), "%s", n), game = inside_of(n) - IN_DOOM;
            else if (half_life_part(n) && (where == TOP || where == IN_HALF_LIFE))
                snprintf(t, sizeof(t), "Half-Life/%s", n), game = HALF_LIFE;
            else if (where == TOP)
                inside = inside_of(n);
            else if (where == IN_QUAKE)         /* (its other games) */
                snprintf(t, sizeof(t), "Quake/%s", n), game = QUAKE;
            else if (where == IN_DOOM && has(f, ".wad"))    /* (an add-on in a folder) */
                snprintf(t, sizeof(t), "DOOM/WADs/%s", n), game = DOOM;
            if (t[0])
                take(f, t, game, 1);
            else if (inside >= 0)
                find(f, inside);
            continue;
        }
        for (size_t i = 0; i < COUNT(files); i++)
            if (!strcasecmp(n, files[i].name))
                snprintf(t, sizeof(t), "%s", files[i].to);
        /* (passwords: from the hub's own card to its SSD, not from somebody's stick) */
        if (!C.stick && where == TOP && (!strcasecmp(n, "wifi.conf") || !strcasecmp(n, "login")))
            snprintf(t, sizeof(t), "%s", n);
        if (t[0])
            ;
        else if (C.stick && ends(n, ".wad") && where <= IN_DOOM)
            snprintf(t, sizeof(t), "DOOM/WADs/%s", n), game = DOOM;
        else if (C.stick && ends(n, ".sf2") && where <= IN_DOOM)
            snprintf(t, sizeof(t), "DOOM/SoundFonts/%s", n), game = DOOM;
        else if ((ends(n, ".cue") || (cue && ends(n, ".bin"))) && ((C.stick && where == TOP) || where == IN_QUAKE))
            snprintf(t, sizeof(t), "Quake/CD/%s", n), game = QUAKE;
        else if (C.stick && (where == TOP || where == IN_MARIO_64) && mario_rom(f) == 1)
            snprintf(t, sizeof(t), "Mario-64/%s", n), game = MARIO_64;
        else if (where == IN_QUAKE)
            snprintf(t, sizeof(t), "Quake/%s", n), game = QUAKE;
        if (t[0])
            add(f, t, &s, game);
    }
    closedir(d);
}

static const char *amount(uint64_t b, char out[16])
{
    if (b >= 1000000000)
        snprintf(out, 16, "%.1f GB", (double)b / 1e9);
    else
        snprintf(out, 16, "%d MB", (int)((b + 999999) / 1000000));
    return out;
}

/* "2 WADS, 45 MB": what is new, a line for each game. */
static void tell(void)
{
    char a[16];
    if (C.of[DOOM] || C.wads) {
        printf("line DOOM: ");
        if (C.wads)
            printf("%d WAD%s, ", C.wads, C.wads == 1 ? "" : "S");
        printf("%s\n", amount(C.of[DOOM], a));
    }
    if (C.of[QUAKE])
        printf("line QUAKE: %s%s\n", C.cue ? "A CD IMAGE, " : "", amount(C.of[QUAKE], a));
    if (C.of[HALF_LIFE])
        printf("line HALF-LIFE: %s\n", amount(C.of[HALF_LIFE], a));
    if (C.of[MARIO_64])
        printf("line MARIO 64: %s\n", amount(C.of[MARIO_64], a));
}

static int room_for_it(void)
{
    struct statvfs v;
    /* (small files take whole blocks: 32 KB each at most) */
    return statvfs(C.to, &v) == 0 &&
           (uint64_t)v.f_bavail * v.f_frsize > C.bytes + C.n * 32768 + (16 << 20);
}

static int look(void)
{
    char a[16];
    if (!C.n && !C.there) {
        printf("line NO GAMES FOUND ON THE STICK.\nline \n");
        printf("line WHAT THE HUB LOOKS FOR: A \"VALVE\" FOLDER, WADS, A QUAKE CD IMAGE\n");
        printf("line (.CUE AND .BIN) OR ITS \"ID1\" FOLDER, SUPER MARIO 64 (.Z64), OR FOLDERS AS ON HUBDATA.\n");
        printf("say BACK\n");
        return 0;
    }
    if (!C.n) {
        printf("line ALL OF IT IS IN THE HUB ALREADY.\nsay BACK\n");
        return 0;
    }
    tell();
    if (C.there)
        printf("line \nline %d FILE%s ALREADY IN THE HUB: %s AS %s.\n", C.there,
               C.there == 1 ? " IS" : "S ARE", C.there == 1 ? "IT STAYS" : "THEY STAY",
               C.there == 1 ? "IT IS" : "THEY ARE");
    if (!room_for_it()) {
        printf("warn THERE ISN'T ENOUGH ROOM FOR %s.\nsay BACK\n", amount(C.bytes, a));
        return 0;
    }
    printf("ask COPY %s\n", amount(C.bytes, a));
    return 0;
}

static uint64_t copied;

static void progress(const job *j)
{
    static const char *const names[GAMES] = { "DOOM", "QUAKE", "HALF-LIFE", "MARIO 64", "SETTINGS" };
    static int last = -1;
    int percent = C.bytes ? (int)(copied * 99 / C.bytes) : 0;
    if (percent != last)
        printf("progress %d COPYING %s\n", percent, names[j->game]);
    last = percent;
}

static int make_folders(char *path, size_t root)
{
    for (char *p = path + root + 1; (p = strchr(p, '/')); p++) {
        *p = 0;
        int bad = mkdir(path, 0755) && errno != EEXIST;
        *p = '/';
        if (bad)
            return -1;
    }
    return 0;
}

/* The ones that still have the other name. */
static struct { const job *j[BATCH]; int n; uint64_t bytes; } W;

/* Waits until they are on the disk, and names them. */
static int name_them(int fd)
{
    char to[PATH_MAX], part[PATH_MAX + 16];
    if (W.n && syncfs(fd))
        return -1;
    for (int i = 0; i < W.n; i++) {
        snprintf(to, sizeof(to), "%s/%s", C.to, W.j[i]->to);
        snprintf(part, sizeof(part), "%s%s", to, PART);
        if (rename(part, to)) {
            fprintf(stderr, "hub-copy: %s: %s\n", to, strerror(errno));
            C.failed++;
        }
    }
    W.n = 0;
    W.bytes = 0;
    return 0;
}

static int copy(const job *j)
{
    static uint8_t b[1 << 20];
    char to[PATH_MAX], part[PATH_MAX + 16];
    uint64_t done = 0;
    ssize_t n = -1;
    if (snprintf(to, sizeof(to), "%s/%s", C.to, j->to) >= (int)sizeof(to) ||
        make_folders(to, strlen(C.to)))
        return -1;
    snprintf(part, sizeof(part), "%s%s", to, PART);
    int in = open(j->from, O_RDONLY | O_CLOEXEC);
    int out = in < 0 ? -1 : open(part, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out >= 0) {
        while ((n = read(in, b, sizeof(b))) > 0) {
            if (write(out, b, (size_t)n) != n) {
                n = -1;
                break;
            }
            done += (uint64_t)n;
            copied += (uint64_t)n;
            progress(j);
            if (done % (64 << 20) == 0)
                fdatasync(out);     /* (so that the bar tells the truth) */
        }
        /* its date too: the Half-Life launcher sets the clock by the newest save */
        const struct timespec times[2] = { j->changed, j->changed };
        futimens(out, times);
    }
    int e = errno;
    if (in >= 0)
        close(in);
    int bad = out < 0 || n < 0 || done != j->size;
    if (out >= 0 && close(out))
        bad = 1;
    if (!bad) {
        W.j[W.n++] = j;
        W.bytes += done;
        return 0;
    }
    if (out >= 0)
        unlink(part);
    copied += j->size - (done < j->size ? done : j->size);
    errno = e;
    return -1;
}

static int run(void)
{
    char mark[PATH_MAX], a[16];
    int full = 0;
    if (!room_for_it()) {
        printf("fail THERE ISN'T ENOUGH ROOM FOR %s\n", amount(C.bytes, a));
        return 1;
    }
    snprintf(mark, sizeof(mark), "%s/%s", C.to, COPYING);
    int fd = open(mark, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0 || syncfs(fd)) {
        printf("fail THE GAMES' DRIVE CAN'T BE WRITTEN TO: %s\n", strerror(errno));
        return 1;
    }
    for (size_t i = 0; i < C.n && !full; i++) {
        if (copy(&C.jobs[i])) {
            fprintf(stderr, "hub-copy: %s: %s\n", C.jobs[i].from, strerror(errno));
            C.failed++;
            full = errno == ENOSPC || errno == EROFS;
        }
        if ((W.n == BATCH || W.bytes >= BATCH_BYTES) && name_them(fd))
            break;              /* (and it will fail again below) */
    }
    printf("progress 99 FINISHING\n");
    if (name_them(fd) || syncfs(fd)) {
        printf("fail THE GAMES' DRIVE CAN'T BE WRITTEN TO: %s\n", strerror(errno));
        return 1;
    }
    close(fd);
    unlink(mark);
    sync();
    tell();
    if (C.failed)
        printf("warn %d FILE%s COULD NOT BE COPIED.\n", C.failed, C.failed == 1 ? "" : "S");
    return 0;
}

int main(int argc, char **argv)
{
    char mark[PATH_MAX];
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc != 5 || (strcmp(argv[1], "look") && strcmp(argv[1], "run")) ||
        (strcmp(argv[2], "stick") && strcmp(argv[2], "card"))) {
        fprintf(stderr, "usage: hub-copy look|run stick|card FROM TO\n");
        return 2;
    }
    C.stick = !strcmp(argv[2], "stick");
    C.from = argv[3];
    C.to = argv[4];
    snprintf(mark, sizeof(mark), "%s/%s", C.to, COPYING);
    C.redo = access(mark, F_OK) == 0;
    find(C.from, TOP);
    return !strcmp(argv[1], "look") ? look() : run();
}
