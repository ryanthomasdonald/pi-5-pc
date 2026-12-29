/* wifi.h - talks to wpa_supplicant, which does the Wi-Fi (usr/sbin/hub-net starts it): which
 * networks are there, connect to one, forget one. */
#ifndef HUB_WIFI_H
#define HUB_WIFI_H

typedef enum { LOCK_NONE, LOCK_PASSWORD, LOCK_OTHER } wifi_lock;
enum { KEY_PSK = 1, KEY_SAE = 2, KEY_OWE = 4 };     /* WPA/WPA2, WPA3, open but scrambled */

typedef struct {
    char hex[65];       /* its name, two digits for each byte: a name can be anything */
    char name[33];      /* to show */
    int dbm;            /* -40: next to it, -85: barely */
    wifi_lock lock;     /* OTHER: needs what we don't have (a user name; WEP) */
    int keys;
    int known;          /* its number in wpa_supplicant's list, or -1 */
    int current, hidden;
} wifi_net;

/* 0: it answers. (No Wi-Fi, or it is just starting: -1.) */
int wifi_open(void);
void wifi_close(void);

void wifi_look(void);                           /* starts to look around: takes some seconds */
int wifi_list(wifi_net *list, int most);        /* what was seen, strongest first: how many */
/* The one we are connected to: its name, and how strong. 0: none. */
int wifi_current(char name[33], int *dbm);

/* A network that doesn't say its name. */
void wifi_hidden(wifi_net *n, const char *name, int open);
int wifi_password_fits(const wifi_net *n, const char *password);

/* Starts to connect, to a new one (password) or a known one (NULL). 0 on success. */
int wifi_join(const wifi_net *n, const char *password);
typedef enum { JOIN_WAITS, JOIN_DONE, JOIN_PASSWORD, JOIN_NOT_THERE, JOIN_FAILED } join_state;
join_state wifi_join_state(void);
/* And that's that: kept (written to wifi.conf), or forgotten again, and back to what was. */
void wifi_join_end(int keep);
void wifi_forget(int known);

#endif
