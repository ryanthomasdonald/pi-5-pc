/*
 * hub-clone - the hub's system from one disk to another: from the SD card to the SSD.
 *
 *     hub-clone look FROM TO     what is on TO, and what would happen to it
 *     hub-clone run FROM TO      does it
 *
 * Copies the first two partitions (start files and system; nothing writes to either while the
 * hub runs), and reads them back to compare. The new disk gets an id of its own, in its
 * partition table and in cmdline.txt, where the kernel is told which disk to start from. The data
 * partition (HUBDATA) isn't copied: if TO has the hub already, its own one stays as it is.
 *
 * TO has no partition table until all is there and checked: a disk that was only half done
 * doesn't start, instead of starting half.
 *
 * It talks to hub-setup, in lines: see setup.c.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fs.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define SECTOR 512
#define CHUNK (4 << 20)
#define DATA_START 2097152u     /* 1 GiB: where HUBDATA starts, whatever comes before it */
#define LEAST (4000ull * 1000 * 1000)

typedef struct {
    int fd;
    const char *path;
    uint64_t bytes;
    uint8_t mbr[SECTOR];
} disk;

static int fail(const char *format, ...)
{
    va_list a;
    va_start(a, format);
    printf("fail ");
    vprintf(format, a);
    printf("\n");
    va_end(a);
    return 1;
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

/* Partition n (from 1): its start and size in sectors; 0: there is none. */
static uint32_t part(const uint8_t *mbr, int n, uint32_t *size)
{
    const uint8_t *e = mbr + 446 + 16 * (n - 1);
    int is_mbr = mbr[510] == 0x55 && mbr[511] == 0xAA;
    *size = is_mbr && e[4] ? le32(e + 12) : 0;
    return *size ? le32(e + 8) : 0;
}

static int disk_open(disk *d, const char *path, int flags)
{
    struct stat st;
    d->path = path;
    d->fd = open(path, flags | O_CLOEXEC);
    if (d->fd < 0 || fstat(d->fd, &st))
        return -1;
    d->bytes = (uint64_t)st.st_size;
    if (S_ISBLK(st.st_mode) && ioctl(d->fd, BLKGETSIZE64, &d->bytes))
        return -1;
    return pread(d->fd, d->mbr, SECTOR, 0) == SECTOR ? 0 : -1;
}

/* The hub's own disks have a first partition called HUBBOOT (in a FAT32 start sector). */
static int is_hub(const disk *d)
{
    uint8_t s[SECTOR];
    uint32_t size, start = part(d->mbr, 1, &size);
    return start && pread(d->fd, s, SECTOR, (off_t)start * SECTOR) == SECTOR &&
           (!memcmp(s + 71, "HUBBOOT ", 8) || !memcmp(s + 43, "HUBBOOT ", 8));
}

/* Its data partition, if that can stay: behind the new system. */
static int keeps_data(const disk *to, uint32_t end)
{
    uint32_t size, start = part(to->mbr, 3, &size);
    return is_hub(to) && start >= DATA_START && start >= end;
}

static uint32_t system_end(const disk *from)
{
    uint32_t size, start = part(from->mbr, 2, &size);
    return start ? start + size : 0;
}

static void text_of(const char *disk_path, const char *file, char *out, size_t n)
{
    char p[256];
    const char *name = strrchr(disk_path, '/');
    snprintf(p, sizeof(p), "/sys/block/%s/device/%s", name ? name + 1 : disk_path, file);
    FILE *f = fopen(p, "r");
    out[0] = 0;
    if (!f)
        return;
    if (fgets(out, (int)n, f))
        for (size_t l = strlen(out); l && (out[l - 1] == '\n' || out[l - 1] == ' ');)
            out[--l] = 0;
    fclose(f);
}

static int look(const disk *from, const disk *to)
{
    char model[64];
    int parts = 0;
    uint32_t size;
    text_of(to->path, "model", model, sizeof(model));
    if (!system_end(from) || !is_hub(from))
        return fail("THIS DOESN'T RUN FROM A HUB CARD");
    if (to->bytes < LEAST)
        return fail("THE SSD IS TOO SMALL: %d GB", (int)(to->bytes / 1000000000));
    printf("line %s, %d GB\n", model[0] ? model : "AN SSD", (int)(to->bytes / 1000000000));
    printf("line \n");
    if (keeps_data(to, system_end(from))) {
        printf("line THE HUB IS ON IT ALREADY.\n");
        printf("line ITS SYSTEM IS REPLACED BY THIS ONE. YOUR GAMES AND SAVES ON IT STAY,\n");
        printf("line AND WHAT IS ONLY ON THE CARD IS ADDED TO THEM.\n");
        printf("ask UPDATE IT\n");
        return 0;
    }
    for (int i = 1; i <= 4; i++)
        parts += part(to->mbr, i, &size) != 0;
    if (parts)
        printf("warn THERE IS SOMETHING ON IT. ALL OF THAT WILL BE ERASED.\n");
    else
        printf("line IT LOOKS EMPTY. IF ANYTHING IS ON IT, THAT WILL BE ERASED.\n");
    printf("line THE HUB, YOUR GAMES AND YOUR SAVES ARE COPIED FROM THE CARD.\n");
    printf("ask %s\n", parts ? "ERASE AND INSTALL" : "INSTALL");
    return 0;
}

/* (Fowler, Noll and Vo's, by the 8 bytes: only to find what came out different) */
static uint64_t mark(uint64_t h, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i + 8 <= n; i += 8) {
        uint64_t v;
        memcpy(&v, p + i, 8);
        h = (h ^ v) * 0x100000001b3ull;
        h ^= h >> 32;
    }
    return h;
}

static void progress(int percent, const char *what)
{
    static int last = -1;
    if (percent != last)
        printf("progress %d %s\n", percent, what);
    last = percent;
}

static int run(disk *from, disk *to)
{
    const uint64_t end = (uint64_t)system_end(from) * SECTOR;
    uint32_t boot_size, boot = part(from->mbr, 1, &boot_size), id, data_size;
    char was[32], is[32];
    uint8_t *b, sector[SECTOR] = { 0 };
    uint64_t h = 14695981039346656037ull, back = h;
    int changed = 0, keep = keeps_data(to, system_end(from));

    if (!end || !is_hub(from))
        return fail("THIS DOESN'T RUN FROM A HUB CARD");
    if (to->bytes < LEAST || to->bytes < end)
        return fail("THE SSD IS TOO SMALL");
    if (posix_memalign((void **)&b, 4096, CHUNK))
        return fail("OUT OF MEMORY");
    do {
        if (getentropy(&id, 4))
            return fail("NO RANDOM NUMBERS");
    } while (!id || id == le32(from->mbr + 440) || id == 0xffffffffu);
    snprintf(was, sizeof(was), "PARTUUID=%08x-", le32(from->mbr + 440));
    snprintf(is, sizeof(is), "PARTUUID=%08x-", id);

    /* no partition table, until all is well */
    if (pwrite(to->fd, sector, SECTOR, 0) != SECTOR || fsync(to->fd))
        return fail("THE SSD CAN'T BE WRITTEN TO: %s", strerror(errno));

    posix_fadvise(from->fd, 0, (off_t)end, POSIX_FADV_SEQUENTIAL);
    for (uint64_t at = SECTOR; at < end;) {
        size_t n = end - at < CHUNK ? (size_t)(end - at) : CHUNK;
        if (pread(from->fd, b, n, (off_t)at) != (ssize_t)n)
            return fail("THE CARD CAN'T BE READ: %s", strerror(errno));
        /* The id in cmdline.txt. (A small file starts at the start of a sector, and this is near
         * its start: it is never cut in two here.) */
        if (at < (uint64_t)(boot + boot_size) * SECTOR && at + n > (uint64_t)boot * SECTOR)
            for (uint8_t *p = b; (p = memmem(p, (size_t)(b + n - p), was, strlen(was)));) {
                memcpy(p, is, strlen(is));
                changed++;
            }
        h = mark(h, b, n);
        if (pwrite(to->fd, b, n, (off_t)at) != (ssize_t)n)
            return fail("THE SSD CAN'T BE WRITTEN TO: %s", strerror(errno));
        at += n;
        progress((int)(at * 70 / end), "COPYING THE SYSTEM");
    }
    if (!changed)
        return fail("NO CMDLINE.TXT WITH THE CARD'S ID ON THE CARD");
    if (fsync(to->fd))
        return fail("THE SSD CAN'T BE WRITTEN TO: %s", strerror(errno));

    /* back from the disk itself, not from memory */
    posix_fadvise(to->fd, 0, (off_t)end, POSIX_FADV_DONTNEED);
    for (uint64_t at = SECTOR; at < end;) {
        size_t n = end - at < CHUNK ? (size_t)(end - at) : CHUNK;
        if (pread(to->fd, b, n, (off_t)at) != (ssize_t)n)
            return fail("THE SSD CAN'T BE READ: %s", strerror(errno));
        back = mark(back, b, n);
        at += n;
        progress((int)(70 + at * 30 / end), "CHECKING THE COPY");
    }
    if (back != h)
        return fail("THE COPY ISN'T THE SAME AS THE CARD: IS THE SSD ALL RIGHT?");

    /* the table: the card's, with the new id, and the SSD's own data partition if it stays */
    memcpy(sector, from->mbr, SECTOR);
    memset(sector + 446 + 32, 0, 32);
    for (int i = 0; i < 4; i++)
        sector[440 + i] = (uint8_t)(id >> (8 * i));
    if (keep && part(to->mbr, 3, &data_size))
        memcpy(sector + 446 + 32, to->mbr + 446 + 32, 16);
    if (pwrite(to->fd, sector, SECTOR, 0) != SECTOR || fsync(to->fd))
        return fail("THE SSD CAN'T BE WRITTEN TO: %s", strerror(errno));
    /* (a file, in a test, has no partitions the kernel should know of) */
    if (ioctl(to->fd, BLKRRPART) && errno != ENOTTY && errno != EINVAL)
        return fail("THE SSD IS IN USE: SHUT DOWN AND TRY AGAIN");
    return 0;
}

int main(int argc, char **argv)
{
    disk from, to;
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc != 4 || (strcmp(argv[1], "look") && strcmp(argv[1], "run"))) {
        fprintf(stderr, "usage: hub-clone look|run FROM TO\n");
        return 2;
    }
    int doing = !strcmp(argv[1], "run");
    if (disk_open(&from, argv[2], O_RDONLY))
        return fail("THE CARD CAN'T BE READ: %s", strerror(errno));
    /* (O_EXCL: not while any of it is mounted) */
    if (disk_open(&to, argv[3], doing ? O_RDWR | O_EXCL : O_RDONLY))
        return fail(errno == EBUSY ? "THE SSD IS IN USE" : "THE SSD CAN'T BE READ: %s", strerror(errno));
    return doing ? run(&from, &to) : look(&from, &to);
}
