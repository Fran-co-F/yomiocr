// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * yomipop: barra con la línea actual de una VN + popup de diccionario al pasar el mouse.
 * Wayland directo (wlr-layer-shell, fractional-scale, viewporter) + EGL/GLES2. Sin toolkit.
 *
 * Texto de entrada: una línea por renglón en stdin (la última reemplaza a la anterior), así sirve
 * con cualquier fuente: `wl-paste --watch`, un hook de texto, un log, un socket...
 */
#define _GNU_SOURCE
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <libgen.h>
#include <limits.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>
#include <wayland-egl.h>

#include "buscar.h"
#include "fractional-scale-v1-client-protocol.h"
#include "texto.h"
#include "utf8.h"
#include "viewporter-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

/* ---------- configuración ---------- */

static struct {
    int arriba;      /* barra arriba (1) o abajo (0) de la pantalla */
    int margen;      /* separación del borde, en píxeles lógicos */
    int px_barra;    /* tamaño del texto de la barra */
    int px_titulo, px_lectura, px_glosa;
    int ancho_popup, alto_max_popup;
    int max_resultados;
    const char *fuente;
} cfg = {1, 12, 28, 24, 15, 16, 520, 620, 10, "Noto Sans CJK JP"};

#define C_FONDO_BARRA 0x15151cE8u
#define C_TEXTO_BARRA 0xf2f2f2ffu
#define C_RESALTE 0x3d6fb5ccu
#define C_FONDO_POPUP 0x1c1c25f5u
#define C_BORDE_POPUP 0x5b5b78ffu
#define C_TITULO 0xffffffffu
#define C_LECTURA 0xa9b8d6ffu
#define C_PROCESO 0xd6b56cffu
#define C_GLOSA 0xe3e3e8ffu
#define C_NOTA 0x9a9aa8ffu
#define C_SEPARADOR 0x3a3a4cffu

/* ---------- estado Wayland/EGL ---------- */

static struct wl_display *dpy;
static struct wl_compositor *compositor;
static struct wl_seat *seat;
static struct wl_pointer *puntero;
static struct zwlr_layer_shell_v1 *layer_shell;
static struct wp_fractional_scale_manager_v1 *fs_mgr;
static struct wp_viewporter *viewporter;
static EGLDisplay edpy;
static EGLConfig ecfg;
static EGLContext ectx;

typedef struct Sup Sup;
struct Sup {
    struct wl_surface *wl;
    struct zwlr_layer_surface_v1 *ls;
    struct wp_viewport *vp;
    struct wp_fractional_scale_v1 *fs;
    struct wl_egl_window *ew;
    EGLSurface es;
    int w, h;           /* tamaño lógico configurado */
    int bw, bh;         /* tamaño del buffer */
    double escala;
    int configurado;
    void (*pintar)(Sup *);
};

static Sup barra, popup;
static int popup_vivo;

/* ---------- estado de la app ---------- */

static Dic dic;
static Deconj *dc;
static Fuente *fuente;

static char linea[8192];
static Glifos g_barra;
static float caja_x, caja_y, caja_w, caja_h; /* caja de la barra, en píxeles del buffer */

static Resultado res[64];
static int nres, scroll;
static int hover_off = -1, hover_largo;
static float hover_x; /* x lógica del carácter apuntado */

static Glifos g_popup;

/* ---------- superficies ---------- */

static void sup_tamano_buffer(Sup *s)
{
    int bw = (int)(s->w * s->escala + 0.5), bh = (int)(s->h * s->escala + 0.5);
    if (bw < 1) bw = 1;
    if (bh < 1) bh = 1;
    if (!s->ew) {
        s->ew = wl_egl_window_create(s->wl, bw, bh);
        s->es = eglCreateWindowSurface(edpy, ecfg, (EGLNativeWindowType)s->ew, NULL);
        eglMakeCurrent(edpy, s->es, s->es, ectx);
        eglSwapInterval(edpy, 0); /* no bloquear esperando frames de superficies ocultas */
    } else if (bw != s->bw || bh != s->bh) {
        wl_egl_window_resize(s->ew, bw, bh, 0, 0);
    }
    s->bw = bw;
    s->bh = bh;
    wp_viewport_set_destination(s->vp, s->w, s->h);
}

static void sup_pintar(Sup *s)
{
    if (!s->configurado || !s->ew) return;
    eglMakeCurrent(edpy, s->es, s->es, ectx);
    dibujo_inicio(s->bw, s->bh);
    s->pintar(s);
    dibujo_fin();
    eglSwapBuffers(edpy, s->es); /* el swap hace el commit de la superficie */
}

static void actualizar_barra(void);
static float componer_popup(void);

static void sup_refrescar(Sup *s)
{
    if (s == &barra)
        actualizar_barra(); /* recompone (el ancho o la escala pueden haber cambiado) y pinta */
    else {
        if (s == &popup) componer_popup(); /* los glifos dependen de la escala del buffer */
        sup_pintar(s);
    }
}

static void ls_configure(void *data, struct zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h)
{
    Sup *s = data;
    zwlr_layer_surface_v1_ack_configure(ls, serial);
    s->w = (int)w;
    s->h = (int)h;
    s->configurado = 1;
    sup_tamano_buffer(s);
    sup_refrescar(s);
}

static void ls_closed(void *data, struct zwlr_layer_surface_v1 *ls)
{
    (void)ls;
    Sup *s = data;
    s->configurado = 0;
}

static const struct zwlr_layer_surface_v1_listener ls_listener = {ls_configure, ls_closed};

static void fs_preferida(void *data, struct wp_fractional_scale_v1 *f, uint32_t escala120)
{
    (void)f;
    Sup *s = data;
    double e = escala120 / 120.0;
    if (e == s->escala) return;
    s->escala = e;
    if (s->configurado) {
        sup_tamano_buffer(s);
        sup_refrescar(s);
    }
}

static const struct wp_fractional_scale_v1_listener fs_listener = {fs_preferida};

static void sin_input(struct wl_surface *wl)
{
    struct wl_region *r = wl_compositor_create_region(compositor);
    wl_surface_set_input_region(wl, r);
    wl_region_destroy(r);
}

static void sup_crear(Sup *s, uint32_t anclas, int w, int h, void (*pintar)(Sup *), double escala_inicial)
{
    memset(s, 0, sizeof *s);
    s->escala = escala_inicial;
    s->pintar = pintar;
    s->wl = wl_compositor_create_surface(compositor);
    s->vp = wp_viewporter_get_viewport(viewporter, s->wl);
    s->fs = wp_fractional_scale_manager_v1_get_fractional_scale(fs_mgr, s->wl);
    wp_fractional_scale_v1_add_listener(s->fs, &fs_listener, s);
    s->ls = zwlr_layer_shell_v1_get_layer_surface(layer_shell, s->wl, NULL, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
                                                  "yomipop");
    zwlr_layer_surface_v1_add_listener(s->ls, &ls_listener, s);
    zwlr_layer_surface_v1_set_anchor(s->ls, anclas);
    zwlr_layer_surface_v1_set_size(s->ls, (uint32_t)w, (uint32_t)h);
    zwlr_layer_surface_v1_set_keyboard_interactivity(s->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
}

static void sup_destruir(Sup *s)
{
    if (s->es) {
        eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ectx);
        eglDestroySurface(edpy, s->es);
    }
    if (s->ew) wl_egl_window_destroy(s->ew);
    if (s->ls) zwlr_layer_surface_v1_destroy(s->ls);
    if (s->fs) wp_fractional_scale_v1_destroy(s->fs);
    if (s->vp) wp_viewport_destroy(s->vp);
    if (s->wl) wl_surface_destroy(s->wl);
    memset(s, 0, sizeof *s);
}

/* ---------- barra ---------- */

static int px_buf(Sup *s, int px_logicos) { return (int)(px_logicos * s->escala + 0.5); }

/* Compone la línea y devuelve el alto lógico que necesita la barra. */
static int componer_barra(void)
{
    Sup *s = &barra;
    g_barra.n = 0;
    float pad = 14 * (float)s->escala, ancho_max = 0, y = pad;
    float max_w = (float)(s->bw > 0 ? s->bw : 1600) - 2 * pad - 80 * (float)s->escala;
    if (max_w > 1500 * s->escala) max_w = (float)(1500 * s->escala);
    /* La línea puede traer saltos de línea: cada renglón es un párrafo. */
    int i = 0, n = (int)strlen(linea);
    while (i <= n && n) {
        int j = i;
        while (j < n && linea[j] != '\n') j++;
        float a;
        y += componer(fuente, &g_barra, linea + i, j - i, px_buf(s, cfg.px_barra), C_TEXTO_BARRA, 0, y, max_w, i, &a);
        if (a > ancho_max) ancho_max = a;
        i = j + 1;
    }
    if (!n) {
        caja_w = caja_h = 0;
        return 1;
    }
    caja_w = ancho_max + 2 * pad;
    caja_h = y + pad - 4 * (float)s->escala;
    caja_x = ((float)s->bw - caja_w) / 2;
    caja_y = 0;
    for (int k = 0; k < g_barra.n; k++) g_barra.g[k].x += caja_x + pad;
    return (int)(caja_h / s->escala + 0.999);
}

static void pintar_barra(Sup *s)
{
    (void)s;
    if (caja_w <= 0) return;
    dibujo_rect(caja_x, caja_y, caja_w, caja_h, 10 * (float)barra.escala, C_FONDO_BARRA);
    if (hover_off >= 0) { /* resalta lo que abarca la coincidencia: un bloque por renglón */
        float x0 = 0, x1 = 0, y = 0;
        int px = 0, abierto = 0;
        for (int k = 0; k <= g_barra.n; k++) {
            const Glifo *g = k < g_barra.n ? &g_barra.g[k] : NULL;
            int dentro = g && g->cluster >= hover_off && g->cluster < hover_off + hover_largo;
            if (abierto && (!dentro || g->y != y)) {
                dibujo_rect(x0 - 2, y - px * 1.02f, x1 - x0 + 4, px * 1.3f, 4 * (float)barra.escala, C_RESALTE);
                abierto = 0;
            }
            if (dentro) {
                if (!abierto) { x0 = g->x; y = g->y; px = g->px; abierto = 1; }
                x1 = g->x + g->avance;
            }
        }
    }
    dibujo_glifos(fuente, &g_barra, 0, g_barra.n);
}

static void actualizar_barra(void)
{
    if (!barra.configurado) return;
    int alto = componer_barra();
    /* La región de input es solo la caja: el resto de la franja deja pasar el mouse al juego. */
    struct wl_region *r = wl_compositor_create_region(compositor);
    if (caja_w > 0)
        wl_region_add(r, (int)(caja_x / barra.escala), 0, (int)(caja_w / barra.escala) + 1, alto);
    wl_surface_set_input_region(barra.wl, r);
    wl_region_destroy(r);
    if (alto != barra.h) {
        zwlr_layer_surface_v1_set_size(barra.ls, 0, (uint32_t)alto);
        wl_surface_commit(barra.wl); /* llega un configure y ahí se pinta */
    } else {
        sup_pintar(&barra);
    }
}

/* ---------- popup ---------- */

/* "past ‹ (stem) ‹ teiru ‹ passive" -> "« passive › teiru › past": sin pasos internos, en orden de lectura */
static void proceso_legible(const char *p, char *o, size_t cap)
{
    const char *pasos[24];
    int largos[24], n = 0;
    while (*p && n < 24) {
        const char *q = strstr(p, " ‹ ");
        int l = q ? (int)(q - p) : (int)strlen(p);
        if (l && p[0] != '(') { pasos[n] = p; largos[n] = l; n++; }
        p += l + (q ? (int)strlen(" ‹ ") : 0);
    }
    size_t k = (size_t)snprintf(o, cap, "«");
    for (int i = n - 1; i >= 0 && k < cap; i--)
        k += (size_t)snprintf(o + k, cap - k, "%s%.*s", i == n - 1 ? " " : " › ", largos[i], pasos[i]);
    if (!n) o[0] = 0;
}

static float componer_popup(void)
{
    Sup *s = &popup;
    double e = s->escala > 0 ? s->escala : barra.escala;
    g_popup.n = 0;
    float pad = (float)(14 * e), y = (float)(10 * e), w = (float)(cfg.ancho_popup * e) - 2 * pad, a;
    float limite = (float)(cfg.alto_max_popup * e);
    for (int i = scroll; i < nres && y < limite; i++) {
        Entrada en = dic_entrada(&dic, res[i].entrada);
        int pt = (int)(cfg.px_titulo * e + .5), pl = (int)(cfg.px_lectura * e + .5);
        int pg = (int)(cfg.px_glosa * e + .5);
        float alto_t = componer(fuente, &g_popup, en.termino, (int)strlen(en.termino), pt, C_TITULO, pad, y, 0, 0, &a);
        if (en.lectura[0]) {
            /* lectura en la misma línea base que el término */
            float base = y + pt * 1.12f, y_l = base - pl * 1.12f;
            char tmp[256];
            snprintf(tmp, sizeof tmp, "【%s】", en.lectura);
            componer(fuente, &g_popup, tmp, (int)strlen(tmp), pl, C_LECTURA, pad + a + 6 * (float)e, y_l, 0, 0, NULL);
        }
        y += alto_t;
        char tmp[256];
        proceso_legible(res[i].proceso, tmp, sizeof tmp);
        if (tmp[0]) {
            y += componer(fuente, &g_popup, tmp, (int)strlen(tmp), pl, C_PROCESO, pad, y, w, 0, NULL);
        }
        const char *p = en.glosa;
        while (*p && y < limite) {
            const char *q = strchr(p, '\n');
            int l = q ? (int)(q - p) : (int)strlen(p);
            int nota = l > 3 && !strncmp(p, "   ", 3);
            /* sin las marcas de imagen ("\x01...\x02"): este popup no las dibuja */
            char sin[2048];
            int k = 0, hubo = 0;
            for (int j = 0; j < l && k + 1 < (int)sizeof sin; j++) {
                const char *fin = p[j] == '\x01' ? memchr(p + j, '\x02', (size_t)(l - j)) : NULL;
                if (fin) j = (int)(fin - p), hubo = 1;
                else sin[k++] = p[j];
            }
            if (hubo && !k) { /* solo había una imagen */
                p += l + (q ? 1 : 0);
                continue;
            }
            y += componer(fuente, &g_popup, hubo ? sin : p, hubo ? k : l, nota ? pl : pg, nota ? C_NOTA : C_GLOSA, nota ? pad + 18 * (float)e : pad,
                          y, nota ? w - 18 * (float)e : w, 0, NULL);
            p += l + (q ? 1 : 0);
        }
        y += 8 * (float)e;
    }
    if (y > limite) y = limite;
    return (float)(y / e) + 4;
}

static void pintar_popup(Sup *s)
{
    float e = (float)s->escala;
    dibujo_rect(0, 0, (float)s->bw, (float)s->bh, 10 * e, C_BORDE_POPUP);
    dibujo_rect(1.5f * e, 1.5f * e, (float)s->bw - 3 * e, (float)s->bh - 3 * e, 9 * e, C_FONDO_POPUP);
    /* separadores: una línea fina antes de cada término (glifo con tamaño de título en x=pad) */
    float pad = 14 * e;
    int primero = 1;
    for (int k = 0; k < g_popup.n; k++) {
        const Glifo *g = &g_popup.g[k];
        if (g->px == (int)(cfg.px_titulo * e + .5) && g->x == pad && g->color == C_TITULO) {
            if (!primero)
                dibujo_rect(pad, g->y - g->px * 1.25f, (float)s->bw - 2 * pad, 1 * e, 0, C_SEPARADOR);
            primero = 0;
        }
    }
    /* recorta lo que se pasa del alto: los glifos por debajo no se ven igual porque el buffer termina */
    dibujo_glifos(fuente, &g_popup, 0, g_popup.n);
}

static void ocultar_popup(void)
{
    if (popup_vivo) {
        sup_destruir(&popup);
        popup_vivo = 0;
    }
}

static void mostrar_popup(void)
{
    if (!nres) {
        ocultar_popup();
        return;
    }
    int ancho_salida = barra.w > 0 ? barra.w : 1920;
    int x = (int)hover_x - 30;
    if (x + cfg.ancho_popup > ancho_salida - 8) x = ancho_salida - 8 - cfg.ancho_popup;
    if (x < 8) x = 8;
    int sep = cfg.margen + barra.h + 6;
    if (!popup_vivo) {
        uint32_t anclas = ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT |
                          (cfg.arriba ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM);
        sup_crear(&popup, anclas, cfg.ancho_popup, 10, pintar_popup, barra.escala);
        sin_input(popup.wl); /* el mouse lo atraviesa: nunca le roba el hover a la barra */
        popup_vivo = 1;
    }
    int alto = (int)componer_popup();
    zwlr_layer_surface_v1_set_margin(popup.ls, cfg.arriba ? sep : 0, 0, cfg.arriba ? 0 : sep, x);
    if (!popup.configurado || alto != popup.h) {
        zwlr_layer_surface_v1_set_size(popup.ls, (uint32_t)cfg.ancho_popup, (uint32_t)alto);
        wl_surface_commit(popup.wl);
    } else {
        sup_pintar(&popup);
    }
}

/* ---------- puntero ---------- */

static struct wl_surface *sobre;

static void hover(double lx, double ly)
{
    float x = (float)(lx * barra.escala), y = (float)(ly * barra.escala);
    int off = -1;
    for (int k = 0; k < g_barra.n; k++) {
        const Glifo *g = &g_barra.g[k];
        if (x >= g->x && x < g->x + g->avance && y >= g->y - g->px * 1.1f && y < g->y + g->px * 0.35f) {
            off = g->cluster;
            hover_x = g->x / (float)barra.escala;
            break;
        }
    }
    if (off >= 0) {
        int nb;
        if (!es_japones(utf8_dec(linea + off, &nb))) off = -1;
    }
    if (off == hover_off) return;
    hover_off = off;
    scroll = 0;
    nres = off >= 0 ? buscar(&dic, 1, dc, linea + off, res, cfg.max_resultados) : 0;
    hover_largo = nres ? res[0].largo : 0;
    sup_pintar(&barra);
    mostrar_popup();
}

static void p_enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y)
{
    (void)d; (void)p; (void)serial;
    sobre = s;
    if (s == barra.wl) hover(wl_fixed_to_double(x), wl_fixed_to_double(y));
}

static void p_leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s)
{
    (void)d; (void)p; (void)serial; (void)s;
    sobre = NULL;
    hover_off = -1;
    nres = 0;
    ocultar_popup();
    sup_pintar(&barra);
}

static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
    (void)d; (void)p; (void)t;
    if (sobre == barra.wl) hover(wl_fixed_to_double(x), wl_fixed_to_double(y));
}

static void p_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t t, uint32_t b, uint32_t st)
{
    (void)d; (void)p; (void)serial; (void)t; (void)b; (void)st;
}

static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t eje, wl_fixed_t v)
{
    (void)d; (void)p; (void)t;
    if (eje != WL_POINTER_AXIS_VERTICAL_SCROLL || !popup_vivo) return;
    int ant = scroll;
    scroll += wl_fixed_to_double(v) > 0 ? 1 : -1;
    if (scroll > nres - 1) scroll = nres - 1;
    if (scroll < 0) scroll = 0;
    if (scroll != ant) mostrar_popup();
}

static void p_frame(void *d, struct wl_pointer *p) { (void)d; (void)p; }
static void p_axis_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; (void)s; }
static void p_axis_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d; (void)p; (void)t; (void)a; }
static void p_axis_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; (void)a; (void)v; }

/* Inicializadores con nombre: el seat se pide en versión 5, los eventos más nuevos nunca llegan. */
static const struct wl_pointer_listener p_listener = {
    .enter = p_enter, .leave = p_leave, .motion = p_motion, .button = p_button, .axis = p_axis,
    .frame = p_frame, .axis_source = p_axis_source, .axis_stop = p_axis_stop, .axis_discrete = p_axis_discrete,
};

static void seat_caps(void *d, struct wl_seat *s, uint32_t caps)
{
    (void)d;
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !puntero) {
        puntero = wl_seat_get_pointer(s);
        wl_pointer_add_listener(puntero, &p_listener, NULL);
    }
}
static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d; (void)s; (void)n; }
static const struct wl_seat_listener seat_listener = {seat_caps, seat_name};

/* ---------- registro ---------- */

static void reg_global(void *d, struct wl_registry *r, uint32_t id, const char *iface, uint32_t ver)
{
    (void)d;
    if (!strcmp(iface, wl_compositor_interface.name))
        compositor = wl_registry_bind(r, id, &wl_compositor_interface, ver < 4 ? ver : 4);
    else if (!strcmp(iface, wl_seat_interface.name) && !seat) {
        seat = wl_registry_bind(r, id, &wl_seat_interface, ver < 5 ? ver : 5);
        wl_seat_add_listener(seat, &seat_listener, NULL);
    } else if (!strcmp(iface, zwlr_layer_shell_v1_interface.name))
        layer_shell = wl_registry_bind(r, id, &zwlr_layer_shell_v1_interface, ver < 4 ? ver : 4);
    else if (!strcmp(iface, wp_fractional_scale_manager_v1_interface.name))
        fs_mgr = wl_registry_bind(r, id, &wp_fractional_scale_manager_v1_interface, 1);
    else if (!strcmp(iface, wp_viewporter_interface.name))
        viewporter = wl_registry_bind(r, id, &wp_viewporter_interface, 1);
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t id) { (void)d; (void)r; (void)id; }
static const struct wl_registry_listener reg_listener = {reg_global, reg_remove};

/* ---------- entrada de texto ---------- */

static char acum[65536];
static size_t nacum;

static void nueva_linea(const char *s, size_t n)
{
    while (n && (s[n - 1] == '\r' || s[n - 1] == ' ')) n--;
    if (!n) return;
    if (n >= sizeof linea) n = sizeof linea - 1;
    /* "\n" literal (dos caracteres) en la entrada = salto de línea dentro de la misma página */
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\\' && i + 1 < n && s[i + 1] == 'n') { linea[k++] = '\n'; i++; }
        else linea[k++] = s[i];
    }
    linea[k] = 0;
    hover_off = -1;
    nres = 0;
    ocultar_popup();
    actualizar_barra();
}

static int leer_stdin(void)
{
    ssize_t r = read(0, acum + nacum, sizeof acum - nacum);
    if (r <= 0) return r == 0 || (errno != EAGAIN && errno != EINTR) ? -1 : 0;
    nacum += (size_t)r;
    char *ultimo = NULL, *ini = acum, *nl;
    size_t largo = 0;
    while ((nl = memchr(ini, '\n', nacum - (size_t)(ini - acum)))) {
        ultimo = ini;
        largo = (size_t)(nl - ini);
        ini = nl + 1;
    }
    if (ultimo) nueva_linea(ultimo, largo); /* si llegan varias juntas, vale la última */
    nacum -= (size_t)(ini - acum);
    memmove(acum, ini, nacum);
    if (nacum == sizeof acum) nacum = 0;
    return 0;
}

/* ---------- main ---------- */

static void uso(const char *a0)
{
    fprintf(stderr,
            "uso: %s [-d dic.ydx] [-r reglas.json] [-b] [-m margen] [-t tamaño] [-f fuente]\n"
            "  lee líneas de stdin; -b pone la barra abajo (por defecto arriba)\n",
            a0);
}

int main(int argc, char **argv)
{
    char dir[PATH_MAX], ruta_dic[PATH_MAX + 32], ruta_reglas[PATH_MAX + 32];
    ssize_t l = readlink("/proc/self/exe", dir, sizeof dir - 1);
    dir[l > 0 ? l : 0] = 0;
    snprintf(ruta_dic, sizeof ruta_dic, "%s/data/jitendex.ydx", dirname(dir));
    snprintf(ruta_reglas, sizeof ruta_reglas, "%s/data/deconjugator.json", dir);
    const char *pd = ruta_dic, *pr = ruta_reglas;
    int o;
    while ((o = getopt(argc, argv, "d:r:bm:t:f:h")) != -1) {
        switch (o) {
        case 'd': pd = optarg; break;
        case 'r': pr = optarg; break;
        case 'b': cfg.arriba = 0; break;
        case 'm': cfg.margen = atoi(optarg); break;
        case 't': cfg.px_barra = atoi(optarg); break;
        case 'f': cfg.fuente = optarg; break;
        default: uso(argv[0]); return 2;
        }
    }
    if (dic_abrir(&dic, pd) || !(dc = deconj_cargar(pr)) || !(fuente = fuente_abrir(cfg.fuente)))
        return 1;

    dpy = wl_display_connect(NULL);
    if (!dpy) {
        fprintf(stderr, "no hay display Wayland\n");
        return 1;
    }
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &reg_listener, NULL);
    wl_display_roundtrip(dpy);
    if (!compositor || !layer_shell || !fs_mgr || !viewporter) {
        fprintf(stderr, "faltan protocolos: compositor=%p layer-shell=%p fractional-scale=%p viewporter=%p\n",
                (void *)compositor, (void *)layer_shell, (void *)fs_mgr, (void *)viewporter);
        return 1;
    }

    edpy = eglGetDisplay((EGLNativeDisplayType)dpy);
    if (!eglInitialize(edpy, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API)) {
        fprintf(stderr, "EGL no inicializa\n");
        return 1;
    }
    const EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLint n;
    const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    if (!eglChooseConfig(edpy, attrs, &ecfg, 1, &n) || n < 1 ||
        !(ectx = eglCreateContext(edpy, ecfg, EGL_NO_CONTEXT, ctx_attrs))) {
        fprintf(stderr, "EGL: sin config/contexto GLES2 con alfa\n");
        return 1;
    }

    sup_crear(&barra, ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT |
                          (cfg.arriba ? ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP : ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM),
              0, 1, pintar_barra, 1.0);
    zwlr_layer_surface_v1_set_margin(barra.ls, cfg.arriba ? cfg.margen : 0, 0, cfg.arriba ? 0 : cfg.margen, 0);
    sin_input(barra.wl);
    wl_surface_commit(barra.wl);

    fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
    struct pollfd fds[2] = {{wl_display_get_fd(dpy), POLLIN, 0}, {0, POLLIN, 0}};
    int stdin_ok = 1;
    for (;;) {
        while (wl_display_prepare_read(dpy) != 0)
            wl_display_dispatch_pending(dpy);
        wl_display_flush(dpy);
        if (poll(fds, stdin_ok ? 2 : 1, -1) < 0 && errno != EINTR) {
            wl_display_cancel_read(dpy);
            break;
        }
        if (fds[0].revents & POLLIN) {
            if (wl_display_read_events(dpy) < 0) break;
        } else {
            wl_display_cancel_read(dpy);
        }
        if (wl_display_dispatch_pending(dpy) < 0) break;
        if (stdin_ok && (fds[1].revents & (POLLIN | POLLHUP)))
            if (leer_stdin() < 0) stdin_ok = 0; /* EOF: queda la última línea en pantalla */
        if (fds[0].revents & (POLLERR | POLLHUP)) break;
    }
    return 0;
}
