// SPDX-License-Identifier: GPL-3.0-or-later
#include "tecla.h"

#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "plat.h"

#define BIT(arr, b) ((arr)[(b) / 8] & (1 << ((b) % 8)))

/* las dos teclas (izquierda y derecha) de cada opción; los botones del mouse tienen una */
static const int codigos[][2] = {
    [BUSCAR_SHIFT] = {KEY_LEFTSHIFT, KEY_RIGHTSHIFT},
    [BUSCAR_CTRL] = {KEY_LEFTCTRL, KEY_RIGHTCTRL},
    [BUSCAR_ALT] = {KEY_LEFTALT, KEY_RIGHTALT},
    [BUSCAR_RATON_ATRAS] = {BTN_SIDE, BTN_SIDE},
    [BUSCAR_RATON_ADELANTE] = {BTN_EXTRA, BTN_EXTRA},
};
static int cod[2] = {KEY_LEFTSHIFT, KEY_RIGHTSHIFT}, apretada[2];

int tecla_abrir(int *fds, int max, int cual)
{
    if (cual < 0 || cual > BUSCAR_RATON_ADELANTE) cual = BUSCAR_SHIFT;
    cod[0] = codigos[cual][0], cod[1] = codigos[cual][1];
    apretada[0] = apretada[1] = 0;
    int raton = cual >= BUSCAR_RATON_ATRAS;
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
        /* ¿Tiene la tecla? Un teclado: Shift y la A; un mouse: el botón. */
        unsigned char teclas[KEY_MAX / 8 + 1] = {0};
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof teclas), teclas) < 0 ||
            (raton ? !BIT(teclas, cod[0]) : !BIT(teclas, KEY_LEFTSHIFT) || !BIT(teclas, KEY_A))) {
            close(fd);
            continue;
        }
        unsigned char estado[KEY_MAX / 8 + 1] = {0}; /* estado inicial, por si arrancamos con la tecla apretada */
        if (ioctl(fd, EVIOCGKEY(sizeof estado), estado) >= 0) {
            apretada[0] |= !!BIT(estado, cod[0]);
            apretada[1] |= !!BIT(estado, cod[1]);
        }
        fds[n++] = fd;
    }
    closedir(d);
    if (!n) fprintf(stderr, "evdev: no pude abrir ningún %s (¿grupo input?)\n", raton ? "mouse con ese botón" : "teclado");
    return n;
}

void tecla_leer(int fd)
{
    struct input_event ev[64];
    ssize_t r;
    while ((r = read(fd, ev, sizeof ev)) > 0) {
        for (size_t i = 0; i < (size_t)r / sizeof ev[0]; i++) {
            if (ev[i].type != EV_KEY || ev[i].value == 2) continue; /* 2 = autorepetición */
            if (ev[i].code == cod[0]) apretada[0] = ev[i].value;
            if (ev[i].code == cod[1]) apretada[1] = ev[i].value;
        }
    }
}

int tecla_shift(void) { return apretada[0] || apretada[1]; }
void tecla_soltar(void) { apretada[0] = apretada[1] = 0; }
