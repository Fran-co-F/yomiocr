// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Captura de pantalla. Camino normal: wlr-screencopy por nuestra propia conexión Wayland. Le
 * pasamos un buffer de memoria compartida, Hyprland copia ahí los píxeles y los convertimos a RGB.
 * Nada de procesos, ni codificar y decodificar una imagen.
 *
 * Si el compositor no ofrece screencopy (o el monitor está rotado, donde el buffer viene sin rotar),
 * se usa grim: escribe un PPM (cabecera de texto + RGB crudo) en un pipe.
 */
#define _GNU_SOURCE
#include "plat.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wayland-client.h>

#include "wl.h"
#include "wlr-screencopy-unstable-v1-client-protocol.h"

/* Deja im con tamaño w x h (reutiliza el buffer si ya lo tiene). */
static int dimensionar(Imagen *im, int w, int h)
{
    if (im->rgb && im->w == w && im->h == h) return 0;
    uint8_t *buf = malloc((size_t)w * (size_t)h * 3);
    if (!buf) return -1;
    free(im->rgb);
    im->rgb = buf;
    im->w = w;
    im->h = h;
    return 0;
}

/* ---------- wlr-screencopy ---------- */

typedef struct {
    uint32_t formato, w, h, stride;
    int hay_buffer, buffer_listo, y_invertida, listo, fallo;
} Cuadro;

static int formato_ok(uint32_t f)
{
    return f == WL_SHM_FORMAT_XRGB8888 || f == WL_SHM_FORMAT_ARGB8888 || f == WL_SHM_FORMAT_XBGR8888 ||
           f == WL_SHM_FORMAT_ABGR8888;
}

static void f_buffer(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t fmt, uint32_t w, uint32_t h, uint32_t st)
{
    (void)f;
    Cuadro *c = d;
    if (c->hay_buffer || !formato_ok(fmt)) return;
    c->formato = fmt;
    c->w = w;
    c->h = h;
    c->stride = st;
    c->hay_buffer = 1;
}
static void f_flags(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t flags)
{
    (void)f;
    ((Cuadro *)d)->y_invertida = (flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT) != 0;
}
static void f_ready(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t a, uint32_t b, uint32_t c_)
{
    (void)f, (void)a, (void)b, (void)c_;
    ((Cuadro *)d)->listo = 1;
}
static void f_failed(void *d, struct zwlr_screencopy_frame_v1 *f)
{
    (void)f;
    ((Cuadro *)d)->fallo = 1;
}
static void f_damage(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    (void)d, (void)f, (void)x, (void)y, (void)w, (void)h;
}
static void f_dmabuf(void *d, struct zwlr_screencopy_frame_v1 *f, uint32_t fmt, uint32_t w, uint32_t h)
{
    (void)d, (void)f, (void)fmt, (void)w, (void)h;
}
static void f_buffer_done(void *d, struct zwlr_screencopy_frame_v1 *f)
{
    (void)f;
    ((Cuadro *)d)->buffer_listo = 1;
}
static const struct zwlr_screencopy_frame_v1_listener f_listener = {f_buffer, f_flags, f_ready, f_failed,
                                                                    f_damage, f_dmabuf, f_buffer_done};

/* Un buffer de memoria compartida que se guarda entre capturas: crear uno de 14 MB por captura
 * (memfd + mmap) obliga a llenar de cero cada página de nuevo, de los dos lados. Hay dos: el de las
 * zonas y el del monitor entero (que además queda para convertirlo después, ver capturar_entera). */
typedef struct {
    int fd;
    uint8_t *px;
    size_t tam;
    struct wl_shm_pool *pool;
    struct wl_buffer *buf;
    uint32_t w, h, stride, formato;
    int y_invertida, valida; /* valida: tiene una captura entera sin convertir todavía */
} Cruda;
static Cruda crudas[2] = {{.fd = -1}, {.fd = -1}};
enum { C_ZONA, C_ENTERA };

static void cruda_soltar(Cruda *c)
{
    if (c->buf) wl_buffer_destroy(c->buf);
    if (c->pool) wl_shm_pool_destroy(c->pool);
    if (c->px && c->px != MAP_FAILED) munmap(c->px, c->tam);
    if (c->fd >= 0) close(c->fd);
    *c = (Cruda){.fd = -1};
}

/* Con grim no hay cruda: la entera se convierte de una y se guarda acá. */
static Imagen entera_grim;
static int hay_entera_grim;

void capturar_liberar(void)
{
    for (int i = 0; i < 2; i++) cruda_soltar(&crudas[i]);
    imagen_liberar(&entera_grim);
    entera_grim = (Imagen){0};
    hay_entera_grim = 0;
}

/* Deja en c un buffer para w x h con ese formato (el mismo de la vez anterior si coincide). */
static int cruda_preparar(Cruda *c, uint32_t w, uint32_t h, uint32_t stride, uint32_t formato)
{
    if (c->buf && c->w == w && c->h == h && c->stride == stride && c->formato == formato) return 0;
    cruda_soltar(c);
    size_t tam = (size_t)stride * h;
    if (!w || !h || stride < w * 4 || tam == 0 || tam > INT32_MAX) return -1;
    c->tam = tam;
    c->fd = memfd_create("yomiocr-captura", MFD_CLOEXEC);
    if (c->fd < 0 || ftruncate(c->fd, (off_t)tam) < 0) goto mal;
    c->px = mmap(NULL, tam, PROT_READ | PROT_WRITE, MAP_SHARED, c->fd, 0);
    if (c->px == MAP_FAILED) goto mal;
    if (!(c->pool = wl_shm_create_pool(wl_shm_(), c->fd, (int32_t)tam))) goto mal;
    if (!(c->buf = wl_shm_pool_create_buffer(c->pool, 0, (int32_t)w, (int32_t)h, (int32_t)stride, formato))) goto mal;
    c->w = w, c->h = h, c->stride = stride, c->formato = formato;
    return 0;
mal:
    cruda_soltar(c);
    return -1;
}

/* Pasa a RGB el rectángulo (x, y, w, h) de la captura cruda. */
static int convertir(const Cruda *c, int x, int y, int w, int h, Imagen *im)
{
    if (x < 0 || y < 0 || w <= 0 || h <= 0 || (uint32_t)(x + w) > c->w || (uint32_t)(y + h) > c->h) return -1;
    if (dimensionar(im, w, h)) return -1;
    /* XRGB/ARGB: en memoria B G R x. XBGR/ABGR: R G B x. */
    int bgr = c->formato == WL_SHM_FORMAT_XRGB8888 || c->formato == WL_SHM_FORMAT_ARGB8888;
    for (int fy = 0; fy < h; fy++) {
        uint32_t sy = (uint32_t)(y + fy);
        const uint8_t *s = c->px + (size_t)(c->y_invertida ? c->h - 1 - sy : sy) * c->stride + (size_t)x * 4;
        uint8_t *o = im->rgb + (size_t)fy * (size_t)w * 3;
        if (bgr)
            for (int fx = 0; fx < w; fx++, s += 4, o += 3) o[0] = s[2], o[1] = s[1], o[2] = s[0];
        else
            for (int fx = 0; fx < w; fx++, s += 4, o += 3) o[0] = s[0], o[1] = s[1], o[2] = s[2];
    }
    return 0;
}

/* Copia la salida (o la región x, y, w, h lógica) a la cruda `cual`. */
static int por_screencopy(struct wl_output *salida, int x, int y, int w, int h, int cual)
{
    struct zwlr_screencopy_manager_v1 *mgr = wl_screencopy();
    if (!mgr || !wl_shm_() || !salida) return -1;
    struct wl_display *d = wl_dpy();
    /* Cola propia: mientras esperamos la copia no se despachan eventos del puntero ni del atajo. */
    struct wl_event_queue *q = wl_display_create_queue(d);
    if (!q) return -1;
    struct zwlr_screencopy_manager_v1 *mq = wl_proxy_create_wrapper(mgr);
    if (!mq) {
        wl_event_queue_destroy(q);
        return -1;
    }
    wl_proxy_set_queue((struct wl_proxy *)mq, q);
    struct zwlr_screencopy_frame_v1 *f =
        w > 0 ? zwlr_screencopy_manager_v1_capture_output_region(mq, 0, salida, x, y, w, h)
              : zwlr_screencopy_manager_v1_capture_output(mq, 0, salida);
    wl_proxy_wrapper_destroy(mq);
    if (!f) {
        wl_event_queue_destroy(q);
        return -1;
    }
    Cuadro c = {0};
    zwlr_screencopy_frame_v1_add_listener(f, &f_listener, &c);
    int v3 = wl_proxy_get_version((struct wl_proxy *)mgr) >= 3; /* antes de la v3 no hay buffer_done */
    while (!c.fallo && !(v3 ? c.buffer_listo : c.hay_buffer))
        if (wl_display_dispatch_queue(d, q) < 0) c.fallo = 1;

    int ok = -1;
    Cruda *cr = &crudas[cual];
    cr->valida = 0;
    if (c.fallo || !c.hay_buffer || cruda_preparar(cr, c.w, c.h, c.stride, c.formato)) goto fin;
    zwlr_screencopy_frame_v1_copy(f, cr->buf);
    while (!c.listo && !c.fallo)
        if (wl_display_dispatch_queue(d, q) < 0) c.fallo = 1;
    if (c.fallo) goto fin;
    cr->y_invertida = c.y_invertida;
    ok = 0;
fin:
    zwlr_screencopy_frame_v1_destroy(f);
    wl_event_queue_destroy(q);
    return ok;
}

/* ---------- grim ---------- */

static int por_grim(const Monitor *m, int x, int y, int w, int h, Imagen *im)
{
    char geo[64];
    if (w > 0) snprintf(geo, sizeof geo, "%d,%d %dx%d", m->x + x, m->y + y, w, h);
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(p[1], 1);
        if (w > 0) execlp("grim", "grim", "-g", geo, "-t", "ppm", "-", (char *)NULL);
        else execlp("grim", "grim", "-o", m->nombre, "-t", "ppm", "-", (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    FILE *f = fdopen(p[0], "rb");
    int iw, ih, max, ok = -1;
    if (f && fscanf(f, "P6 %d %d %d", &iw, &ih, &max) == 3 && max == 255 && iw > 0 && ih > 0) {
        fgetc(f);
        if (!dimensionar(im, iw, ih) && fread(im->rgb, 1, (size_t)iw * (size_t)ih * 3, f) == (size_t)iw * (size_t)ih * 3)
            ok = 0;
    }
    if (f) fclose(f);
    else close(p[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    return ok == 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}

static int avisado;

int capturar(const Monitor *m, int x, int y, int w, int h, Imagen *im)
{
    if (!m->transform && !por_screencopy(wl_salida(m->nombre), x, y, w, h, C_ZONA)) {
        const Cruda *c = &crudas[C_ZONA];
        if (!convertir(c, 0, 0, (int)c->w, (int)c->h, im)) return 0;
    }
    if (!avisado && !m->transform) {
        fprintf(stderr, "screencopy no anduvo: uso grim\n");
        avisado = 1;
    }
    return por_grim(m, x, y, w, h, im);
}

int capturar_diferida(const Monitor *m, int zx, int zy, int zw, int zh, Imagen *zona)
{
    hay_entera_grim = 0;
    if (!m->transform && !por_screencopy(wl_salida(m->nombre), 0, 0, 0, 0, C_ENTERA)) {
        Cruda *c = &crudas[C_ENTERA];
        if (zx + zw > (int)c->w) zw = (int)c->w - zx; /* por si el monitor no mide lo que dice */
        if (zy + zh > (int)c->h) zh = (int)c->h - zy;
        if (!convertir(c, zx, zy, zw, zh, zona)) {
            c->valida = 1;
            return 0;
        }
        c->valida = 0;
    }
    if (!avisado && !m->transform) {
        fprintf(stderr, "screencopy no anduvo: uso grim\n");
        avisado = 1;
    }
    if (por_grim(m, 0, 0, 0, 0, &entera_grim)) return -1;
    if (zx + zw > entera_grim.w) zw = entera_grim.w - zx;
    if (zy + zh > entera_grim.h) zh = entera_grim.h - zy;
    if (zx < 0 || zy < 0 || zw <= 0 || zh <= 0 || dimensionar(zona, zw, zh)) return -1;
    for (int y = 0; y < zh; y++)
        memcpy(zona->rgb + (size_t)y * (size_t)zw * 3, entera_grim.rgb + ((size_t)(zy + y) * (size_t)entera_grim.w + (size_t)zx) * 3,
               (size_t)zw * 3);
    hay_entera_grim = 1;
    return 0;
}

int capturar_entera(Imagen *im)
{
    Cruda *c = &crudas[C_ENTERA];
    if (c->valida) return convertir(c, 0, 0, (int)c->w, (int)c->h, im);
    if (!hay_entera_grim || dimensionar(im, entera_grim.w, entera_grim.h)) return -1;
    memcpy(im->rgb, entera_grim.rgb, (size_t)im->w * (size_t)im->h * 3);
    return 0;
}
