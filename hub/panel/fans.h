/* fans.h - the case's fans, by temperature.
 *
 * The cooler's fan has any speed (the kernel's pwm-fan). The two in the case are on or off,
 * together (gpio-fan, GPIO 6), as they come; PWM ones, with four wires, have any speed as
 * well (pwm-fan again, GPIO 18: board/hub-rear-fans-overlay.dts).
 *
 * The kernel would run them all by itself, in steps. Here its thresholds are moved up to BACKSTOP, where
 * it stays the last resort: should this program ever stop, it still turns them all to full
 * there. (And the processor slows itself down and switches off at its own limits, whatever anybody
 * does here.)
 */
#ifndef FANS_H
#define FANS_H

#define BACKSTOP 80     /* degrees C */

typedef struct {
    int fixed;          /* this many percent always; -1: by temperature */
    int from, full;     /* it starts at, and is at full speed at */
    int least;          /* its slowest, in percent: below that it may not start */
    float percent;      /* now: smoothed */
    int turning;
    char pwm[96];       /* where its speed goes, 0 to 255; empty: there is none */
} fan;

typedef struct {
    fan cooler;
    fan rear;           /* the case's, if they are PWM ones */
    int by_ssd;         /* the SSD's temperature counts, too */
    int four;           /* the case's have four wires */
    int cases;          /* if not: 0 off, 1 on, -1 by temperature */
    int cases_at;
    int cases_on, danger, started;
    char case_pwm[96], case_enable[96], zone[96];
} fans;

/* Finds them. (HUB_SYS: another folder than /sys, for tests.) */
void fans_open(fans *f);
void fans_settings(fans *f);    /* reads them (settings.h) */
/* Once a second or so, with the temperatures in degrees C (negative: not known). */
void fans_step(fans *f, float cpu, float ssd, float dt);
/* Gives them back to the kernel. */
void fans_close(fans *f);

#endif
