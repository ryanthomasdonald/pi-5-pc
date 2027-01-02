/*
 * fake4dapter.c - a 4dapter that isn't there, for the emulator (test/emulate.py).
 *
 * Through /dev/uhid the kernel gets what the adapter's default firmware (4dapter_FW-HID) says over
 * USB: three joysticks on one cable, each with this report descriptor, and the serial number
 * "4DAPTER". All that comes after, from the kernel's HID driver to the game, is as with the real one.
 *
 *     fake4dapter "500 A; 100 -; 2000 stick 0 80; 100 -; 200 Z START"
 *
 * Steps: for so many milliseconds these buttons of the N64 controller, or the stick (right, up;
 * to 80), or nothing (-). "socket 0" or "socket 1" first: on the adapter's other sockets.
 */
#include <fcntl.h>
#include <linux/uhid.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const uint8_t descriptor[] = {   /* (4dapter_FW-HID/Gamepad.cpp) */
    0x05, 0x01, 0x09, 0x04, 0xa1, 0x01, 0xa1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x18, 0x15, 0x00, 0x25, 0x01, 0x95, 0x18, 0x75, 0x01, 0x81, 0x02,
    0x05, 0x01, 0x09, 0x01, 0xa1, 0x00, 0x09, 0x30, 0x09, 0x31, 0x15, 0x80, 0x25, 0x7f, 0x95, 0x02, 0x75, 0x08, 0x81, 0x02,
    0xc0, 0xc0, 0xc0,
};
static const char *const names[] = { "B", "A", "CL", "CD", "L", "R", "CR", "START", "Z", "UP", "DOWN", "LEFT", "RIGHT", "CU" };
static int fd[3];

static int plug_in(int interface)
{
    struct uhid_event e = { .type = UHID_CREATE2 };
    int f = open("/dev/uhid", O_RDWR | O_CLOEXEC);
    if (f < 0) {
        perror("/dev/uhid");
        exit(1);
    }
    strcpy((char *)e.u.create2.name, "Arduino LLC Arduino Leonardo");
    sprintf((char *)e.u.create2.phys, "usb-fake-1/input%d", interface);
    strcpy((char *)e.u.create2.uniq, "4DAPTER");
    memcpy(e.u.create2.rd_data, descriptor, sizeof(descriptor));
    e.u.create2.rd_size = sizeof(descriptor);
    e.u.create2.bus = 3;        /* USB */
    e.u.create2.vendor = 0x2341;
    e.u.create2.product = 0x8036;
    if (write(f, &e, sizeof(e)) < 0) {
        perror("uhid");
        exit(1);
    }
    return f;
}

/* (the adapter stretches the N64's 80 steps to 127, as Arduino's map() does) */
static uint8_t stretch(int v)
{
    return (uint8_t)(v == 0 ? 0 : (v + 80) * 255 / 160 - 128);
}

static void report(int socket, uint32_t buttons, int x, int y)
{
    struct uhid_event e = { .type = UHID_INPUT2 };
    uint8_t *d = e.u.input2.data;
    d[0] = (uint8_t)buttons, d[1] = (uint8_t)(buttons >> 8), d[2] = (uint8_t)(buttons >> 16);
    d[3] = stretch(x), d[4] = stretch(-y);
    e.u.input2.size = 5;
    if (write(fd[socket], &e, sizeof(e)) < 0)
        perror("report");
}

int main(int argc, char **argv)
{
    int socket = 2;
    /* (interfaces 0 and 1 are the Arduino's serial port) */
    for (int i = 0; i < 3; i++)
        fd[i] = plug_in(2 + i);
    sleep(2);
    for (char *step = strtok(argc > 1 ? argv[1] : "", ";"), *next = NULL; step; step = next) {
        uint32_t buttons = 0;
        int ms = 0, x = 0, y = 0, used = 0;
        char *save, *word;
        next = strtok(NULL, ";");
        if (sscanf(step, " socket %d", &socket) == 1)
            continue;
        sscanf(step, "%d%n", &ms, &used);
        for (word = strtok_r(step + used, " ", &save); word; word = strtok_r(NULL, " ", &save)) {
            if (!strcmp(word, "stick")) {
                x = atoi(strtok_r(NULL, " ", &save));
                y = atoi(strtok_r(NULL, " ", &save));
            }
            for (int i = 0; i < 14; i++)
                if (!strcmp(word, names[i]))
                    buttons |= 1u << i;
        }
        report(socket, buttons, x, y);
        usleep((useconds_t)ms * 1000);
        report(socket, 0, 0, 0);
        usleep(60000);
    }
    return 0;
}
