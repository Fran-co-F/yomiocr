// SPDX-License-Identifier: GPL-3.0-or-later
/* IPC de Hyprland: el mismo socket que usa hyprctl, sin lanzar procesos. */
#ifndef HYPR_H
#define HYPR_H

typedef struct {
    char nombre[32];
    int x, y;      /* posición en el layout global, en píxeles lógicos */
    int w, h;      /* resolución física */
    double escala;
    int transform; /* 0 = sin rotar ni espejar */
} Monitor;

/* Posición del cursor en coordenadas lógicas globales. 0 si salió bien. */
int hypr_cursor(int *x, int *y);
/* Monitor que contiene el punto lógico (x, y). 0 si salió bien. */
int hypr_monitor_en(int x, int y, Monitor *m);
#endif
