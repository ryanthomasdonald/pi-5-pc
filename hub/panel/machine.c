/* machine.c - see machine.h. */
#include "machine.h"
#include "disks.h"

#include <arpa/inet.h>
#include <glob.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

/* A number from a file; the kernel numbers these folders as it likes, so the file is
 * looked for once and remembered. -1 if there is none. */
typedef struct { const char *pattern; char path[128]; } sensor;

static long value(sensor *s)
{
    long v = -1;
    if (!s->path[0]) {
        glob_t g;
        if (glob(s->pattern, 0, NULL, &g) == 0)
            snprintf(s->path, sizeof(s->path), "%s", g.gl_pathv[0]);
        globfree(&g);
        if (!s->path[0])
            return -1;
    }
    FILE *f = fopen(s->path, "r");
    if (!f) {
        s->path[0] = 0;
        return -1;
    }
    if (fscanf(f, "%ld", &v) != 1)
        v = -1;
    fclose(f);
    return v;
}

static int degrees(sensor *s)
{
    long v = value(s);
    return v < 0 ? -1 : (int)((v + 500) / 1000);
}

/* How busy the processor was since the last time, in percent. */
static int load(void)
{
    static long long before_all, before_idle;
    long long n[8] = { 0 }, all = 0, idle;
    FILE *f = fopen("/proc/stat", "r");
    if (!f)
        return -1;
    int got = fscanf(f, "cpu %lld %lld %lld %lld %lld %lld %lld %lld", &n[0], &n[1], &n[2], &n[3],
                     &n[4], &n[5], &n[6], &n[7]);
    fclose(f);
    if (got < 5)
        return -1;
    for (int i = 0; i < 8; i++)
        all += n[i];
    idle = n[3] + n[4];
    long long d = all - before_all, di = idle - before_idle;
    int first = !before_all;
    before_all = all;
    before_idle = idle;
    return first || d <= 0 ? -1 : (int)(100 * (d - di) / d);
}

/* The first address another computer could use; one a Pi gave itself (169.254...) only
 * if there is no other. */
static void address(char *out, size_t n)
{
    struct ifaddrs *all, *a;
    out[0] = 0;
    if (getifaddrs(&all))
        return;
    for (a = all; a; a = a->ifa_next) {
        char ip[INET_ADDRSTRLEN];
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || a->ifa_flags & IFF_LOOPBACK)
            continue;
        inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr, ip, sizeof(ip));
        int own = !strncmp(ip, "169.254.", 8);
        if (!own || !out[0])
            snprintf(out, n, "%s", ip);
        if (!own)
            break;
    }
    freeifaddrs(all);
}

/* Something is mounted there: it isn't the same disk as the folder it is in. */
static int mounted(const char *path)
{
    struct stat here, root;
    return stat(path, &here) == 0 && stat("/", &root) == 0 && here.st_dev != root.st_dev;
}

void machine_read(hub_state *s)
{
    static sensor cpu = { "/sys/class/thermal/thermal_zone0/temp", "" },
                  fan = { "/sys/devices/platform/cooling_fan/hwmon/*/fan1_input", "" },
                  ssd = { "/sys/class/nvme/nvme0/hwmon*/temp1_input", "" };
    static time_t asked;
    static int ssd_temp = -1;
    static char disk[32];
    if (!disk[0])
        disk_find(DISK_ROOT, disk);
    struct statvfs v;
    time_t t = time(NULL);

    s->cpu_temp = degrees(&cpu);
    s->fan_rpm = (int)value(&fan);
    s->cpu_load = load();
    s->ssd_size_gb = 0;
    s->on_ssd = !strncmp(disk, "nvme", 4);
    /* (the drive itself is asked for this: not every second) */
    if (s->on_ssd && (t < asked || t - asked >= 10)) {
        asked = t;
        ssd_temp = degrees(&ssd);
    }
    if (mounted("/data") && statvfs("/data", &v) == 0) {
        s->ssd_size_gb = (int)(v.f_blocks * (unsigned long long)v.f_frsize / 1000000000);
        s->ssd_used_gb = (int)((v.f_blocks - v.f_bfree) * (unsigned long long)v.f_frsize / 1000000000);
    }
    s->ssd_temp = ssd_temp;
    address(s->ip, sizeof(s->ip));
    /* a Pi that lost its power and has no clock battery starts in 1970: no time then */
    s->clock[0] = 0;
    if (t > 1767225600) /* 2026 */
        strftime(s->clock, sizeof(s->clock), "%H:%M", localtime(&t));
}
