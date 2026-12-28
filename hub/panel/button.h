/* button.h - the power button: a short press, or held down. */
#ifndef BUTTON_H
#define BUTTON_H

typedef enum { B_NOTHING, B_CLICK, B_HOLD } button_did;

typedef struct {
    double since;   /* pressed at this time; 0: not pressed */
    int held;       /* and B_HOLD was told already */
} button;

/* What happened, given a report of the kernel's at time t... */
button_did button_report(button *b, int pressed, double t, double hold_s);
/* ...or none: call now and then while it is pressed. */
button_did button_wait(button *b, double t, double hold_s);

/* Opens the case's button (the Pi 5's own: "pwr_button"; "gpio-keys" is the emulator's).
 * -1 if there is none. */
int button_open(void);
/* The next report: 1 pressed, 0 let go, -1 nothing more, -2 the button is gone. */
int button_read(int fd);

#endif
