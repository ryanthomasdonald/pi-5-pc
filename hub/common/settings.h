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
/* Its line goes. */
void setting_drop(const char *name);

/* The colours of one's own: "user1" to "user6" stands for what HUB_LIGHTS_USER_1... says. What a
 * colour's setting means: "ff6a00" (itself, if it isn't one of those). */
#define USER_COLOURS 6
#define USER_COLOUR_FIRST "ffffff"      /* one that was never set */
int setting_user_colour(const char *value);     /* 1 to 6; 0: it isn't one */
const char *setting_colour(const char *value);

/* Writes TO: all of FROM's lines, comments as well, with the values that are set now; what FROM
 * doesn't have, at the end. (All of it or nothing.) 0 on success. */
int settings_write(const char *from, const char *to);

#endif
