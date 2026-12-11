// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Capa Wayland + EGL del backend de Linux: conexión, superficies layer-shell (popup) y xdg-shell
 * (ventana) con escala fraccional, puntero y teclado. Implementa la parte de superficies de plat.h;
 * esto es lo que necesitan las otras piezas del backend (captura, atajo, bucle).
 */
#ifndef WL_H
#define WL_H
#include <EGL/egl.h>
#include <stdint.h>
#include <wayland-client.h>
#include <wayland-egl.h>

#include "plat.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

int wl_iniciar(const PlatEntrada *entrada);
struct wl_display *wl_dpy(void);
struct wl_output *wl_salida(const char *nombre); /* NULL = que elija el compositor */
struct wl_shm *wl_shm_(void);                            /* NULL si no hay */
struct zwlr_screencopy_manager_v1 *wl_screencopy(void);  /* NULL si el compositor no lo ofrece */
/* Atajo global de Hyprland (protocolo hyprland-global-shortcuts-v1): se activa con un bind del
 * tipo  hl.bind("Shift_L", hl.dsp.global("app_id:id"), ...)  y avisa al apretar y al soltar.
 * Devuelve 0 si el compositor lo soporta. */
int wl_atajo(const char *app_id, const char *id, const char *descripcion, void (*cb)(int apretado));
#endif
