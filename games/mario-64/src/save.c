/*
 * save.c - the cartridge's 512 bytes of memory for saved games, as a file.
 *
 * mario64.eep has the bytes in the N64's own order, as emulators (Mupen64Plus and others) and
 * cartridge readers have them: a save can go from one to the other and back.
 *
 * The game writes in the middle of playing, when a star is taken. A thread brings it to the card:
 * another name first, then in its place; so the power may go at any moment.
 */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <ultra64.h>
#include "sm64.h"
#include "game/save_file.h"
#include "bootrw.h"
#include "pi.h"

static struct {
    pthread_t thread;
    pthread_mutex_t lock;
    pthread_cond_t changed;
    uint8_t now[EEPROM_SIZE];   /* in the game's byte order */
    int dirty, stop, running;
    const char *text_name;      /* a text to write (pi_keep_text) */
    char *text;
    char path[256];
} S = { .lock = PTHREAD_MUTEX_INITIALIZER, .changed = PTHREAD_COND_INITIALIZER };

static void swap(void *p, size_t size)
{
#if !IS_BIG_ENDIAN
    uint8_t *b = p;
    for (size_t i = 0; i < size / 2; i++) {
        uint8_t t = b[i];
        b[i] = b[size - 1 - i];
        b[size - 1 - i] = t;
    }
#else
    (void)p, (void)size;
#endif
}

/* (the checksums are sums of bytes: they stay right) */
static void swap_all(uint8_t *bytes)
{
    struct SaveBuffer b;
    memcpy(&b, bytes, sizeof(b));
    for (int f = 0; f < NUM_SAVE_FILES; f++)
        for (int copy = 0; copy < 2; copy++) {
            struct SaveFile *s = &b.files[f][copy];
            for (int i = 0; i < 3; i++)
                swap(&s->capPos[i], 2);
            swap(&s->flags, 4);
            swap(&s->signature.magic, 2);
            swap(&s->signature.chksum, 2);
        }
    for (int copy = 0; copy < 2; copy++) {
        struct MainMenuSaveData *m = &b.menuData[copy];
        for (int i = 0; i < NUM_SAVE_FILES; i++)
            swap(&m->coinScoreAges[i], 4);
        swap(&m->soundMode, 2);
        swap(&m->signature.magic, 2);
        swap(&m->signature.chksum, 2);
    }
    memcpy(bytes, &b, sizeof(b));
}

static int write_file(const uint8_t *bytes)
{
    char other[sizeof(S.path) + 4];
    int ok = 0;

    snprintf(other, sizeof(other), "%s.new", S.path);
    rb_writable(1);
    int fd = open(other, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        ok = write(fd, bytes, EEPROM_SIZE) == EEPROM_SIZE && fsync(fd) == 0;
        ok = close(fd) == 0 && ok;
        ok = ok && rename(other, S.path) == 0;
    }
    if (!ok)
        fprintf(stderr, "save: %s: %s\n", S.path, strerror(errno));
    rb_writable(0);
    return ok;
}

static void write_text(const char *name, const char *text)
{
    static int again;
    const char *dir = getenv("RM64_LOGS");
    char path[256], before[256];

    if (!dir || !*dir)
        return;
    snprintf(path, sizeof(path), "%s/%s", dir, name);
    snprintf(before, sizeof(before), "%s/before-%s", dir, name);
    rb_writable(1);
    if (!again++)
        rename(path, before);
    FILE *f = fopen(path, "w");
    if (f) {
        fputs(text, f);
        fflush(f);
        fsync(fileno(f));
        fclose(f);
    }
    rb_writable(0);
}

static void *keep(void *arg)
{
    uint8_t bytes[EEPROM_SIZE];

    pthread_mutex_lock(&S.lock);
    for (;;) {
        while (!S.dirty && !S.text && !S.stop)
            pthread_cond_wait(&S.changed, &S.lock);
        if (!S.dirty && S.text) {
            char *text = S.text;
            const char *name = S.text_name;
            S.text = NULL;
            pthread_mutex_unlock(&S.lock);
            write_text(name, text);
            free(text);
            pthread_mutex_lock(&S.lock);
            continue;
        }
        if (!S.dirty)
            break;
        /* (the game writes a file, its copy, then the scores: all of it at once) */
        pthread_mutex_unlock(&S.lock);
        if (!S.stop)
            usleep(50000);
        pthread_mutex_lock(&S.lock);
        memcpy(bytes, S.now, sizeof(bytes));
        S.dirty = 0;
        pthread_mutex_unlock(&S.lock);
        swap_all(bytes);
        write_file(bytes);
        pthread_mutex_lock(&S.lock);
    }
    pthread_mutex_unlock(&S.lock);
    return arg;
}

void pi_save_start(void)
{
    const char *dir = getenv("RM64_SAVES");
    snprintf(S.path, sizeof(S.path), "%s/mario64.eep", dir && *dir ? dir : ".");
    int fd = open(S.path, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        if (read(fd, S.now, sizeof(S.now)) != sizeof(S.now)) {
            fprintf(stderr, "save: %s is not 512 bytes long\n", S.path);
            memset(S.now, 0, sizeof(S.now));
        }
        close(fd);
        swap_all(S.now);
    }
    printf("save: %s%s\n", S.path, fd >= 0 ? "" : " (new)");
    S.running = pthread_create(&S.thread, NULL, keep, NULL) == 0;
}

void pi_save_read(int at, void *to, int n)
{
    if (at < 0 || n < 0 || at + n > EEPROM_SIZE)
        return;
    pthread_mutex_lock(&S.lock);
    memcpy(to, S.now + at, (size_t)n);
    pthread_mutex_unlock(&S.lock);
}

void pi_save_write(int at, const void *from, int n)
{
    if (at < 0 || n < 0 || at + n > EEPROM_SIZE)
        return;
    pthread_mutex_lock(&S.lock);
    if (memcmp(S.now + at, from, (size_t)n)) {
        memcpy(S.now + at, from, (size_t)n);
        S.dirty = 1;
        pthread_cond_signal(&S.changed);
    }
    pthread_mutex_unlock(&S.lock);
}

void pi_keep_text(const char *name, char *text)
{
    pthread_mutex_lock(&S.lock);
    free(S.text);               /* (an older one that nobody had the time for) */
    S.text = text;
    S.text_name = name;
    pthread_cond_signal(&S.changed);
    pthread_mutex_unlock(&S.lock);
}

void pi_save_stop(void)
{
    if (!S.running)
        return;
    pthread_mutex_lock(&S.lock);
    S.stop = 1;
    pthread_cond_signal(&S.changed);
    pthread_mutex_unlock(&S.lock);
    pthread_join(S.thread, NULL);
    S.running = 0;
}
