// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Capa Wayland + EGL: conexión, superficies layer-shell con escala fraccional, y puntero.
 * El programa solo dice qué dibujar (pintar) y qué hacer con el mouse (WlPuntero).
 */
#ifndef WL_H
#define WL_H
#include <EGL/egl.h>
#include <stdint.h>
#include <wayland-client.h>
#include <wayland-egl.h>

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

struct xdg_surface;
struct xdg_toplevel;

typedef struct Sup Sup;
struct Sup {
    struct wl_surface *wl;
    struct zwlr_layer_surface_v1 *ls; /* popup (layer-shell)... */
    struct xdg_surface *xs;           /* ...o ventana normal (xdg-shell) */
    struct xdg_toplevel *xt;
    int cerrada;                      /* ventana: el usuario apretó cerrar */
    struct wp_viewport *vp;
    struct wp_fractional_scale_v1 *fs;
    struct wl_egl_window *ew;
    EGLSurface es;
    int w, h;       /* tamaño lógico configurado por el compositor */
    int bw, bh;     /* tamaño del buffer en píxeles reales (= lógico × escala) */
    double escala;
    int configurado;
    int blur;       /* radio (lógico) de las esquinas a difuminar detrás; 0 = sin blur */
    struct ext_background_effect_surface_v1 *be;
    int blur_w, blur_h, blur_puesto; /* lo último que se le pidió al compositor */
    void (*pintar)(Sup *);    /* dibuja con GL; el swap posterior hace el commit */
    void (*refrescar)(Sup *); /* opcional: se llama en vez de pintar tras configure/cambio de escala */
};

typedef struct {
    void (*enter)(Sup *s, double x, double y);
    void (*leave)(Sup *s);
    void (*motion)(Sup *s, double x, double y);
    void (*button)(Sup *s, uint32_t boton, int apretado);
    void (*axis)(Sup *s, double v);
    /* teclado (solo llega a ventanas normales): keysym de xkbcommon y el texto que produce */
    void (*tecla)(Sup *s, uint32_t keysym, const char *utf8);
} WlPuntero;

int wl_iniciar(const WlPuntero *puntero);
struct wl_display *wl_dpy(void);
struct wl_output *wl_salida(const char *nombre); /* NULL = que elija el compositor */
struct wl_shm *wl_shm_(void);                            /* NULL si no hay */
struct zwlr_screencopy_manager_v1 *wl_screencopy(void);  /* NULL si el compositor no lo ofrece */

void sup_crear(Sup *s, struct wl_output *salida, uint32_t anclas, int w, int h, double escala);
/* Ventana normal de tamaño fijo w × h lógicos (la de configuración). */
void sup_ventana(Sup *s, const char *titulo, int w, int h);
void sup_destruir(Sup *s);
void sup_pintar(Sup *s);
void sup_input(Sup *s, int recibe); /* 0: el mouse la atraviesa; 1: la superficie entera recibe */

/* Atajo global de Hyprland (protocolo hyprland-global-shortcuts-v1): se activa con un bind del
 * tipo  hl.bind("Shift_L", hl.dsp.global("app_id:id"), ...)  y avisa al apretar y al soltar.
 * Devuelve 0 si el compositor lo soporta. */
int wl_atajo(const char *app_id, const char *id, const char *descripcion, void (*cb)(int apretado));

/* Forma del cursor sobre nuestras superficies: 0 flecha, 1 mano (botón), 2 texto. */
void wl_cursor(int forma);
/* 1 si Control está apretado (para atajos en ventanas xdg-shell, como Ctrl+V / Ctrl+U). */
int wl_ctrl(void);

/* Si la conexión se cayó, explica por qué (error de protocolo, compositor cerrado...). */
void wl_explicar_error(void);
#endif
