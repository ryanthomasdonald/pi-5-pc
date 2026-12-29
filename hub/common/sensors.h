/* sensors.h - the thermometers and fans, in /sys. (HUB_SYS: another folder than that, for tests.) */
#ifndef HUB_SENSORS_H
#define HUB_SENSORS_H

#include <stddef.h>

const char *sensors_sys(void);
/* The first line of a file; 0 on success. A number in one; -1 if there is none. */
int sensors_text(const char *path, char *out, int n);
int sensors_number(const char *path);
/* The folder of the kernel's fan or thermometer of this name ("pwmfan": the cooler's fan,
 * "gpio_fan": the case's); they are numbered as they come. 0: found. */
int sensors_named(const char *name, char *folder, size_t n);
/* In degrees C; negative: not known. */
void sensors_warmth(float *cpu, float *ssd);

#endif
