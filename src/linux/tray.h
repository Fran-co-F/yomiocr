// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Ícono en la bandeja del sistema: StatusNotifierItem + menú com.canonical.dbusmenu por D-Bus
 * (sd-bus, de libsystemd). En Hyprland lo muestra la barra (noctalia, waybar...), que hace de
 * org.kde.StatusNotifierWatcher.
 */
#ifndef TRAY_H
#define TRAY_H
#include "plat.h" /* tray_iniciar, tray_pausado, tray_cerrar */
#include "texto.h"

/* Para el bucle de eventos (plat.c). */
int tray_fd(void);       /* para poll() */
short tray_eventos(void); /* qué esperar en ese fd */
void tray_procesar(void); /* llamar cuando el fd tiene algo */
#endif
