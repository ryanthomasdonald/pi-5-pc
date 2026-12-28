/* machine.h - how the Pi is doing: temperatures, fan, load, SSD, address, time. */
#ifndef MACHINE_H
#define MACHINE_H

#include "pages.h"

/* Fills in the machine's part of s; what isn't known is negative, or empty. */
void machine_read(hub_state *s);

#endif
