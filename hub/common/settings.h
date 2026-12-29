/* settings.h - the hub's settings: hub.env, lines of NAME=value. */
#ifndef HUB_SETTINGS_H
#define HUB_SETTINGS_H

/* Where they are while the hub runs (a copy of HUBDATA's hub.env: usr/sbin/hub-env). */
#define SETTINGS_NOW "/run/hub/hub.env"

/* Forgets all, and reads this file. 0 on success. */
int settings_read(const char *path);

/* The file's value; else the environment's; else the last one here. */
const char *setting_of(const char *name, const char *otherwise);
int setting_int(const char *name, int otherwise);

/* Until settings_write, only here. */
void setting_put(const char *name, const char *value);

/* Writes TO: all of FROM's lines, comments as well, with the values that are set now; what FROM
 * doesn't have, at the end. (All of it or nothing.) 0 on success. */
int settings_write(const char *from, const char *to);

#endif
