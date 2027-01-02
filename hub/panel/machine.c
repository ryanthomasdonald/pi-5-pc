/* machine.c - see machine.h. */
#include "machine.h"
#include "disks.h"
#include "sensors.h"
#include "settings.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <linux/wireless.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

/* How busy each core was since the last time, and all of them, in percent: the time that passed without
 * the time it slept, which the kernel knows exactly. (What it was busy with are only samples.) */
static void load(hub_state *s)
{
    static double before[5], at;
    struct timespec t;
    char l[256];
    clock_gettime(CLOCK_MONOTONIC, &t);
    double now = (double)t.tv_sec + (double)t.tv_nsec / 1e9, passed = (now - at) * (double)sysconf(_SC_CLK_TCK);
    FILE *f = fopen("/proc/stat", "r");
    s->cpu_load = s->core[0] = s->core[1] = s->core[2] = s->core[3] = -1;
    if (!f)
        return;
    while (fgets(l, sizeof(l), f)) {
        long long idle, wait;
        int k, n = 0;
        if (sscanf(l, "cpu%d %*d %*d %*d %lld %lld%n", &k, &idle, &wait, &n) != 3 || k < 0 || k > 3)
            continue;
        double d = (double)(idle + wait) - before[k];
        before[k] = (double)(idle + wait);
        if (at > 0 && passed > 0) {
            int v = (int)(100 * (1 - d / passed) + 0.5);
            s->core[k] = v < 0 ? 0 : v > 100 ? 100 : v;
        }
    }
    fclose(f);
    at = now;
    if (s->core[3] >= 0)
        s->cpu_load = (s->core[0] + s->core[1] + s->core[2] + s->core[3] + 2) / 4;
}

static void memory(hub_state *s)
{
    char l[128];
    long all = 0, left = 0;
    FILE *f = fopen("/proc/meminfo", "r");
    while (f && fgets(l, sizeof(l), f)) {
        sscanf(l, "MemTotal: %ld", &all);
        sscanf(l, "MemAvailable: %ld", &left);
    }
    if (f)
        fclose(f);
    s->ram_mb = (int)(all / 1024);
    s->ram_used_mb = (int)((all - left) / 1024);
}

/* The Pi's own warnings, from its firmware (as "vcgencmd get_throttled"): too little voltage, too hot. */
static void power(hub_state *s)
{
    static int fd = -2;
    uint32_t m[7] = { sizeof(m), 0, 0x00030046, 4, 0, 0, 0 };  /* (size, a request; which, its size...) */
    if (fd == -2)
        fd = open("/dev/vcio", O_RDONLY | O_CLOEXEC);
    s->power = POWER_UNKNOWN;
    if (fd < 0 || ioctl(fd, _IOWR(100, 0, char *), m) < 0 || m[1] != 0x80000000u || !(m[4] & 0x80000000u))
        return;
    s->power = m[5] & 1 ? POWER_LOW : m[5] & 0xC ? TOO_HOT : m[5] & 0x10000 ? POWER_WAS_LOW : POWER_FINE;
}

/* The first address another computer could use, and what it belongs to; one a Pi gave itself
 * (169.254...) only if there is no other. */
static void address(hub_state *s)
{
    struct ifaddrs *all, *a;
    char where[IFNAMSIZ] = "", l[256];
    s->ip[0] = s->wifi[0] = 0;
    s->link = NO_LINK;
    s->dbm = 0;
    if (getifaddrs(&all))
        return;
    for (a = all; a; a = a->ifa_next) {
        char ip[INET_ADDRSTRLEN];
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || a->ifa_flags & IFF_LOOPBACK)
            continue;
        inet_ntop(AF_INET, &((struct sockaddr_in *)(void *)a->ifa_addr)->sin_addr, ip, sizeof(ip));
        int own = !strncmp(ip, "169.254.", 8);
        if (!own || !s->ip[0]) {
            snprintf(s->ip, sizeof(s->ip), "%s", ip);
            snprintf(where, sizeof(where), "%s", a->ifa_name);
        }
        if (!own)
            break;
    }
    freeifaddrs(all);
    if (!where[0])
        return;
    s->link = where[0] == 'w' ? WIFI : CABLE;
    if (s->link != WIFI)
        return;
    FILE *f = fopen("/proc/net/wireless", "r");
    while (f && fgets(l, sizeof(l), f)) {
        char name[IFNAMSIZ + 1];
        float level;
        if (sscanf(l, " %16[^:]: %*x %*f %f", name, &level) == 2 && !strcmp(name, where))
            s->dbm = (int)level;
    }
    if (f)
        fclose(f);
    struct iwreq w = { 0 };
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    snprintf(w.ifr_name, sizeof(w.ifr_name), "%s", where);
    w.u.essid.pointer = s->wifi;
    w.u.essid.length = sizeof(s->wifi) - 1;
    if (fd < 0 || ioctl(fd, SIOCGIWESSID, &w) < 0)
        s->wifi[0] = 0;
    else
        s->wifi[w.u.essid.length < sizeof(s->wifi) ? w.u.essid.length : sizeof(s->wifi) - 1] = 0;
    if (fd >= 0)
        close(fd);
}

static void fans_now(hub_state *s)
{
    char d[200], p[240];
    int pwm = -1;
    s->fan_rpm = s->fan_percent = s->case_fans = -1;
    if (!sensors_named("pwmfan", FAN_COOLER, d, sizeof(d))) {
        snprintf(p, sizeof(p), "%s/fan1_input", d);
        s->fan_rpm = sensors_number(p);
        snprintf(p, sizeof(p), "%s/pwm1", d);
        pwm = sensors_number(p);
        s->fan_percent = pwm < 0 ? -1 : (pwm * 100 + 127) / 255;
    }
    s->case_speed = setting_int("HUB_CASE_FANS_WIRES", 2) == 4;
    if (!sensors_named(s->case_speed ? "pwmfan" : "gpio_fan", s->case_speed ? FAN_REAR : NULL, d, sizeof(d))) {
        snprintf(p, sizeof(p), "%s/pwm1", d);
        pwm = sensors_number(p);
        s->case_fans = pwm < 0 ? -1 : s->case_speed ? (pwm * 100 + 127) / 255 : pwm ? 100 : 0;
    }
}

/* Something is mounted there: it isn't the same disk as the folder it is in. */
static int mounted(const char *path)
{
    struct stat here, root;
    return stat(path, &here) == 0 && stat("/", &root) == 0 && here.st_dev != root.st_dev;
}

void machine_read(hub_state *s)
{
    static char disk[32];
    float cpu, ssd;
    if (!disk[0])
        disk_find(DISK_ROOT, disk);
    struct statvfs v;
    time_t t = time(NULL);
    struct timespec up;
    char mhz[200];

    sensors_warmth(&cpu, &ssd);
    s->cpu_temp = cpu < 0 ? -1 : (int)(cpu + 0.5f);
    s->ssd_temp = ssd < 0 ? -1 : (int)(ssd + 0.5f);
    load(s);
    memory(s);
    power(s);
    fans_now(s);
    snprintf(mhz, sizeof(mhz), "%s/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq", sensors_sys());
    s->cpu_mhz = sensors_number(mhz);
    s->cpu_mhz = s->cpu_mhz > 0 ? (s->cpu_mhz + 500) / 1000 : -1;
    clock_gettime(CLOCK_BOOTTIME, &up);
    s->up_s = (long)up.tv_sec;
    snprintf(s->name, sizeof(s->name), "%s", setting_of("HUB_NAME", "pi-hub"));
    s->ssd_size_gb = 0;
    s->on_ssd = !strncmp(disk, "nvme", 4);
    if (mounted("/data") && statvfs("/data", &v) == 0) {
        s->ssd_size_gb = (int)((v.f_blocks * (unsigned long long)v.f_frsize + 500000000) / 1000000000);
        s->ssd_used_gb = (int)(((v.f_blocks - v.f_bfree) * (unsigned long long)v.f_frsize + 500000000) / 1000000000);
    }
    address(s);
    /* a Pi that lost its power and has no clock battery starts in 1970: no time then */
    s->clock[0] = 0;
    if (t > 1767225600) /* 2026 */
        strftime(s->clock, sizeof(s->clock), s->twelve ? "%-I:%M" : "%H:%M", localtime(&t));
    s->half[0] = s->date[0] = 0;
    if (s->clock[0] && s->twelve)
        strftime(s->half, sizeof(s->half), "%p", localtime(&t));
    if (s->clock[0]) {
        strftime(s->date, sizeof(s->date), "%A, %B %-d", localtime(&t));
        if (fr_text_width(1, s->date) > FW)     /* (three Wednesdays in September) */
            strftime(s->date, sizeof(s->date), "%a, %B %-d", localtime(&t));
    }
}
