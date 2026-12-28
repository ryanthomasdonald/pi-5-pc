/* disks.c - see disks.h. */
#define _GNU_SOURCE
#include "disks.h"

#include <glob.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

/* (tests: another folder than /sys) */
static const char *sys(void)
{
    const char *e = getenv("HUB_SYS");
    return e && *e ? e : "/sys";
}

static int root_disk(char name[32])
{
    const char *e = getenv("HUB_ROOT_DISK"); /* (tests) */
    char path[PATH_MAX], real[PATH_MAX], part[PATH_MAX + 16];
    struct stat st;
    if (e && *e)
        return snprintf(name, 32, "%s", e) >= 32 ? -1 : 0;
    if (stat("/", &st))
        return -1;
    snprintf(path, sizeof(path), "%s/dev/block/%u:%u", sys(), major(st.st_dev), minor(st.st_dev));
    if (!realpath(path, real))
        return -1;
    snprintf(part, sizeof(part), "%s/partition", real);
    if (access(part, F_OK) == 0)
        *strrchr(real, '/') = 0; /* a partition is a folder in its disk's */
    return snprintf(name, 32, "%s", strrchr(real, '/') + 1) >= 32 ? -1 : 0;
}

int disk_find(disk_kind kind, char name[32])
{
    char root[32] = "", pattern[PATH_MAX], real[PATH_MAX];
    int found = -1;
    glob_t g;
    if (kind == DISK_ROOT)
        return root_disk(name);
    root_disk(root);
    snprintf(pattern, sizeof(pattern), "%s/block/%s", sys(), kind == DISK_SSD ? "nvme*n*" : "sd*");
    if (glob(pattern, 0, NULL, &g) == 0)
        for (size_t i = 0; i < g.gl_pathc && found; i++) {
            const char *n = strrchr(g.gl_pathv[i], '/') + 1;
            if (!strcmp(n, root) || strlen(n) >= 32)
                continue;
            /* (a disk that is no stick, on some other connector: not that) */
            if (kind == DISK_STICK && (!realpath(g.gl_pathv[i], real) || !strstr(real, "/usb")))
                continue;
            strcpy(name, n);
            found = 0;
        }
    globfree(&g);
    return found;
}
