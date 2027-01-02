/*
 * console.c - stands in for the N64 around the game.
 *
 * The game was written for an operating system with threads that send each other messages: the
 * screen's start of a new picture, a finished task of the signal processor, a piece of the cartridge
 * that has arrived. Here one thread runs the game (the other cores draw), everything asked for
 * is there at once, and waiting for a message returns immediately. What took its place in the
 * game's own code: src/game/main.c, the threads, and crash_screen.c.
 *
 * A turn, 30 a second, as on the N64: the controller is read, the world moves on, its sound is made,
 * its picture is drawn and shown. The screen's own 60 (or any other) a second are waited for.
 */
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <ultra64.h>
#include "sm64.h"
#include "audio/external.h"
#include "audio/internal.h"
#include "audio/data.h"
#include "game/area.h"
#include "game/game_init.h"
#include "game/level_update.h"
#include "game/main.h"
#include "game/memory.h"
#include "game/sound_init.h"
#include "buffers/buffers.h"
#include "game/object_list_processor.h"
#include "input.h"
#include "music.h"
#include "pi.h"
#include "rdp.h"
#include "stats.h"
#include "video.h"

#define POOL_SIZE (16 * 1024 * 1024)    /* (the N64 had 1.4 MB for this; pointers are larger here, memory too) */
#define TURN (1 / 30.0)

/* ---------------------------------------------------- what main.c had */

OSThread D_80339210, gIdleThread, gMainThread, gGameLoopThread, gSoundThread;
OSIoMesg gDmaIoMesg;
OSMesg gMainReceivedMesg;
OSMesgQueue gDmaMesgQueue, gSIEventMesgQueue, gPIMesgQueue, gIntrMesgQueue, gSPTaskMesgQueue;
OSMesg gDmaMesgBuf[1], gPIMesgBuf[32], gSIEventMesgBuf[1], gIntrMesgBuf[16], gUnknownMesgBuf[16];
struct VblankHandler *gVblankHandler1, *gVblankHandler2;
struct SPTask *gActiveSPTask;
u32 gNumVblanks;
extern s16 *gCurrAiBuffer;              /* (src/audio/external.c) */
s8 gResetTimer, gNmiResetBarsTimer, gDebugLevelSelect, D_8032C650, gShowProfiler, gShowDebugText;

float gScreenAspect = 4.0f / 3.0f;
u64 osClockRate = 62500000;
u64 gGfxSPTaskOutputBuffer[1];          /* (the addresses are taken, nothing more) */
u64 rspF3DBootStart[1], rspF3DBootEnd[1], rspF3DStart[1], rspF3DDataStart[1];
u64 rspAspMainStart[1], rspAspMainDataStart[1], rspAspMainDataEnd[1];

/* ---------------------------------------------------- small things */

double pi_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

int pi_setting(const char *name, int otherwise)
{
    const char *e = getenv(name);
    return e && *e ? atoi(e) : otherwise;
}

/* The synthesizer's work, for the statistics (MUSIC): seconds spent, and how many of sound that made. */
static volatile double sound_work, sound_made;

void rm_load(double *cpu_seconds, double *audio_seconds)
{
    *cpu_seconds = sound_work;
    *audio_seconds = sound_made;
}

static void sleep_until(double when)
{
    struct timespec t = { (time_t)when, (long)((when - floor(when)) * 1e9) };
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &t, NULL) != 0)
        ;
}

OSTime osGetTime(void)
{
    return (OSTime)(pi_now() * (double)osClockRate);
}

uintptr_t osVirtualToPhysical(void *p)
{
    return (uintptr_t)p;
}

void osInvalDCache(UNUSED void *p, UNUSED size_t n) {}
void osInvalICache(UNUSED void *p, UNUSED size_t n) {}
void osWritebackDCache(UNUSED void *p, UNUSED size_t n) {}
void osWritebackDCacheAll(void) {}
void osViSetSpecialFeatures(UNUSED u32 what) {}
void osViBlack(UNUSED u8 on) {}
void osViSwapBuffer(UNUSED void *buffer) {}

/* ---------------------------------------------------- messages, the cartridge */

void osCreateMesgQueue(OSMesgQueue *q, OSMesg *buf, s32 n)
{
    q->validCount = q->first = 0;
    q->msgCount = n;
    q->msg = buf;
}

void osSetEventMesg(UNUSED OSEvent e, UNUSED OSMesgQueue *q, UNUSED OSMesg m) {}

s32 osSendMesg(OSMesgQueue *q, OSMesg m, UNUSED s32 wait)
{
    if (q->validCount >= q->msgCount)
        return -1;
    q->msg[(q->first + q->validCount) % q->msgCount] = m;
    q->validCount++;
    return 0;
}

s32 osRecvMesg(OSMesgQueue *q, OSMesg *m, s32 wait)
{
    if (q->validCount == 0)
        return wait == OS_MESG_BLOCK ? 0 : -1;  /* (what one would wait for has happened) */
    if (m)
        *m = q->msg[q->first];
    q->first = (q->first + 1) % q->msgCount;
    q->validCount--;
    return 0;
}

/* (the game reads from the cartridge in round numbers, now and then past the end of what it is after:
 * that is fine here too, but the address sanitizer has to look away) */
#ifdef __SANITIZE_ADDRESS__
__attribute__((no_sanitize("address")))
static void from_cartridge(void *to, const void *from, size_t n)
{
    for (volatile size_t i = 0; i < n; i++)
        ((u8 *)to)[i] = ((const u8 *)from)[i];
}
#else
#define from_cartridge memcpy
#endif

s32 osPiStartDma(OSIoMesg *mb, UNUSED s32 priority, UNUSED s32 direction, uintptr_t from, void *to, size_t n, OSMesgQueue *q)
{
    from_cartridge(to, (const void *)from, n);
    return osSendMesg(q, mb, OS_MESG_NOBLOCK);
}

/* ---------------------------------------------------- the controller, saved games */

s32 osContInit(UNUSED OSMesgQueue *q, u8 *bits, OSContStatus *status)
{
    *bits = 1;
    memset(status, 0, sizeof(*status) * MAXCONTROLLERS);
    return 0;
}

s32 osContStartReadData(UNUSED OSMesgQueue *q)
{
    return 0;
}

void osContGetReadData(OSContPad *pad)
{
    pi_pad p = { 0 };
    pi_pads_read(&p);
    memset(pad, 0, sizeof(*pad) * MAXCONTROLLERS);
    pad->button = p.buttons;
    pad->stick_x = p.x;
    pad->stick_y = p.y;
}

s32 osEepromProbe(UNUSED OSMesgQueue *q)
{
    return 1;
}

s32 osEepromLongRead(UNUSED OSMesgQueue *q, u8 at, u8 *to, int n)
{
    pi_save_read(at * 8, to, n);
    return 0;
}

s32 osEepromLongWrite(UNUSED OSMesgQueue *q, u8 at, u8 *from, int n)
{
    pi_save_write(at * 8, from, n);
    return 0;
}

/* ---------------------------------------------------- sound */

s32 osAiSetFrequency(u32 hz)
{
    pi_sound_rate((int)hz);
    return (s32)hz;
}

/* (handed over when it is made, below; not two turns later as on the N64) */
s32 osAiSetNextBuffer(UNUSED void *from, UNUSED u32 n)
{
    return 0;
}

/* The game makes a little more or less, by how much is still to be played. It wants to see one piece
 * waiting; here there should be more in hand, for the turns are 1/30 s long, not 1/60. */
#define IN_HAND 1400

static int headless;

u32 osAiGetLength(void)
{
    int n = headless ? 0 : pi_sound_waiting() - IN_HAND;
    return (u32)(n > 0 ? n : 0) * 4;
}

/* (the game's src/audio/heap.c asks for some too, while it waits for the notes to end) */
void pi_sound_piece(void)
{
    double t0 = pi_now();
    struct SPTask *t = create_next_audio_frame_task();
    if (!t)
        return;
    /* (the size is in the N64's: 8 bytes each) */
    pi_audio_list(t->task.t.data_ptr, t->task.t.data_size / sizeof(u64));
    pi_sound_put(gCurrAiBuffer, gAiBufferLengths[gCurrAiBufferIndex]);
    sound_work += pi_now() - t0;
    sound_made += gAiBufferLengths[gCurrAiBufferIndex] / 32000.0;
}

static void make_sound(void)
{
    /* Two pieces a turn. One more when the turns are late, or the music would slow down; one less
     * when there is plenty. */
    int waiting = pi_sound_waiting(), pieces = 2;
    if (!headless && waiting >= 0)
        pieces = waiting < IN_HAND - 400 ? 3 : waiting > IN_HAND + 1600 ? 1 : 2;
    while (pieces-- > 0)
        pi_sound_piece();
}

/* ---------------------------------------------------- the picture */

static struct {
    int w, h;                   /* the picture's size */
    uint32_t *own;              /* when it can't be drawn where the screen reads it */
    rv_info info;
    double shown, period;       /* when the last one got on the screen; the screen's turn */
    int refreshes;              /* how many of those to one of the game's */
    int frames, last;           /* so far; RM64_FRAMES: end after so many */
    int from, counted;          /* RM64_BENCH_FROM: the times are of the turns after this one */
    int fast;
    const char *shots, *shots_to;
    double spent[3];            /* the world, its sound, drawing */
    pi_turn sum;                /* since the statistics were drawn last */
    int sum_of, sum_late;
    double worst, began;
    int stats;
} D;

static volatile sig_atomic_t told_to_end;

static void on_signal(UNUSED int s)
{
    told_to_end = 1;
}

static void show_stats(void)
{
    rst_line l[RST_MAX_VIDEO];
    int n = 0;

    rv_get_info(&D.info);
#define LINE(name, ...) (l[n].label = name, l[n].colour = 0xffffff, snprintf(l[n].value, sizeof(l[n].value), __VA_ARGS__), n++)
    LINE("MONITOR", "%s", D.info.monitor[0] ? D.info.monitor : "UNKNOWN");
    LINE("MODE", "%dX%d %d.%02dHZ", D.info.phys_w, D.info.phys_h, D.info.refresh_mhz / 1000, D.info.refresh_mhz % 1000 / 10);
    LINE("GAME", "%dX%d %s", D.w, D.h, D.w * 3 == D.h * 4 ? "4:3" : "WIDE");
    if (D.sum_of) {
        const double k = 1e3 / D.sum_of;
        LINE("LEVEL", "%s, %d", pi_level_name(), gCurrAreaIndex);
        for (char *c = l[n - 1].value; *c; c++)
            *c = *c == '_' ? ' ' : (char)toupper((unsigned char)*c);
        LINE("WORLD", "%.1f MS", D.sum.world * k);
        LINE("SOUND", "%.1f MS, %d MS IN HAND", D.sum.sound * k, pi_sound_waiting() / 32);
        int empty, over, lowest;
        pi_sound_health(&empty, &over, &lowest);
        if (empty)
            l[n - 1].colour = 0xffd23c;
        LINE("LIST", "%.1f MS", D.sum.list * k);
        LINE("DRAWING", "%.1f MS", D.sum.drawing * k);
        LINE("TRIANGLES", "%d", D.sum.d.triangles / D.sum_of);
        LINE("OVERDRAW", "%.1fX", D.sum.d.overdraw / D.sum_of);
        LINE("LATE", "%d", D.sum_late);
        if (D.sum_late)
            l[n - 1].colour = 0xffd23c;
        memset(&D.sum, 0, sizeof(D.sum));
        D.sum_of = D.sum_late = 0;
    }
    LINE("PRESENT", "%s%s", D.info.hardware ? "HARDWARE" : "CPU", D.info.no_copy ? ", NO COPY" : "");
#undef LINE
    rst_set_video(l, n);
}

/* RM64_VIDMODE=WxH, or else the screen's own size; RM64_ASPECT=4:3 or wide (the screen's shape). */
static void open_picture(void)
{
    const char *size = getenv("RM64_VIDMODE"), *aspect = getenv("RM64_ASPECT"), *none = getenv("RM64_HEADLESS");
    int classic = aspect && !strncmp(aspect, "4", 1), w = 0, h = 0;

    headless = none && sscanf(none, "%dx%d", &D.w, &D.h) == 2;
    if (!headless) {
        rv_config cfg;
        rv_default_config(&cfg, 640, 480);
        cfg.true_colour = 1;
        if (rv_init(&cfg) < 0) {
            fprintf(stderr, "picture: no display\n");
            exit(1);
        }
        rv_get_info(&D.info);
        int turned = D.info.rotation == 90 || D.info.rotation == 270;
        D.w = turned ? D.info.phys_h : D.info.phys_w;
        D.h = turned ? D.info.phys_w : D.info.phys_h;
    }
    if (classic)
        D.w = D.h * 4 / 3 < D.w ? D.h * 4 / 3 : D.w;
    if (size && sscanf(size, "%dx%d", &w, &h) == 2 && w >= 160 && h >= 120 && w <= 4096 && h <= 2160) {
        D.w = w;
        D.h = h;
    }
    D.w &= ~1;
    /* (narrower than 4:3: the game's picture would be cut off. Then bars above and below.) */
    if (D.w * 3 < D.h * 4)
        D.h = D.w * 3 / 4;
    if (!headless && rv_resize(D.w, D.h, -1) < 0) {
        fprintf(stderr, "picture: %dx%d isn't possible\n", D.w, D.h);
        exit(1);
    }
    gScreenAspect = (float)D.w / (float)D.h;
    D.own = calloc((size_t)D.w * (size_t)D.h, 4);
    if (!D.own)
        exit(1);
    D.fast = pi_setting("RM64_FAST", 0);
    D.last = pi_setting("RM64_FRAMES", 0);
    D.from = pi_setting("RM64_BENCH_FROM", 0);
    D.shots = getenv("RM64_SHOTS");
    D.shots_to = getenv("RM64_SHOTS_TO");
    D.period = D.info.refresh_mhz > 0 ? 1000.0 / D.info.refresh_mhz : 1 / 60.0;
    D.refreshes = (int)lround(TURN / D.period);
    D.refreshes = D.refreshes < 1 ? 1 : D.refreshes;
    printf("picture: %dx%d, %d of the screen's turns each\n", D.w, D.h, D.refreshes);
    if (!headless) {
        D.stats = rst_level_from_env() != RST_OFF;
        rst_start(RST_VERBOSE, (int)lround(1 / (D.refreshes * D.period)));
    }
}

/* For tests: RM64_SHOTS="100 250" writes those turns' pictures into the folder RM64_SHOTS_TO. */
static void take_shot(const uint32_t *px)
{
    char name[300];
    int used = 0, at;

    if (!D.shots || sscanf(D.shots, "%d%n", &at, &used) != 1 || at > D.frames)
        return;
    D.shots += used;
    snprintf(name, sizeof(name), "%s/%05d.ppm", D.shots_to ? D.shots_to : ".", D.frames);
    FILE *f = fopen(name, "wb");
    if (!f)
        return;
    fprintf(f, "P6\n%d %d\n255\n", D.w, D.h);
    for (int i = 0; i < D.w * D.h; i++) {
        uint8_t c[3] = { (uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i] };
        fwrite(c, 1, 3, f);
    }
    fclose(f);
}

static void end(void)
{
    if (headless && D.counted)
        printf("time: %d turns; in ms, on average: world %.3f, sound %.3f, picture %.3f; slowest turn %.1f\n", D.counted,
               D.spent[0] * 1e3 / D.counted, D.spent[1] * 1e3 / D.counted, D.spent[2] * 1e3 / D.counted, D.worst * 1e3);
    pi_slow_end();
    pi_save_stop();
    pi_sound_stop();
    pi_pads_stop();
    if (!headless) {
        rst_stop();
        rv_set_overlay(NULL, 0, 0);
        rv_shutdown();
    }
    rdp_stop();
    fflush(stdout);
    _exit(0);
}

/* The game has finished a turn: this is its picture. */
void exec_display_list(struct SPTask *task)
{
    double t0 = pi_now(), t1, t2, listed, late = 0;

    make_sound();
    t1 = pi_now();

    uint32_t *to = headless ? NULL : rv_frame();
    if (!to)
        to = D.own;
    pi_gfx_run(task->task.t.data_ptr, to, D.w, D.h);
    listed = pi_now();
    rdp_draw();
    t2 = pi_now();
    take_shot(to);

    if (D.began > 0) {
        D.spent[0] += t0 - D.began;
        D.worst = t2 - D.began > D.worst ? t2 - D.began : D.worst;
    }
    D.spent[1] += t1 - t0;
    D.spent[2] += t2 - t1;
    D.frames++;
    D.counted++;
    if (D.frames == D.from) {
        memset(D.spent, 0, sizeof(D.spent));
        D.counted = 0;
        D.worst = 0;
    }
    if (!headless) {
        if (D.began > 0)
            rst_add_logic(t1 - D.began);
        /* Not before the last one has been up for all but one of its turns. */
        if (D.refreshes > 1 && !D.fast)
            sleep_until(D.shown + (D.refreshes - 1) * D.period + 0.001);
        if (pi_pads_stats())
            D.stats = !D.stats;
        int w = 0, h = 0;
        const uint32_t *panel = D.stats ? rst_panel(&w, &h) : NULL;
        static unsigned drawn;
        rv_set_overlay(panel, w, h);
        if (panel && rst_panel_serial() != drawn) {
            drawn = rst_panel_serial();
            rv_overlay_changed();
            show_stats();
        }
        rv_present(to);
        rst_add_display(t2 - t1);
        rst_frame();
        rv_wait_ready();
        late = D.shown;
        D.shown = pi_now();
        /* (half a turn of the screen more than planned: it was the next one) */
        late = D.began > 0 && D.shown - late > (D.refreshes + 0.5) * D.period;
    }
    if (D.began > 0) {
        rdp_stats s;
        rdp_get_stats(&s);
        pi_turn t = { t0 - D.began, t1 - t0, listed - t1, t2 - listed, s, late != 0 };
        pi_slow_turn(&t, D.w, D.h);
        D.sum.world += t.world;
        D.sum.sound += t.sound;
        D.sum.list += t.list;
        D.sum.drawing += t.drawing;
        D.sum.d.triangles += s.triangles;
        D.sum.d.overdraw += s.overdraw;
        D.sum_of++;
        D.sum_late += t.late;
    }
    if (told_to_end || pi_pads_quit() || (D.last && D.frames >= D.last))
        end();
    D.began = pi_now();
}

/* ---------------------------------------------------- the start */

void dispatch_audio_sptask(UNUSED struct SPTask *t) {}

void set_vblank_handler(UNUSED s32 index, UNUSED struct VblankHandler *handler, UNUSED OSMesgQueue *q, UNUSED OSMesg *m) {}

int main(void)
{
    struct sigaction sa = { .sa_handler = on_signal };

    setvbuf(stdout, NULL, _IOLBF, 0);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    osCreateMesgQueue(&gDmaMesgQueue, gDmaMesgBuf, ARRAY_COUNT(gDmaMesgBuf));
    osCreateMesgQueue(&gSIEventMesgQueue, gSIEventMesgBuf, ARRAY_COUNT(gSIEventMesgBuf));

    uint8_t *pool = calloc(1, POOL_SIZE);
    if (!pool)
        return 1;
    main_pool_init(pool, pool + POOL_SIZE);
    gEffectsMemoryPool = mem_pool_init(0x4000 * sizeof(void *) / 4, MEMORY_POOL_LEFT);

    pi_save_start();
    open_picture();
    pi_gfx_start();
    pi_pads_start();
    pi_sound_start();

    /* the developers' own way into any level, after Start on the title: RM64_LEVEL_SELECT=1 */
    gDebugLevelSelect = (s8)(pi_setting("RM64_LEVEL_SELECT", 0) != 0);
    audio_init();
    sound_init();
    thread5_game_loop(NULL);
    return 0;
}
