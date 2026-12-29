/* fans.h - the case's fans, by temperature.
 *
 * The cooler's fan has any speed (the kernel's pwm-fan); the two in the case are on or off,
 * together (gpio-fan). The kernel would run them by itself, in steps. Here its thresholds are moved up to
 * BACKSTOP, where it stays the last resort: should this program ever stop, it still turns them
 * all to full there. (And the processor slows itself down and switches off at its own limits, whatever
 * anybody does here.)
 */
#ifndef FANS_H
#define FANS_H

#define BACKSTOP 80     /* degrees C */

typedef struct {
    /* settings */
    int fixed;          /* the cooler's fan: this many percent always; -1: by temperature */
    int from, full;     /* it starts at, and is at full speed at */
    int least;          /* its slowest, in percent: below that it may not start */
    int by_ssd;         /* the SSD's temperature counts, too */
    int cases;          /* the case's: 0 off, 1 on, -1 by temperature */
    int cases_at;
    /* now */
    float percent;      /* the cooler's fan: smoothed */
    int turning, cases_on;
    char pwm[96], case_pwm[96], case_enable[96], zone[96];
} fans;

/* Finds them. (HUB_SYS: another folder than /sys, for tests.) */
void fans_open(fans *f);
void fans_settings(fans *f);    /* reads them (settings.h) */
/* Once a second or so, with the temperatures in degrees C (negative: not known). */
void fans_step(fans *f, float cpu, float ssd, float dt);
/* Gives them back to the kernel. */
void fans_close(fans *f);

/* What the cooler's fan should do at these temperatures, 0 to 100. (For fans_step, and tests.) */
float fans_want(fans *f, float cpu, float ssd);

#endif
