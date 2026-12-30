/* wifi.c - see wifi.h. wpa_supplicant's control socket: a command each way in a datagram
 * (its documentation: src/common/wpa_ctrl.h, "ctrl_iface"). */
#define _GNU_SOURCE
#include "wifi.h"

#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

static struct {
    int ask, hear;              /* commands; what happens */
    char mine[2][64];
    int joining, is_new;        /* its number, or -1 */
    int then_sae;               /* it may have WPA3 as well, to be tried next */
    double since, asked;
    int misses;
} F = { .ask = -1, .hear = -1, .joining = -1 };

static double seconds(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static int plug(int k)
{
    struct sockaddr_un me = { .sun_family = AF_UNIX }, it = { .sun_family = AF_UNIX };
    const char *e = getenv("HUB_WPA");
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        return -1;
    snprintf(F.mine[k], sizeof(F.mine[k]), "/tmp/hub-wifi-%d-%d", (int)getpid(), k);
    snprintf(me.sun_path, sizeof(me.sun_path), "%s", F.mine[k]);
    snprintf(it.sun_path, sizeof(it.sun_path), "%s", e && *e ? e : "/run/wpa_supplicant/wlan0");
    unlink(F.mine[k]);
    if (bind(fd, (struct sockaddr *)&me, sizeof(me)) || connect(fd, (struct sockaddr *)&it, sizeof(it))) {
        close(fd);
        unlink(F.mine[k]);
        return -1;
    }
    return fd;
}

/* One command, and its answer (without the line's end). -1: none, or "FAIL".
 * (It can take seconds: wpa_supplicant does one thing at a time, and waits for the driver.) */
static int ask_on(int fd, const char *command, char *answer, size_t size)
{
    struct pollfd p = { .fd = fd, .events = POLLIN };
    if (fd < 0)
        return -1;
    while (recv(fd, answer, size - 1, MSG_DONTWAIT) > 0)
        ;                       /* (too late, to one that gave up waiting: not the answer to this) */
    if (send(fd, command, strlen(command), 0) < 0)
        return -1;
    double until = seconds() + 8;
    for (;;) {
        if (poll(&p, 1, 200) > 0) {
            ssize_t n = recv(fd, answer, size - 1, 0);
            if (n < 0)
                return -1;
            answer[n] = 0;
            if (answer[0] == '<')       /* (something that happened, in between) */
                continue;
            if (n && answer[n - 1] == '\n')
                answer[n - 1] = 0;
            return strncmp(answer, "FAIL", 4) && strncmp(answer, "UNKNOWN", 7) ? 0 : -1;
        }
        if (seconds() > until)
            return -1;
    }
}

__attribute__((format(printf, 1, 2))) static int tell(const char *format, ...)
{
    char c[300], a[64];
    va_list v;
    va_start(v, format);
    int n = vsnprintf(c, sizeof(c), format, v);
    va_end(v);
    return n >= (int)sizeof(c) ? -1 : ask_on(F.ask, c, a, sizeof(a));
}

int wifi_open(void)
{
    char a[64];
    if (F.ask >= 0) {
        if (ask_on(F.ask, "PING", a, sizeof(a)) == 0)
            return 0;
        wifi_close();           /* (it was started again) */
    }
    F.ask = plug(0);
    F.hear = F.ask < 0 ? -1 : plug(1);
    if (F.hear >= 0 && ask_on(F.ask, "PING", a, sizeof(a)) == 0 &&
        ask_on(F.hear, "ATTACH", a, sizeof(a)) == 0)
        return 0;
    wifi_close();
    return -1;
}

void wifi_close(void)
{
    if (F.hear >= 0) {
        send(F.hear, "DETACH", 6, MSG_DONTWAIT);
        close(F.hear);
        unlink(F.mine[1]);
    }
    if (F.ask >= 0) {
        close(F.ask);
        unlink(F.mine[0]);
    }
    F.ask = F.hear = -1;
    F.joining = -1;
}

void wifi_look(void) { tell("SCAN"); }

/* "name=value" lines */
static int value_of(const char *all, const char *name, char *out, size_t size)
{
    size_t k = strlen(name);
    for (const char *l = all; l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL)
        if (!strncmp(l, name, k) && l[k] == '=') {
            snprintf(out, size, "%.*s", (int)strcspn(l + k + 1, "\n"), l + k + 1);
            return 0;
        }
    out[0] = 0;
    return -1;
}

/* A name as wpa_supplicant writes it: \" \\ \e \n \r \t \xNN. Into bytes; how many. */
static int unescape(const char *s, unsigned char out[32])
{
    int n = 0;
    for (; *s && n < 32; s++) {
        unsigned v = (unsigned char)*s;
        if (*s == '\\' && s[1]) {
            s++;
            v = *s == 'e' ? 27u : *s == 'n' ? '\n' : *s == 'r' ? '\r' : *s == 't' ? '\t' : (unsigned char)*s;
            if (*s == 'x' && sscanf(s + 1, "%2x", &v) == 1)
                s += 2;
        }
        out[n++] = (unsigned char)v;
    }
    return n;
}

static void name_it(wifi_net *w, const unsigned char *b, int n)
{
    for (int i = 0; i < n; i++) {
        sprintf(w->hex + 2 * i, "%02x", b[i]);
        w->name[i] = b[i] < 32 || b[i] == 127 ? '?' : (char)b[i];
    }
    w->hex[2 * n] = w->name[n] = 0;
}

static void what_lock(wifi_net *w, const char *flags)
{
    w->keys = (strstr(flags, "PSK") ? KEY_PSK : 0) | (strstr(flags, "SAE") ? KEY_SAE : 0) |
              (strstr(flags, "OWE") && !strstr(flags, "OWE-TRANS") ? KEY_OWE : 0);
    w->lock = w->keys & (KEY_PSK | KEY_SAE) ? LOCK_PASSWORD
            : w->keys & KEY_OWE ? LOCK_NONE
            : strstr(flags, "WEP") || strstr(flags, "EAP") || strstr(flags, "WPA") ? LOCK_OTHER : LOCK_NONE;
}

/* The known ones' numbers and names, for the list. */
static void mark_known(wifi_net *list, int n)
{
    char a[4096], *save = NULL;
    if (ask_on(F.ask, "LIST_NETWORKS", a, sizeof(a)))
        return;
    for (char *l = strtok_r(a, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        /* number, name, access point, flags, with tabs between them */
        char *name = strchr(l, '\t'), *end = name ? strchr(name + 1, '\t') : NULL;
        unsigned char b[32];
        wifi_net w = { 0 };
        if (!end || l[0] < '0' || l[0] > '9')
            continue;
        *name++ = *end = 0;
        name_it(&w, b, unescape(name, b));
        for (int i = 0; i < n; i++)
            if (!strcmp(list[i].hex, w.hex))
                list[i].known = atoi(l);
    }
}

static int stronger(const void *a, const void *b)
{
    const wifi_net *x = a, *y = b;
    return x->current != y->current ? y->current - x->current : y->dbm - x->dbm;
}

int wifi_list(wifi_net *list, int most)
{
    char a[2048], c[64] = "BSS FIRST MASK=0x1881", v[160];
    int n = 0;
    wifi_net cur = { 0 };
    if (ask_on(F.ask, "STATUS", a, sizeof(a)) == 0 && value_of(a, "wpa_state", v, sizeof(v)) == 0 &&
        !strcmp(v, "COMPLETED") && value_of(a, "ssid", v, sizeof(v)) == 0) {
        unsigned char b[32];
        name_it(&cur, b, unescape(v, b));
    }
    /* (one at a time: all together may be more than fits into an answer) */
    for (int i = 0; i < 500 && ask_on(F.ask, c, a, sizeof(a)) == 0 && a[0]; i++) {
        wifi_net w = { .known = -1 };
        unsigned char b[32];
        char id[16];
        if (value_of(a, "id", id, sizeof(id)))
            break;
        snprintf(c, sizeof(c), "BSS NEXT-%s MASK=0x1881", id);
        value_of(a, "level", v, sizeof(v));
        w.dbm = atoi(v);
        value_of(a, "flags", v, sizeof(v));
        what_lock(&w, v);
        value_of(a, "ssid", v, sizeof(v));
        int len = unescape(v, b), named = 0, k = 0;
        for (int j = 0; j < len; j++)
            named |= b[j];
        if (!named)
            continue;           /* (it doesn't say) */
        name_it(&w, b, len);
        w.current = !strcmp(w.hex, cur.hex);
        /* several access points with one name are one network */
        while (k < n && (strcmp(list[k].hex, w.hex) || list[k].lock != w.lock))
            k++;
        if (k < n) {
            list[k].keys |= w.keys;
            list[k].dbm = w.dbm > list[k].dbm ? w.dbm : list[k].dbm;
        } else if (n < most)
            list[n++] = w;
    }
    mark_known(list, n);
    qsort(list, (size_t)n, sizeof(*list), stronger);
    return n;
}

int wifi_current(char name[33], int *dbm)
{
    char a[2048], v[160];
    unsigned char b[32];
    wifi_net w;
    if (ask_on(F.ask, "STATUS", a, sizeof(a)) || value_of(a, "wpa_state", v, sizeof(v)) ||
        strcmp(v, "COMPLETED") || value_of(a, "ssid", v, sizeof(v)))
        return 0;
    name_it(&w, b, unescape(v, b));
    strcpy(name, w.name);
    *dbm = -100;
    if (ask_on(F.ask, "SIGNAL_POLL", a, sizeof(a)) == 0 && value_of(a, "RSSI", v, sizeof(v)) == 0)
        *dbm = atoi(v);
    return 1;
}

void wifi_hidden(wifi_net *n, const char *name, int open)
{
    memset(n, 0, sizeof(*n));
    name_it(n, (const unsigned char *)name, (int)strnlen(name, 32));
    n->hidden = 1;
    n->known = -1;
    n->lock = open ? LOCK_NONE : LOCK_PASSWORD;
    n->keys = open ? 0 : KEY_PSK | KEY_SAE;
}

int wifi_password_fits(const wifi_net *n, const char *password)
{
    size_t k = strlen(password);
    /* (only WPA3 has no rule for how long it is) */
    return n->keys & KEY_PSK ? k >= 8 && k <= 63 : k >= 1 && k <= 128;
}

int wifi_join(const wifi_net *n, const char *password)
{
    char a[64];
    int id = n->known, bad = 0;
    F.then_sae = 0;
    while (recv(F.hear, a, sizeof(a), MSG_DONTWAIT) > 0)
        ;                       /* (what was before) */
    F.is_new = id < 0;
    if (F.is_new) {
        if (ask_on(F.ask, "ADD_NETWORK", a, sizeof(a)))
            return -1;
        id = atoi(a);
        bad |= tell("SET_NETWORK %d ssid %s", id, n->hex);
    }
    if (n->hidden)
        bad |= tell("SET_NETWORK %d scan_ssid 1", id);
    if (F.is_new && n->lock == LOCK_PASSWORD) {
        int psk = n->keys & KEY_PSK, sae = n->keys & KEY_SAE;
        /* A network with both: WPA2 first, which is the more reliable one with the Pi's chip.
         * (802.11w: WPA3 insists on it, WPA2 may have it) */
        F.then_sae = psk && sae;
        bad |= tell("SET_NETWORK %d key_mgmt %s", id, psk ? "WPA-PSK WPA-PSK-SHA256" : "SAE");
        bad |= tell("SET_NETWORK %d ieee80211w %d", id, psk ? 1 : 2);
        if (psk)
            bad |= tell("SET_NETWORK %d psk \"%s\"", id, password);
        if (sae)
            bad |= tell("SET_NETWORK %d sae_password \"%s\"", id, password);
    } else if (F.is_new) {
        bad |= tell("SET_NETWORK %d key_mgmt %s", id, n->keys & KEY_OWE ? "OWE" : "NONE");
        if (n->keys & KEY_OWE)
            bad |= tell("SET_NETWORK %d ieee80211w 2", id);
    }
    F.joining = id;
    F.since = seconds();
    F.misses = 0;
    if (!bad && tell("SELECT_NETWORK %d", id) == 0)
        return 0;
    wifi_join_end(0);
    return -1;
}

/* It didn't work with WPA2: once more, with WPA3. */
static int now_sae(void)
{
    if (!F.then_sae)
        return 0;
    F.then_sae = 0;
    F.since = seconds();
    F.misses = 0;
    return !tell("DISABLE_NETWORK %d", F.joining) && !tell("SET_NETWORK %d key_mgmt SAE", F.joining) &&
           !tell("SET_NETWORK %d ieee80211w 2", F.joining) && !tell("SELECT_NETWORK %d", F.joining);
}

join_state wifi_join_state(void)
{
    char e[512], a[2048], v[32];
    ssize_t n;
    double t = seconds() - F.since;
    if (F.joining < 0)
        return JOIN_FAILED;
    while ((n = recv(F.hear, e, sizeof(e) - 1, MSG_DONTWAIT)) > 0) {
        e[n] = 0;
        if (strstr(e, "reason=WRONG_KEY") || strstr(e, "pre-shared key may be incorrect"))
            return JOIN_PASSWORD;
        if (strstr(e, "CTRL-EVENT-SSID-TEMP-DISABLED") || strstr(e, "CTRL-EVENT-ASSOC-REJECT") ||
            strstr(e, "CTRL-EVENT-AUTH-REJECT"))
            F.misses++;
        if (strstr(e, "CTRL-EVENT-NETWORK-NOT-FOUND") && t > (F.then_sae ? 6 : 12))
            return now_sae() ? JOIN_WAITS : JOIN_NOT_THERE;
    }
    if (seconds() - F.asked < 0.25)
        return JOIN_WAITS;
    F.asked = seconds();
    if (ask_on(F.ask, "STATUS", a, sizeof(a)) == 0 && value_of(a, "wpa_state", v, sizeof(v)) == 0 &&
        !strcmp(v, "COMPLETED") && value_of(a, "id", v, sizeof(v)) == 0 && atoi(v) == F.joining)
        return JOIN_DONE;
    if (F.misses < 3 && t <= (F.then_sae ? 25 : 40))
        return JOIN_WAITS;
    return now_sae() ? JOIN_WAITS : JOIN_FAILED;
}

void wifi_join_end(int keep)
{
    char a[4096], *save = NULL;
    if (F.joining < 0)
        return;
    if (!keep && F.is_new)
        tell("REMOVE_NETWORK %d", F.joining);
    /* where there is a choice: the one picked last. (SELECT_NETWORK switched the others off.) */
    if (ask_on(F.ask, "LIST_NETWORKS", a, sizeof(a)) == 0)
        for (char *l = strtok_r(a, "\n", &save); l; l = strtok_r(NULL, "\n", &save))
            if (l[0] >= '0' && l[0] <= '9') {
                if (keep)
                    tell("SET_NETWORK %d priority %d", atoi(l), atoi(l) == F.joining);
                if (!keep || atoi(l) != F.joining)
                    tell("ENABLE_NETWORK %d", atoi(l));
            }
    F.joining = -1;
    if (keep)
        tell("SAVE_CONFIG");
    else
        tell("RECONNECT");
}

void wifi_forget(int known)
{
    tell("REMOVE_NETWORK %d", known);
    tell("SAVE_CONFIG");
}
