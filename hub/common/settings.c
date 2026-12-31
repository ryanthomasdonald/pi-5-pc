/* settings.c - see settings.h. */
#include "settings.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MOST 128

static struct { char name[40], value[160]; int put, written, dropped; } S[MOST];
static int n;

static int find(const char *name)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(S[i].name, name))
            return i;
    return -1;
}

static void set(const char *name, const char *value, int put)
{
    int i = find(name);
    if (i < 0) {
        if (n == MOST)
            return;
        i = n++;
        S[i].put = 0;
        S[i].dropped = 0;
        snprintf(S[i].name, sizeof(S[i].name), "%s", name);
    }
    snprintf(S[i].value, sizeof(S[i].value), "%s", value);
    S[i].put |= put;
    if (put)
        S[i].dropped = 0;
}

/* NAME=value, NAME="value" or NAME='value': as a shell reads it, but nothing else of a shell.
 * 1: it is one. */
static int line(const char *l, char name[40], char value[160])
{
    size_t k = 0, m = 0;
    while (*l == ' ' || *l == '\t')
        l++;
    while (isalnum((unsigned char)l[k]) || l[k] == '_')
        k++;
    if (!k || k >= 40 || l[k] != '=' || isdigit((unsigned char)*l))
        return 0;
    memcpy(name, l, k);
    name[k] = 0;
    l += k + 1;
    char quote = *l == '"' || *l == '\'' ? *l++ : 0;
    while (*l && *l != '\n' && *l != '\r' && m < 159 &&
           (quote ? *l != quote : *l != ' ' && *l != '\t' && *l != '#'))
        value[m++] = *l++;
    value[m] = 0;
    return 1;
}

int settings_read(const char *path)
{
    char l[512], name[40], value[160];
    FILE *f = fopen(path, "r");
    n = 0;
    if (!f)
        return -1;
    while (fgets(l, sizeof(l), f))
        if (line(l, name, value))
            set(name, value, 0);
    fclose(f);
    return 0;
}

const char *setting_of(const char *name, const char *otherwise)
{
    int i = find(name);
    const char *v = i >= 0 ? S[i].value : getenv(name);
    return v && *v ? v : otherwise;
}

int setting_int(const char *name, int otherwise)
{
    const char *v = setting_of(name, NULL);
    char *end;
    long x = v ? strtol(v, &end, 10) : 0;
    return v && end != v && !*end ? (int)x : otherwise;
}

void setting_put(const char *name, const char *value) { set(name, value, 1); }

void setting_drop(const char *name)
{
    int i = find(name);
    if (i >= 0) {
        S[i].value[0] = 0;
        S[i].put = 0;
        S[i].dropped = 1;
    }
}

int setting_user_colour(const char *v)
{
    return v && !strncmp(v, "user", 4) && v[4] >= '1' && v[4] < '1' + USER_COLOURS && !v[5] ? v[4] - '0' : 0;
}

const char *setting_colour(const char *v)
{
    char name[40];
    int i = setting_user_colour(v);
    if (!i)
        return v;
    snprintf(name, sizeof(name), "HUB_LIGHTS_USER_%d", i);
    return setting_of(name, USER_COLOUR_FIRST);
}

static void put_line(FILE *o, const char *name, const char *value)
{
    /* (quotes only where a shell needs them; none of our values has a quote in it) */
    int plain = 1;
    for (const char *p = value; *p; p++)
        plain &= isalnum((unsigned char)*p) || strchr("._-+:/,", *p) != NULL;
    fprintf(o, plain ? "%s=%s\n" : "%s='%s'\n", name, value);
}

int settings_write(const char *from, const char *to)
{
    char part[300], l[512], name[40], value[160];
    if (snprintf(part, sizeof(part), "%s.new", to) >= (int)sizeof(part))
        return -1;
    FILE *in = fopen(from, "r"), *out = fopen(part, "w");
    int ends = 1;
    if (!out) {
        if (in)
            fclose(in);
        return -1;
    }
    for (int i = 0; i < n; i++)
        S[i].written = 0;
    while (in && fgets(l, sizeof(l), in)) {
        int i = line(l, name, value) ? find(name) : -1;
        size_t k = strlen(l);
        if (i >= 0 && S[i].dropped)
            continue;
        if (i >= 0 && S[i].put && strcmp(S[i].value, value)) {
            put_line(out, name, S[i].value);
            k = 0;
        } else
            fputs(l, out);
        if (i >= 0)
            S[i].written = 1;
        ends = !k || l[k - 1] == '\n';
    }
    if (in)
        fclose(in);
    if (!ends)
        fputc('\n', out);
    for (int i = 0; i < n; i++)
        if (S[i].put && !S[i].written)
            put_line(out, S[i].name, S[i].value);
    int bad = ferror(out) | fflush(out) | fsync(fileno(out));
    if (fclose(out) || bad || rename(part, to)) {
        unlink(part);
        return -1;
    }
    return 0;
}
