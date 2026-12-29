/* sensors.c - see sensors.h. */
#include "sensors.h"

#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

const char *sensors_sys(void)
{
    const char *e = getenv("HUB_SYS");
    return e && *e ? e : "/sys";
}

int sensors_text(const char *path, char *out, int n)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    char *r = fgets(out, n, f);
    fclose(f);
    if (r)
        out[strcspn(out, "\n")] = 0;
    return r ? 0 : -1;
}

int sensors_number(const char *path)
{
    char t[32], *end;
    if (sensors_text(path, t, sizeof(t)))
        return -1;
    long v = strtol(t, &end, 10);
    return end == t ? -1 : (int)v;
}

/* .../hwmon2/device -> ../../../cooling_fan */
static int belongs_to(const char *folder, const char *owner)
{
    char p[200], to[256];
    snprintf(p, sizeof(p), "%s/device", folder);
    ssize_t n = readlink(p, to, sizeof(to) - 1);
    if (n <= 0)
        return 0;
    to[n] = 0;
    char *last = strrchr(to, '/');
    return !strcmp(last ? last + 1 : to, owner);
}

int sensors_named(const char *name, const char *owner, char *folder, size_t n)
{
    char p[200], is[32];
    int found = -1;
    glob_t g;
    snprintf(p, sizeof(p), "%s/class/hwmon/hwmon*", sensors_sys());
    if (glob(p, 0, NULL, &g) == 0)
        for (size_t i = 0; i < g.gl_pathc && found; i++) {
            if (snprintf(p, sizeof(p), "%s/name", g.gl_pathv[i]) < (int)sizeof(p) &&
                strlen(g.gl_pathv[i]) < n && !sensors_text(p, is, sizeof(is)) && !strcmp(is, name) &&
                (!owner || belongs_to(g.gl_pathv[i], owner))) {
                strcpy(folder, g.gl_pathv[i]);
                found = 0;
            }
        }
    globfree(&g);
    return found;
}

void sensors_warmth(float *cpu, float *ssd)
{
    static char drive[200];
    static float ssd_was = -1;
    static time_t asked;
    char p[200];
    time_t t = time(NULL);
    snprintf(p, sizeof(p), "%s/class/thermal/thermal_zone0/temp", sensors_sys());
    int v = sensors_number(p);
    *cpu = v < 0 ? -1 : (float)v / 1000;
    /* (the drive itself is asked for this: not every second) */
    if (t < asked || t - asked >= 10) {
        asked = t;
        if (!drive[0]) {
            glob_t g;
            snprintf(p, sizeof(p), "%s/class/nvme/nvme0/hwmon*/temp1_input", sensors_sys());
            if (glob(p, 0, NULL, &g) == 0)
                snprintf(drive, sizeof(drive), "%s", g.gl_pathv[0]);
            globfree(&g);
        }
        v = drive[0] ? sensors_number(drive) : -1;
        if (v < 0)
            drive[0] = 0;       /* (looked for again next time) */
        ssd_was = v < 0 ? -1 : (float)v / 1000;
    }
    *ssd = ssd_was;
}
