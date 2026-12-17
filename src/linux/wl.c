// SPDX-License-Identifier: GPL-3.0-or-later
#include "wl.h"

#include <GLES2/gl2.h>
#include <errno.h>
#include <math.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "hyprland-global-shortcuts-v1-client-protocol.h"
#include "texto.h"
#include "viewporter-client-protocol.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"
#include "ext-background-effect-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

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
static const PlatEntrada *cb;
static struct hyprland_global_shortcuts_manager_v1 *atajos;
static struct xdg_wm_base *wm;
static struct wp_cursor_shape_manager_v1 *formas;
static struct wp_cursor_shape_device_v1 *forma_dev;
static uint32_t serial_entrada;
static int forma_actual = -1;
static struct wl_keyboard *teclado;
static struct xkb_context *xkb;
static struct xkb_keymap *mapa;
static struct xkb_state *xestado;
static Sup *foco;  /* ventana con el foco del teclado */
static Sup *sobre; /* superficie bajo el mouse */

#define MAX_SALIDAS 8
static struct {
    uint32_t id;
    struct wl_output *o;
    char nombre[32];
} salidas[MAX_SALIDAS];
static int nsalidas;

struct wl_display *wl_dpy(void) { return dpy; }

static struct wl_shm *shm;
static struct ext_background_effect_manager_v1 *efectos;
static uint32_t efectos_caps;
static void ef_caps(void *d, struct ext_background_effect_manager_v1 *m, uint32_t flags)
{
    (void)d, (void)m;
    efectos_caps = flags;
}
static const struct ext_background_effect_manager_v1_listener ef_listener = {ef_caps};
int plat_transparencia(void) { return 1; }
int plat_blur_compositor(void) { return efectos && (efectos_caps & EXT_BACKGROUND_EFFECT_MANAGER_V1_CAPABILITY_BLUR); }
static struct zwlr_screencopy_manager_v1 *screencopy;
struct wl_shm *wl_shm_(void) { return shm; }
struct zwlr_screencopy_manager_v1 *wl_screencopy(void) { return screencopy; }

struct wl_output *wl_salida(const char *nombre)
{
    for (int i = 0; i < nsalidas; i++)
        if (!strcmp(salidas[i].nombre, nombre)) return salidas[i].o;
    return NULL;
}

/* ---------- superficies ---------- */

struct SupPlat {
    struct wl_surface *wl;
    struct zwlr_layer_surface_v1 *ls; /* popup (layer-shell)... */
    struct xdg_surface *xs;           /* ...o ventana normal (xdg-shell) */
    struct xdg_toplevel *xt;
    struct wp_viewport *vp;
    struct wp_fractional_scale_v1 *fs;
    struct wl_egl_window *ew;
    EGLSurface es;
    struct ext_background_effect_surface_v1 *be;
    int blur_w, blur_h, blur_puesto; /* lo último que se le pidió al compositor */
    struct wl_output *salida; /* popup: dónde se creó */
    int oculta;               /* popup sin mostrar: el próximo sup_popup hace el commit inicial */
    int muerta;               /* recibió closed */
    int pedido_w, pedido_h;   /* popup: el último set_size (0 = ninguno) */
};

/* Ajusta el buffer EGL al tamaño lógico × escala, y le dice al compositor (viewporter) que ese buffer
 * se muestra en w × h lógicos. Así a escala 1.25 se dibuja en resolución nativa, sin borroneo. */
static void tamano_buffer(Sup *s)
{
    int bw = (int)(s->w * s->escala + 0.5), bh = (int)(s->h * s->escala + 0.5);
    if (bw < 1) bw = 1;
    if (bh < 1) bh = 1;
    if (!s->p->ew) {
        s->p->ew = wl_egl_window_create(s->p->wl, bw, bh);
        s->p->es = eglCreateWindowSurface(edpy, ecfg, (EGLNativeWindowType)s->p->ew, NULL);
        eglMakeCurrent(edpy, s->p->es, s->p->es, ectx);
        eglSwapInterval(edpy, 0); /* no bloquear esperando frames */
    } else if (bw != s->bw || bh != s->bh) {
        wl_egl_window_resize(s->p->ew, bw, bh, 0, 0);
    }
    s->bw = bw;
    s->bh = bh;
    wp_viewport_set_destination(s->p->vp, s->w, s->h);
}

/*
 * Blur del compositor detrás de la superficie (ext-background-effect-v1). La región es la forma del
 * popup: rectángulo con las esquinas redondeadas en escalones de 1 px, así el blur no asoma por
 * fuera del borde redondeado. Se manda solo cuando cambia; se aplica con el próximo commit.
 */
static void actualizar_blur(Sup *s)
{
    if (!efectos || !(efectos_caps & EXT_BACKGROUND_EFFECT_MANAGER_V1_CAPABILITY_BLUR) || !s->p->wl) return;
    if (!s->p->be && s->blur <= 0) return;
    if (s->p->be && s->p->blur_w == s->w && s->p->blur_h == s->h && s->p->blur_puesto == s->blur) return;
    if (!s->p->be) s->p->be = ext_background_effect_manager_v1_get_background_effect(efectos, s->p->wl);
    if (s->blur <= 0) {
        ext_background_effect_surface_v1_set_blur_region(s->p->be, NULL);
    } else {
        struct wl_region *rg = wl_compositor_create_region(compositor);
        int r = s->blur * 2 > s->h ? s->h / 2 : s->blur, w = s->w, h = s->h;
        if (r * 2 > w) r = w / 2;
        wl_region_add(rg, 0, r, w, h - 2 * r);
        for (int i = 0; i < r; i++) {
            double dy = r - i - 0.5;
            int in = (int)ceil(r - sqrt((double)r * r - dy * dy));
            if (w > 2 * in) {
                wl_region_add(rg, in, i, w - 2 * in, 1);
                wl_region_add(rg, in, h - 1 - i, w - 2 * in, 1);
            }
        }
        ext_background_effect_surface_v1_set_blur_region(s->p->be, rg);
        wl_region_destroy(rg);
    }
    s->p->blur_w = s->w;
    s->p->blur_h = s->h;
    s->p->blur_puesto = s->blur;
}

void sup_pintar(Sup *s)
{
    if (!s->p || !s->configurado || !s->p->ew) return;
    eglMakeCurrent(edpy, s->p->es, s->p->es, ectx);
    dibujo_inicio(s->bw, s->bh);
    s->pintar(s);
    dibujo_fin();
    actualizar_blur(s);
    eglSwapBuffers(edpy, s->p->es); /* adjunta el buffer y hace commit */
}

static void refrescar(Sup *s)
{
    if (s->refrescar) s->refrescar(s);
    else sup_pintar(s);
}

static void ls_configure(void *data, struct zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h)
{
    Sup *s = data;
    /* Uno que quedó en viaje de antes de ocultarlo (p. ej. un cambio de tamaño): dibujar ahora
     * adjuntaría un buffer a la superficie desmapeada, y eso es un error de protocolo. */
    if (s->p && s->p->oculta) return;
    /* Otro que no es la respuesta a nuestro set_size: cuando otra capa del monitor hace su primer
     * commit, Hyprland reacomoda todas y a esta (si todavía no hizo el suyo) le manda el monitor
     * entero. Dibujarlo sería un cuadro del popup a pantalla completa; el bueno llega enseguida. */
    if (s->p->pedido_w && ((int)w != s->p->pedido_w || (int)h != s->p->pedido_h)) return;
    zwlr_layer_surface_v1_ack_configure(ls, serial);
    s->w = (int)w;
    s->h = (int)h;
    s->configurado = 1;
    tamano_buffer(s);
    refrescar(s);
}

static void ls_closed(void *data, struct zwlr_layer_surface_v1 *ls)
{
    (void)ls;
    Sup *s = data;
    s->configurado = 0;
    s->p->muerta = 1; /* el compositor la descartó (p. ej. se fue el monitor): no sirve para reusar */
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
        tamano_buffer(s);
        refrescar(s);
    }
}

static const struct wp_fractional_scale_v1_listener fs_listener = {fs_preferida};

void sup_input(Sup *s, int recibe)
{
    s->recibe = recibe;
    if (!s->p) return; /* se aplica al crearla */
    if (recibe) {
        wl_surface_set_input_region(s->p->wl, NULL); /* NULL = toda la superficie */
    } else {
        struct wl_region *r = wl_compositor_create_region(compositor);
        wl_surface_set_input_region(s->p->wl, r);
        wl_region_destroy(r);
    }
}

/* Limpia el estado interno de Sup preservando solo la configuración del dueño. */
static void sup_reset_interno(Sup *s)
{
    void (*pintar)(Sup *) = s->pintar, (*refr)(Sup *) = s->refrescar;
    int blur = s->blur, recibe = s->recibe;
    memset(s, 0, sizeof *s);
    s->pintar = pintar;
    s->refrescar = refr;
    s->blur = blur;
    s->recibe = recibe;
}

static void sup_crear(Sup *s, struct wl_output *salida, uint32_t anclas, int w, int h, double escala)
{
    sup_reset_interno(s);
    s->p = calloc(1, sizeof *s->p);
    s->escala = escala;
    s->p->wl = wl_compositor_create_surface(compositor);
    wl_surface_set_user_data(s->p->wl, s); /* para saber qué Sup es en los eventos del puntero */
    s->p->vp = wp_viewporter_get_viewport(viewporter, s->p->wl);
    s->p->fs = wp_fractional_scale_manager_v1_get_fractional_scale(fs_mgr, s->p->wl);
    wp_fractional_scale_v1_add_listener(s->p->fs, &fs_listener, s);
    s->p->salida = salida;
    s->p->ls = zwlr_layer_shell_v1_get_layer_surface(layer_shell, s->p->wl, salida, ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
                                                  "yomipop");
    zwlr_layer_surface_v1_add_listener(s->p->ls, &ls_listener, s);
    zwlr_layer_surface_v1_set_anchor(s->p->ls, anclas);
    zwlr_layer_surface_v1_set_size(s->p->ls, (uint32_t)w, (uint32_t)h);
    zwlr_layer_surface_v1_set_keyboard_interactivity(s->p->ls, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);
    sup_input(s, s->recibe);
}

/*
 * El popup no se destruye al ocultarlo: se desmapea (commit sin buffer) y se vuelve a mapear igual que
 * uno nuevo (commit inicial, configure, dibujo), pero con la superficie EGL y sus buffers ya hechos.
 * Solo se rehace si cambia de monitor.
 */
static void popup_listo(Sup *s, const Monitor *m, int w, int h)
{
    struct wl_output *salida = wl_salida(m->nombre);
    if (s->p && (!s->p->ls || s->p->muerta || s->p->salida != salida)) sup_destruir(s);
    if (s->p) {
        if (s->p->oculta) s->escala = m->escala;
        return;
    }
    sup_crear(s, salida, ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT, w, h, m->escala);
    s->p->oculta = 1;
    /* La superficie EGL no: se crea en el primer configure, ya del tamaño justo (cuesta menos de
     * 1 ms). Creada antes con otro tamaño y agrandada después, el primer cuadro salía vacío. */
}

void sup_preparar(Sup *s, const Monitor *m) { popup_listo(s, m, 1, 1); }

void sup_ocultar(Sup *s)
{
    if (!s->p || !s->p->ls) {
        sup_destruir(s);
        return;
    }
    if (s->p->oculta) return;
    wl_surface_attach(s->p->wl, NULL, 0, 0);
    wl_surface_commit(s->p->wl);
    s->configurado = 0;
    s->p->oculta = 1;
}

void sup_popup(Sup *s, const Monitor *m, int x, int y, int w, int h)
{
    popup_listo(s, m, w, h);
    s->p->oculta = 0;
    zwlr_layer_surface_v1_set_margin(s->p->ls, y, 0, 0, x);
    if (!s->configurado || w != s->w || h != s->h) {
        zwlr_layer_surface_v1_set_size(s->p->ls, (uint32_t)w, (uint32_t)h);
        s->p->pedido_w = w, s->p->pedido_h = h;
        wl_surface_commit(s->p->wl); /* el configure que vuelve dispara refrescar() */
    } else {
        sup_pintar(s); /* el commit del dibujo lleva también el margen nuevo */
    }
}

/* ---------- ventanas normales (xdg-shell) ---------- */

static void xs_configure(void *data, struct xdg_surface *xs, uint32_t serial)
{
    Sup *s = data;
    xdg_surface_ack_configure(xs, serial);
    s->configurado = 1;
    tamano_buffer(s);
    refrescar(s);
}
static const struct xdg_surface_listener xs_listener = {xs_configure};

/* El tamaño es fijo: se ignora lo que proponga el compositor. */
static void xt_configure(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *st)
{
    (void)d; (void)t; (void)w; (void)h; (void)st;
}
static void xt_close(void *d, struct xdg_toplevel *t) { (void)t; ((Sup *)d)->cerrada = 1; }
static void xt_bounds(void *d, struct xdg_toplevel *t, int32_t w, int32_t h) { (void)d; (void)t; (void)w; (void)h; }
static void xt_caps(void *d, struct xdg_toplevel *t, struct wl_array *c) { (void)d; (void)t; (void)c; }
static const struct xdg_toplevel_listener xt_listener = {
    .configure = xt_configure, .close = xt_close, .configure_bounds = xt_bounds, .wm_capabilities = xt_caps};

static void wm_ping(void *d, struct xdg_wm_base *b, uint32_t serial) { (void)d; xdg_wm_base_pong(b, serial); }
static const struct xdg_wm_base_listener wm_listener = {wm_ping};

void sup_ventana(Sup *s, const char *titulo, int w, int h)
{
    sup_reset_interno(s);
    s->p = calloc(1, sizeof *s->p);
    s->escala = 1;
    s->w = w;
    s->h = h;
    s->p->wl = wl_compositor_create_surface(compositor);
    wl_surface_set_user_data(s->p->wl, s);
    s->p->vp = wp_viewporter_get_viewport(viewporter, s->p->wl);
    s->p->fs = wp_fractional_scale_manager_v1_get_fractional_scale(fs_mgr, s->p->wl);
    wp_fractional_scale_v1_add_listener(s->p->fs, &fs_listener, s);
    s->p->xs = xdg_wm_base_get_xdg_surface(wm, s->p->wl);
    xdg_surface_add_listener(s->p->xs, &xs_listener, s);
    s->p->xt = xdg_surface_get_toplevel(s->p->xs);
    xdg_toplevel_add_listener(s->p->xt, &xt_listener, s);
    xdg_toplevel_set_title(s->p->xt, titulo);
    xdg_toplevel_set_app_id(s->p->xt, "yomiocr");
    xdg_toplevel_set_min_size(s->p->xt, w, h); /* min = max: Hyprland la deja flotante */
    xdg_toplevel_set_max_size(s->p->xt, w, h);
    wl_surface_commit(s->p->wl);
}

void sup_destruir(Sup *s)
{
    if (!s->p) return;
    if (s->p->es) {
        eglMakeCurrent(edpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ectx);
        eglDestroySurface(edpy, s->p->es);
    }
    if (s->p->ew) wl_egl_window_destroy(s->p->ew);
    if (s->p->be) ext_background_effect_surface_v1_destroy(s->p->be);
    if (s->p->ls) zwlr_layer_surface_v1_destroy(s->p->ls);
    if (s->p->xt) xdg_toplevel_destroy(s->p->xt);
    if (s->p->xs) xdg_surface_destroy(s->p->xs);
    if (s->p->fs) wp_fractional_scale_v1_destroy(s->p->fs);
    if (s->p->vp) wp_viewport_destroy(s->p->vp);
    if (s->p->wl) wl_surface_destroy(s->p->wl);
    if (sobre == s) sobre = NULL;
    if (foco == s) foco = NULL;
    free(s->p);
    sup_reset_interno(s);
}

/* ---------- puntero: se reenvía al programa junto con la Sup ---------- */

static Sup *sup_de(struct wl_surface *w) { return w ? wl_surface_get_user_data(w) : NULL; }

void plat_cursor_forma(int forma)
{
    if (!forma_dev || !sobre || forma == forma_actual) return;
    static const uint32_t f[] = {WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT, WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER,
                                 WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT};
    wp_cursor_shape_device_v1_set_shape(forma_dev, serial_entrada, f[forma < 0 || forma > 2 ? 0 : forma]);
    forma_actual = forma;
}

static void p_enter(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y)
{
    (void)d; (void)p;
    sobre = sup_de(s);
    serial_entrada = serial;
    forma_actual = -1;
    plat_cursor_forma(0); /* sin esto el cursor queda con la forma de la última ventana */
    if (sobre && cb->enter) cb->enter(sobre, wl_fixed_to_double(x), wl_fixed_to_double(y));
}

static void p_leave(void *d, struct wl_pointer *p, uint32_t serial, struct wl_surface *s)
{
    (void)d; (void)p; (void)serial;
    Sup *ss = sup_de(s);
    if (ss && cb->leave) cb->leave(ss);
    sobre = NULL;
}

static void p_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
    (void)d; (void)p; (void)t;
    if (sobre && cb->motion) cb->motion(sobre, wl_fixed_to_double(x), wl_fixed_to_double(y));
}

static void p_button(void *d, struct wl_pointer *p, uint32_t serial, uint32_t t, uint32_t b, uint32_t st)
{
    (void)d; (void)p; (void)serial; (void)t;
    if (sobre && cb->button) cb->button(sobre, b, st == WL_POINTER_BUTTON_STATE_PRESSED);
}

static void p_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t eje, wl_fixed_t v)
{
    (void)d; (void)p; (void)t;
    if (sobre && eje == WL_POINTER_AXIS_VERTICAL_SCROLL && cb->axis) cb->axis(sobre, wl_fixed_to_double(v));
}

static void p_nada(void *d, struct wl_pointer *p) { (void)d; (void)p; }
static void p_nada_u(void *d, struct wl_pointer *p, uint32_t a) { (void)d; (void)p; (void)a; }
static void p_nada_uu(void *d, struct wl_pointer *p, uint32_t a, uint32_t b) { (void)d; (void)p; (void)a; (void)b; }
static void p_nada_ui(void *d, struct wl_pointer *p, uint32_t a, int32_t b) { (void)d; (void)p; (void)a; (void)b; }

/* El seat se pide en versión 5: los eventos más nuevos nunca llegan. */
static const struct wl_pointer_listener p_listener = {
    .enter = p_enter, .leave = p_leave, .motion = p_motion, .button = p_button, .axis = p_axis,
    .frame = p_nada, .axis_source = p_nada_u, .axis_stop = p_nada_uu, .axis_discrete = p_nada_ui,
};

/* ---------- teclado (xkbcommon traduce códigos de tecla a texto según tu distribución) ---------- */

static void k_keymap(void *d, struct wl_keyboard *k, uint32_t fmt, int32_t fd, uint32_t tam)
{
    (void)d; (void)k;
    if (fmt != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) {
        close(fd);
        return;
    }
    char *m = mmap(NULL, tam, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return;
    if (!xkb) xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_keymap *nuevo = xkb_keymap_new_from_string(xkb, m, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(m, tam);
    if (!nuevo) return;
    if (xestado) xkb_state_unref(xestado);
    if (mapa) xkb_keymap_unref(mapa);
    mapa = nuevo;
    xestado = xkb_state_new(mapa);
}
static void k_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *w, struct wl_array *a)
{
    (void)d; (void)k; (void)s; (void)a;
    foco = sup_de(w);
}
static void k_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *w)
{
    (void)d; (void)k; (void)s; (void)w;
    foco = NULL;
}
static void k_key(void *d, struct wl_keyboard *k, uint32_t serial, uint32_t t, uint32_t tecla, uint32_t st)
{
    (void)d; (void)k; (void)serial; (void)t;
    if (st != WL_KEYBOARD_KEY_STATE_PRESSED || !xestado || !foco || !cb->tecla) return;
    xkb_keycode_t kc = tecla + 8; /* evdev -> xkb */
    char utf8[16] = "";
    xkb_state_key_get_utf8(xestado, kc, utf8, sizeof utf8);
    cb->tecla(foco, xkb_state_key_get_one_sym(xestado, kc), utf8);
}
static void k_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t dep, uint32_t lat, uint32_t blo, uint32_t g)
{
    (void)d; (void)k; (void)s;
    if (xestado) xkb_state_update_mask(xestado, dep, lat, blo, 0, 0, g);
}
static void k_repeat(void *d, struct wl_keyboard *k, int32_t r, int32_t dl) { (void)d; (void)k; (void)r; (void)dl; }
static const struct wl_keyboard_listener k_listener = {
    .keymap = k_keymap, .enter = k_enter, .leave = k_leave, .key = k_key, .modifiers = k_mods, .repeat_info = k_repeat,
};

int plat_ctrl(void)
{
    return xestado && xkb_state_mod_name_is_active(xestado, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;
}

static void seat_caps(void *d, struct wl_seat *s, uint32_t caps)
{
    (void)d;
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !puntero) {
        puntero = wl_seat_get_pointer(s);
        wl_pointer_add_listener(puntero, &p_listener, NULL);
        if (formas) forma_dev = wp_cursor_shape_manager_v1_get_pointer(formas, puntero);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && puntero) {
        if (forma_dev) {
            wp_cursor_shape_device_v1_destroy(forma_dev);
            forma_dev = NULL;
        }
        wl_pointer_release(puntero);
        puntero = NULL;
        sobre = NULL;
        forma_actual = -1;
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !teclado && cb->tecla) {
        teclado = wl_seat_get_keyboard(s);
        wl_keyboard_add_listener(teclado, &k_listener, NULL);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && teclado) {
        wl_keyboard_release(teclado);
        teclado = NULL;
        foco = NULL;
    }
}
static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d; (void)s; (void)n; }
static const struct wl_seat_listener seat_listener = {seat_caps, seat_name};

/* ---------- salidas: solo nos interesa el nombre (DP-1...) para cruzarlo con Hyprland ---------- */

static void o_name(void *d, struct wl_output *o, const char *nombre)
{
    (void)d;
    for (int i = 0; i < nsalidas; i++)
        if (salidas[i].o == o) {
            snprintf(salidas[i].nombre, sizeof salidas[i].nombre, "%s", nombre);
            return;
        }
}
static void o_geometry(void *d, struct wl_output *o, int32_t x, int32_t y, int32_t pw, int32_t ph, int32_t sp,
                       const char *mk, const char *md, int32_t t)
{
    (void)d; (void)o; (void)x; (void)y; (void)pw; (void)ph; (void)sp; (void)mk; (void)md; (void)t;
}
static void o_mode(void *d, struct wl_output *o, uint32_t f, int32_t w, int32_t h, int32_t r)
{
    (void)d; (void)o; (void)f; (void)w; (void)h; (void)r;
}
static void o_done(void *d, struct wl_output *o) { (void)d; (void)o; }
static void o_scale(void *d, struct wl_output *o, int32_t f) { (void)d; (void)o; (void)f; }
static void o_desc(void *d, struct wl_output *o, const char *s) { (void)d; (void)o; (void)s; }
static const struct wl_output_listener o_listener = {
    .geometry = o_geometry, .mode = o_mode, .done = o_done, .scale = o_scale, .name = o_name, .description = o_desc,
};

/* ---------- atajo global de Hyprland ---------- */

static void at_pressed(void *d, struct hyprland_global_shortcut_v1 *a, uint32_t h, uint32_t l, uint32_t n)
{
    (void)a; (void)h; (void)l; (void)n;
    ((void (*)(int))d)(1);
}
static void at_released(void *d, struct hyprland_global_shortcut_v1 *a, uint32_t h, uint32_t l, uint32_t n)
{
    (void)a; (void)h; (void)l; (void)n;
    ((void (*)(int))d)(0);
}
static const struct hyprland_global_shortcut_v1_listener at_listener = {at_pressed, at_released};

int wl_atajo(const char *app_id, const char *id, const char *descripcion, void (*fn)(int))
{
    if (!atajos) return -1;
    struct hyprland_global_shortcut_v1 *a =
        hyprland_global_shortcuts_manager_v1_register_shortcut(atajos, id, app_id, descripcion, "");
    hyprland_global_shortcut_v1_add_listener(a, &at_listener, (void *)fn);
    wl_display_roundtrip(dpy); /* si ya está registrado por otro programa, el compositor lo rechaza */
    return 0;
}

/* ---------- registro ---------- */

static void reg_global(void *d, struct wl_registry *r, uint32_t id, const char *iface, uint32_t ver)
{
    (void)d;
    if (!strcmp(iface, wl_compositor_interface.name))
        compositor = wl_registry_bind(r, id, &wl_compositor_interface, ver < 4 ? ver : 4);
    else if (!strcmp(iface, wl_seat_interface.name) && !seat) {
        seat = wl_registry_bind(r, id, &wl_seat_interface, ver < 5 ? ver : 5);
        wl_seat_add_listener(seat, &seat_listener, NULL);
    } else if (!strcmp(iface, wl_output_interface.name) && nsalidas < MAX_SALIDAS && ver >= 4) {
        salidas[nsalidas].id = id;
        salidas[nsalidas].o = wl_registry_bind(r, id, &wl_output_interface, 4);
        salidas[nsalidas].nombre[0] = 0;
        wl_output_add_listener(salidas[nsalidas].o, &o_listener, NULL);
        nsalidas++;
    } else if (!strcmp(iface, zwlr_layer_shell_v1_interface.name))
        layer_shell = wl_registry_bind(r, id, &zwlr_layer_shell_v1_interface, ver < 4 ? ver : 4);
    else if (!strcmp(iface, wp_fractional_scale_manager_v1_interface.name))
        fs_mgr = wl_registry_bind(r, id, &wp_fractional_scale_manager_v1_interface, 1);
    else if (!strcmp(iface, wp_viewporter_interface.name))
        viewporter = wl_registry_bind(r, id, &wp_viewporter_interface, 1);
    else if (!strcmp(iface, wp_cursor_shape_manager_v1_interface.name)) {
        formas = wl_registry_bind(r, id, &wp_cursor_shape_manager_v1_interface, 1);
        if (puntero && !forma_dev) forma_dev = wp_cursor_shape_manager_v1_get_pointer(formas, puntero);
    }
    else if (!strcmp(iface, xdg_wm_base_interface.name)) {
        wm = wl_registry_bind(r, id, &xdg_wm_base_interface, 1);
        xdg_wm_base_add_listener(wm, &wm_listener, NULL);
    } else if (!strcmp(iface, wl_shm_interface.name))
        shm = wl_registry_bind(r, id, &wl_shm_interface, 1);
    else if (!strcmp(iface, ext_background_effect_manager_v1_interface.name)) {
        efectos = wl_registry_bind(r, id, &ext_background_effect_manager_v1_interface, 1);
        ext_background_effect_manager_v1_add_listener(efectos, &ef_listener, NULL);
    } else if (!strcmp(iface, zwlr_screencopy_manager_v1_interface.name))
        screencopy = wl_registry_bind(r, id, &zwlr_screencopy_manager_v1_interface, ver < 3 ? ver : 3);
    else if (!strcmp(iface, hyprland_global_shortcuts_manager_v1_interface.name))
        atajos = wl_registry_bind(r, id, &hyprland_global_shortcuts_manager_v1_interface, 1);
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t id)
{
    (void)d; (void)r;
    for (int i = 0; i < nsalidas; i++)
        if (salidas[i].id == id) {
            wl_output_release(salidas[i].o);
            memmove(&salidas[i], &salidas[i + 1], sizeof salidas[0] * (size_t)(nsalidas - 1 - i));
            nsalidas--;
            return;
        }
}
static const struct wl_registry_listener reg_listener = {reg_global, reg_remove};

void plat_explicar_error(void)
{
    int e = wl_display_get_error(dpy);
    if (!e) return;
    const struct wl_interface *iface = NULL;
    uint32_t id;
    if (e == EPROTO) {
        uint32_t cod = wl_display_get_protocol_error(dpy, &iface, &id);
        if (iface == &hyprland_global_shortcut_v1_interface ||
            iface == &hyprland_global_shortcuts_manager_v1_interface)
            fprintf(stderr, "Hyprland rechazó el atajo global (código %u): ¿hay otro yomiocr abierto?\n", cod);
        else
            fprintf(stderr, "error de protocolo Wayland en %s (código %u)\n", iface ? iface->name : "?", cod);
    } else {
        fprintf(stderr, "se cortó la conexión con el compositor: %s\n", strerror(e));
    }
}

int wl_iniciar(const PlatEntrada *p)
{
    cb = p;
    dpy = wl_display_connect(NULL);
    if (!dpy) {
        fprintf(stderr, "no hay display Wayland\n");
        return -1;
    }
    struct wl_registry *reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &reg_listener, NULL);
    wl_display_roundtrip(dpy); /* globals */
    wl_display_roundtrip(dpy); /* nombres de las salidas */
    if (!compositor || !layer_shell || !fs_mgr || !viewporter) {
        fprintf(stderr, "faltan protocolos (layer-shell, fractional-scale o viewporter)\n");
        return -1;
    }
    edpy = eglGetDisplay((EGLNativeDisplayType)dpy);
    if (!eglInitialize(edpy, NULL, NULL) || !eglBindAPI(EGL_OPENGL_ES_API)) {
        fprintf(stderr, "EGL no inicializa\n");
        return -1;
    }
    const EGLint attrs[] = {EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    EGLint n;
    if (!eglChooseConfig(edpy, attrs, &ecfg, 1, &n) || n < 1 ||
        !(ectx = eglCreateContext(edpy, ecfg, EGL_NO_CONTEXT, ctx_attrs))) {
        fprintf(stderr, "EGL: sin config/contexto GLES2 con alfa\n");
        return -1;
    }
    return 0;
}
