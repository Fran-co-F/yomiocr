// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Ícono en la bandeja del sistema: StatusNotifierItem + menú com.canonical.dbusmenu por D-Bus
 * (sd-bus, de libsystemd). En Hyprland lo muestra la barra (noctalia, waybar...), que hace de
 * org.kde.StatusNotifierWatcher.
 */
#ifndef TRAY_H
#define TRAY_H
#include "texto.h"

enum { TRAY_CONFIG = 1, TRAY_PAUSA = 2, TRAY_SALIR = 4 };

/* Devuelve 0 si se pudo conectar al bus (aunque todavía no haya barra: se registra cuando aparezca). */
int tray_iniciar(Fuente *f, void (*accion)(int que));
int tray_fd(void);       /* para poll() */
short tray_eventos(void); /* qué esperar en ese fd */
void tray_procesar(void); /* llamar cuando el fd tiene algo */
void tray_pausado(int si); /* cambia el ícono, el texto del menú y el tooltip */
void tray_cerrar(void);
#endif
