/* panel.h - the front of the case: screen, lights, power button. */
#ifndef PANEL_H
#define PANEL_H

#define HUB_RUN "/run/hub"      /* where hub-launch and the menu say what goes on */

/* Runs until told to stop (SIGTERM). Every part may be missing: a Pi without the case still
 * has its power button. */
int panel_run(void);

#endif
