// SPDX-License-Identifier: GPL-3.0-or-later
#include "tecla.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define BIT(arr, b) ((arr)[(b) / 8] & (1 << ((b) % 8)))

static int shift_izq, shift_der;

int tecla_abrir(int *fds, int max)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    int n = 0;
    if (!d) return 0;
    while ((e = readdir(d)) && n < max) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char ruta[300];
        snprintf(ruta, sizeof ruta, "/dev/input/%s", e->d_name);
        int fd = open(ruta, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        /* ¿Es un teclado? Pedimos el mapa de teclas que soporta y miramos Shift y la A. */
        unsigned char teclas[KEY_MAX / 8 + 1] = {0};
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof teclas), teclas) < 0 || !BIT(teclas, KEY_LEFTSHIFT) ||
            !BIT(teclas, KEY_A)) {
            close(fd);
            continue;
        }
        unsigned char estado[KEY_MAX / 8 + 1] = {0}; /* estado inicial, por si arrancamos con Shift apretado */
        if (ioctl(fd, EVIOCGKEY(sizeof estado), estado) >= 0) {
            shift_izq |= !!BIT(estado, KEY_LEFTSHIFT);
            shift_der |= !!BIT(estado, KEY_RIGHTSHIFT);
        }
        fds[n++] = fd;
    }
    closedir(d);
    if (!n) fprintf(stderr, "evdev: no pude abrir ningún teclado (¿grupo input?)\n");
    return n;
}

void tecla_leer(int fd)
{
    struct input_event ev[64];
    ssize_t r;
    while ((r = read(fd, ev, sizeof ev)) > 0) {
        for (size_t i = 0; i < (size_t)r / sizeof ev[0]; i++) {
            if (ev[i].type != EV_KEY || ev[i].value == 2) continue; /* 2 = autorepetición */
            if (ev[i].code == KEY_LEFTSHIFT) shift_izq = ev[i].value;
            if (ev[i].code == KEY_RIGHTSHIFT) shift_der = ev[i].value;
        }
    }
}

int tecla_shift(void) { return shift_izq || shift_der; }
void tecla_soltar(void) { shift_izq = shift_der = 0; }
