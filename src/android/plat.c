// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Implementación de plat.h para Android (app).
 * Un hilo nativo corre el bucle del núcleo (yomi_main) con poll() sobre un eventfd y timers
 * monótonos; el hilo UI de Android empuja eventos (burbuja, toques, captura, cierre) de forma no
 * bloqueante. El dibujo usa EGL/GLES2.
 */
#define _GNU_SOURCE
#include "android_interno.h"
#include "buscar.h"
#include "deconj.h"
#include "dic.h"
#include "diccionarios.h"
#include "ocr.h"
#include "plat.h"
#include "popup_ui.h"
#include "tema.h"
#include "texto.h"
#include "utf8.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "yomiocr", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "yomiocr", __VA_ARGS__)

/* ---------- redirección de stderr a logcat ---------- */

static int log_iniciado;
static int log_pipe[2] = {-1, -1};

static void *hilo_log(void *arg)
{
    (void)arg;
    char buf[1024];
    size_t usado = 0;
    for (;;) {
        ssize_t n = read(log_pipe[0], buf + usado, sizeof buf - 1 - usado);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        usado += (size_t)n;
        buf[usado] = 0;
        char *ini = buf, *nl;
        while ((nl = strchr(ini, '\n'))) {
            *nl = 0;
            if (*ini) __android_log_write(ANDROID_LOG_INFO, "yomiocr", ini);
            ini = nl + 1;
        }
        size_t resto = strlen(ini);
        if (resto >= sizeof buf - 2) {
            __android_log_write(ANDROID_LOG_INFO, "yomiocr", ini);
            usado = 0;
        } else {
            memmove(buf, ini, resto);
            usado = resto;
        }
    }
    return NULL;
}

void android_log_iniciar(void)
{
    if (log_iniciado) return;
    if (pipe2(log_pipe, O_CLOEXEC) != 0) return;
    setvbuf(stderr, NULL, _IOLBF, 0);
    dup2(log_pipe[1], STDERR_FILENO);
    pthread_t th;
    if (pthread_create(&th, NULL, hilo_log, NULL) == 0) {
        pthread_detach(th);
        log_iniciado = 1;
    }
}

/* ---------- reloj y timers ---------- */

double plat_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

#define MAX_TIMERS 16
static struct {
    int activo;
    double proximo;
    int periodo;
} timers[MAX_TIMERS];

static int evfd = -1;
static pthread_mutex_t mu_estado = PTHREAD_MUTEX_INITIALIZER;
static int pidio_salir;

/* Estado de pantalla (actualizado desde Java vía JNI). */
static struct {
    int w, h;
    double escala;
    int rotacion;
} pant = {1080, 2400, 3.0, 0};

void android_pantalla_actualizar(int ancho_px, int alto_px, float escala, int rotacion)
{
    pthread_mutex_lock(&mu_estado);
    if (ancho_px > 0) pant.w = ancho_px;
    if (alto_px > 0) pant.h = alto_px;
    if (escala > 0.25f) pant.escala = escala;
    pant.rotacion = rotacion;
    pthread_mutex_unlock(&mu_estado);
}

static void despertar_bucle(void)
{
    if (evfd < 0) return;
    uint64_t uno = 1;
    (void)write(evfd, &uno, sizeof uno);
}

void android_evento_salir(void)
{
    pthread_mutex_lock(&mu_estado);
    pidio_salir = 1;
    pthread_mutex_unlock(&mu_estado);
    despertar_bucle();
}

void plat_timer(int id, int primera_ms, int periodo_ms)
{
    if (id < 0 || id >= MAX_TIMERS) return;
    if (primera_ms <= 0) {
        timers[id].activo = 0;
        return;
    }
    timers[id].activo = 1;
    timers[id].proximo = plat_ms() + primera_ms;
    timers[id].periodo = periodo_ms;
}

/* ---------- EGL ---------- */

static EGLDisplay edpy = EGL_NO_DISPLAY;
static EGLConfig ecfg;
static EGLContext ectx = EGL_NO_CONTEXT;
static EGLSurface epbuf = EGL_NO_SURFACE;
static int egl_listo;

static int egl_asegurar(void)
{
    if (egl_listo) return 0;
    edpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (edpy == EGL_NO_DISPLAY) {
        LOGE("EGL: eglGetDisplay falló");
        return -1;
    }
    EGLint maj = 0, min = 0;
    if (!eglInitialize(edpy, &maj, &min)) {
        LOGE("EGL: eglInitialize falló (0x%x)", eglGetError());
        return -1;
    }
    const EGLint attr[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE,
    };
    EGLint ncfg = 0;
    if (!eglChooseConfig(edpy, attr, &ecfg, 1, &ncfg) || ncfg < 1) {
        LOGE("EGL: eglChooseConfig falló (0x%x)", eglGetError());
        return -1;
    }
    const EGLint cattr[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    ectx = eglCreateContext(edpy, ecfg, EGL_NO_CONTEXT, cattr);
    if (ectx == EGL_NO_CONTEXT) {
        LOGE("EGL: eglCreateContext falló (0x%x)", eglGetError());
        return -1;
    }
    const EGLint pattr[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    epbuf = eglCreatePbufferSurface(edpy, ecfg, pattr);
    if (epbuf == EGL_NO_SURFACE) {
        LOGE("EGL: pbuffer 1x1 falló (0x%x)", eglGetError());
        return -1;
    }
    if (!eglMakeCurrent(edpy, epbuf, epbuf, ectx)) {
        LOGE("EGL: eglMakeCurrent falló (0x%x)", eglGetError());
        return -1;
    }
    egl_listo = 1;
    LOGI("EGL %d.%d inicializado", maj, min);
    return 0;
}

/* ---------- ciclo de vida y bucle de plat.h ---------- */

static const PlatEntrada *entrada_cb;

int plat_iniciar(const PlatEntrada *e)
{
    entrada_cb = e;
    pthread_mutex_lock(&mu_estado);
    pidio_salir = 0;
    pthread_mutex_unlock(&mu_estado);
    if (evfd < 0) evfd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (evfd < 0) return -1;
    return egl_asegurar();
}

int plat_esperar(int max_ms)
{
    double ahora = plat_ms();
    int espera = max_ms;
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!timers[i].activo) continue;
        int falta = (int)ceil(timers[i].proximo - ahora);
        if (falta < 0) falta = 0;
        if (espera < 0 || falta < espera) espera = falta;
    }
    struct pollfd pfd = {.fd = evfd, .events = POLLIN};
    int pr;
    do {
        pr = poll(&pfd, 1, espera);
    } while (pr < 0 && errno == EINTR);
    if (pr > 0 && (pfd.revents & POLLIN)) {
        uint64_t v;
        while (read(evfd, &v, sizeof v) > 0) {}
    }
    int mask = 0;
    ahora = plat_ms();
    for (int i = 0; i < MAX_TIMERS; i++) {
        if (!timers[i].activo || ahora < timers[i].proximo) continue;
        mask |= 1 << i;
        if (timers[i].periodo > 0) {
            timers[i].proximo += timers[i].periodo;
            if (timers[i].proximo < ahora) timers[i].proximo = ahora + timers[i].periodo;
        } else {
            timers[i].activo = 0;
        }
    }
    pthread_mutex_lock(&mu_estado);
    if (pidio_salir) mask |= PLAT_SALIR;
    pthread_mutex_unlock(&mu_estado);
    return mask;
}

void plat_vaciar(void) {}
void plat_sincronizar(void) {}
void plat_explicar_error(void) {}

/* ---------- superficies (stubs mínimos en paso 1; overlay real en paso 3) ---------- */

struct SupPlat {
    int id;
};

int plat_blur_compositor(void) { return 0; }
int plat_transparencia(void) { return 1; }
void plat_cursor_forma(int forma) { (void)forma; }
int plat_ctrl(void) { return 0; }

void sup_popup(Sup *s, const Monitor *m, int x, int y, int w, int h)
{
    (void)s; (void)m; (void)x; (void)y; (void)w; (void)h;
}
void sup_preparar(Sup *s, const Monitor *m) { (void)s; (void)m; }
void sup_ocultar(Sup *s) { (void)s; }
void sup_ventana(Sup *s, const char *titulo, int w, int h) { (void)s; (void)titulo; (void)w; (void)h; }
void sup_destruir(Sup *s) { (void)s; }
void sup_pintar(Sup *s) { (void)s; }
void sup_input(Sup *s, int recibe) { if (s) s->recibe = recibe; }

/* ---------- pantalla y disparador ---------- */

int plat_cursor(int *x, int *y)
{
    (void)x; (void)y;
    return -1;
}

int plat_monitor_en(int x, int y, Monitor *m)
{
    (void)x; (void)y;
    if (!m) return -1;
    pthread_mutex_lock(&mu_estado);
    memset(m, 0, sizeof *m);
    snprintf(m->nombre, sizeof m->nombre, "android");
    m->x = 0;
    m->y = 0;
    m->w = pant.w;
    m->h = pant.h;
    m->escala = pant.escala;
    m->transform = pant.rotacion;
    pthread_mutex_unlock(&mu_estado);
    return 0;
}

void plat_tecla_buscar(int cual) { (void)cual; }
int plat_shift_iniciar(int verbose) { (void)verbose; return 0; }
int plat_shift(void) { return 0; }

/* ---------- bandeja, procesos, selector, portapapeles, https ---------- */

int tray_iniciar(struct Fuente *f, void (*accion)(int)) { (void)f; (void)accion; return -1; }
void tray_pausado(int si) { (void)si; }
void tray_ayuda(const char *texto) { (void)texto; }
void tray_cerrar(void) {}
void tray_actualizacion(const char *etiqueta) { (void)etiqueta; }
void tray_aviso(const char *titulo, const char *texto) { (void)titulo; (void)texto; }

int plat_elegir_archivo(const char *t, const char *n, const char *p,
                        void (*listo)(const char *, const char *), char *err, size_t cap)
{
    (void)t; (void)n; (void)p; (void)listo;
    snprintf(err, cap, "no disponible");
    return -1;
}
void plat_elegir_cerrar(void) {}

int plat_proceso(const char *const argv[], void (*salida)(const char *, size_t), void (*fin)(int))
{
    (void)argv; (void)salida; (void)fin;
    return -1;
}
void plat_proceso_matar(void) {}
void plat_lanzar(const char *const argv[]) { (void)argv; }
void plat_abrir_url(const char *url) { (void)url; }

int plat_copiar(const char *texto) { (void)texto; return -1; }
size_t plat_pegar(char *buf, size_t cap) { (void)buf; (void)cap; return 0; }

int plat_https(const char *url, const char *archivo, void (*listo)(int, const char *, size_t))
{
    (void)url; (void)archivo; (void)listo;
    return -1;
}

/* ---------- fuentes del sistema ---------- */

int plat_fuente(const char *patron, char *ruta, size_t cap, int *indice)
{
    static const char *const c[] = {
        "/system/fonts/NotoSansCJK-Regular.ttc",
        "/system/fonts/NotoSansCJKjp-Regular.otf",
        "/system/fonts/NotoSerifCJK-Regular.ttc",
        "/system/fonts/DroidSansJapanese.ttf",
        "/system/fonts/MiLanProVF.ttf",
        "/system/fonts/Roboto-Regular.ttf",
        NULL,
    };
    struct stat st;
    if (patron && patron[0] == '/') {
        if (stat(patron, &st)) return -1;
        snprintf(ruta, cap, "%s", patron);
        *indice = 0;
        return 0;
    }
    for (int i = 0; c[i]; i++) {
        if (!stat(c[i], &st)) {
            snprintf(ruta, cap, "%s", c[i]);
            *indice = 0;
            return 0;
        }
    }
    return -1;
}

/* ---------- prueba autocontenida sobre una imagen (paso 1) ---------- */

static void mezclar_px(uint8_t *dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    int ia = 255 - a;
    dst[0] = (uint8_t)((r * a + dst[0] * ia) / 255);
    dst[1] = (uint8_t)((g * a + dst[1] * ia) / 255);
    dst[2] = (uint8_t)((b * a + dst[2] * ia) / 255);
    dst[3] = 255;
}

static void dibujar_caja(uint8_t *rgba, int w, int h, int x0, int y0, int x1, int y1,
                         uint8_t r, uint8_t g, uint8_t b, uint8_t a, int grosor)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (int y = y0; y < y1; y++) {
        for (int x = x0; x < x1; x++) {
            int borde = x < x0 + grosor || x >= x1 - grosor || y < y0 + grosor || y >= y1 - grosor;
            if (!borde) continue;
            mezclar_px(rgba + ((size_t)y * (size_t)w + (size_t)x) * 4, r, g, b, a);
        }
    }
}

static void dibujar_relleno(uint8_t *rgba, int w, int h, int x0, int y0, int x1, int y1,
                            uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            mezclar_px(rgba + ((size_t)y * (size_t)w + (size_t)x) * 4, r, g, b, a);
}

/* Dibuja una tarjeta de popup en un PBuffer EGL (usando el renderizador real de texto.c) y la
 * compone en la parte inferior de out_rgba. */
static void renderizar_tarjeta_egl(uint8_t *out_rgba, int out_w, int out_h,
                                   const char *titulo, const char *lectura, const char *glosa)
{
    if (egl_asegurar()) return;
    static Fuente *f_prueba;
    if (!f_prueba) f_prueba = fuente_abrir("Noto Sans CJK JP");
    if (!f_prueba) return;

    int tw = out_w - 24;
    if (tw < 200) tw = out_w;
    if (tw > 720) tw = 720;
    int th = 220;
    if (th > out_h / 2) th = out_h / 2;
    if (tw < 64 || th < 64) return;

    const EGLint pattr[] = {EGL_WIDTH, tw, EGL_HEIGHT, th, EGL_NONE};
    EGLSurface pb = eglCreatePbufferSurface(edpy, ecfg, pattr);
    if (pb == EGL_NO_SURFACE) return;
    if (!eglMakeCurrent(edpy, pb, pb, ectx)) {
        eglDestroySurface(edpy, pb);
        return;
    }

    Glifos gs = {0};
    float y = 16.f;
    float aw = 0;
    if (titulo && titulo[0]) {
        y += componer(f_prueba, &gs, titulo, (int)strlen(titulo), 34, 0xE3E3E8FFu, 18.f, y, (float)(tw - 36), 0, &aw);
    }
    if (lectura && lectura[0]) {
        y += 4.f;
        y += componer(f_prueba, &gs, lectura, (int)strlen(lectura), 22, 0x9BB7E8FFu, 18.f, y, (float)(tw - 36), 0, &aw);
    }
    if (glosa && glosa[0]) {
        y += 8.f;
        componer(f_prueba, &gs, glosa, (int)strlen(glosa), 20, 0xD0D0D8FFu, 18.f, y, (float)(tw - 36), 0, &aw);
    }

    dibujo_inicio(tw, th);
    dibujo_rect(0, 0, (float)tw, (float)th, 16.f, 0x1C1C25F0u);
    dibujo_marco(0, 0, (float)tw, (float)th, 16.f, 2.f, 0x8A8AB8FFu);
    dibujo_glifos(f_prueba, &gs, 0, gs.n);
    dibujo_fin();
    glFinish();

    uint8_t *buf = malloc((size_t)tw * (size_t)th * 4);
    if (buf) {
        glReadPixels(0, 0, tw, th, GL_RGBA, GL_UNSIGNED_BYTE, buf);
        int ox = (out_w - tw) / 2;
        int oy = out_h - th - 12;
        if (oy < 0) oy = 0;
        for (int fy = 0; fy < th && oy + fy < out_h; fy++) {
            /* OpenGL lee de abajo hacia arriba */
            const uint8_t *src = buf + (size_t)(th - 1 - fy) * (size_t)tw * 4;
            uint8_t *dst = out_rgba + ((size_t)(oy + fy) * (size_t)out_w + (size_t)ox) * 4;
            for (int fx = 0; fx < tw && ox + fx < out_w; fx++, src += 4, dst += 4) {
                /* src viene premultiplicado desde texto.c */
                int ia = 255 - src[3];
                dst[0] = (uint8_t)(src[0] + (dst[0] * ia) / 255);
                dst[1] = (uint8_t)(src[1] + (dst[1] * ia) / 255);
                dst[2] = (uint8_t)(src[2] + (dst[2] * ia) / 255);
                dst[3] = 255;
            }
        }
        free(buf);
    }
    free(gs.g);
    eglMakeCurrent(edpy, epbuf, epbuf, ectx);
    eglDestroySurface(edpy, pb);
}

int android_probar_imagen(const uint8_t *rgba, int w, int h, int px, int py,
                          uint8_t *out_rgba, int out_w, int out_h,
                          char *resumen, size_t cap)
{
    double t0 = plat_ms();
    if (!rgba || w <= 0 || h <= 0) {
        snprintf(resumen, cap, "imagen de prueba vacía");
        return -1;
    }

    /* Copiar imagen base al destino (mismo tamaño o recortado). */
    if (out_rgba && out_w > 0 && out_h > 0) {
        memset(out_rgba, 0x18, (size_t)out_w * (size_t)out_h * 4);
        int cw = w < out_w ? w : out_w;
        int ch = h < out_h ? h : out_h;
        for (int y = 0; y < ch; y++)
            memcpy(out_rgba + (size_t)y * (size_t)out_w * 4, rgba + (size_t)y * (size_t)w * 4, (size_t)cw * 4);
    }

    char r_det[PATH_MAX], r_rec[PATH_MAX], r_vrec[PATH_MAX], r_reglas[PATH_MAX];
    if (datos_ruta("modelos/meiki.text.detect.v0.1.960x544.onnx", r_det, sizeof r_det) ||
        datos_ruta("modelos/meiki.text.rec.v0.960x32.onnx", r_rec, sizeof r_rec)) {
        snprintf(resumen, cap,
                 "Faltan los modelos de meikiocr en %s/yomiocr/modelos/.\n"
                 "Ejecutá `make modelos` en PC antes de `make android-apk`, o copialos con adb.",
                 plat_dir_datos());
        return -1;
    }
    if (datos_hay("modelos/meiki.text.rec.v0.vertical.32x480.onnx", r_vrec, sizeof r_vrec))
        r_vrec[0] = 0;

    Imagen im = {.w = w, .h = h, .rgb = malloc((size_t)w * (size_t)h * 3)};
    if (!im.rgb) {
        snprintf(resumen, cap, "sin memoria para imagen RGB");
        return -1;
    }
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) {
        im.rgb[i * 3] = rgba[i * 4];
        im.rgb[i * 3 + 1] = rgba[i * 4 + 1];
        im.rgb[i * 3 + 2] = rgba[i * 4 + 2];
    }

    OcrOpciones op = {OCR_MEIKI, 4, NULL};
    Ocr *ocr = ocr_abrir(r_det, r_rec, r_vrec[0] ? r_vrec : NULL, &op);
    if (!ocr) {
        free(im.rgb);
        snprintf(resumen, cap, "error al cargar modelos ONNX");
        return -1;
    }
    double t_carga = plat_ms() - t0;

    Linea lineas[64];
    double td0 = plat_ms();
    int nlineas = ocr_detectar(ocr, &im, lineas, 64);
    double t_det = plat_ms() - td0;

    int sel_l = -1, sel_c = 0;
    for (int i = 0; i < nlineas; i++) {
        if (out_rgba)
            dibujar_caja(out_rgba, out_w, out_h, lineas[i].x0, lineas[i].y0, lineas[i].x1, lineas[i].y1,
                         0x4C, 0xAF, 0x50, 0xDD, 2);
        if (sel_l < 0 && px >= 0 && py >= 0 &&
            px >= lineas[i].x0 - 8 && px <= lineas[i].x1 + 8 &&
            py >= lineas[i].y0 - 8 && py <= lineas[i].y1 + 8)
            sel_l = i;
    }
    if (sel_l < 0 && nlineas > 0) sel_l = 0;

    char texto[OCR_MAX_CARS * 8 + 1] = "";
    int offs[OCR_MAX_CARS + 1] = {0};
    double t_rec = 0;
    if (sel_l >= 0) {
        double tr0 = plat_ms();
        ocr_reconocer(ocr, &im, &lineas[sel_l]);
        t_rec = plat_ms() - tr0;
        Linea *l = &lineas[sel_l];
        int k = 0;
        for (int j = 0; j < l->ncar; j++) {
            offs[j] = k;
            k += utf8_enc(l->car[j].cp, texto + k);
            if (px >= 0 && !l->vertical && px >= l->car[j].x0 && px <= l->car[j].x1) sel_c = j;
            if (py >= 0 && l->vertical && py >= l->car[j].y0 && py <= l->car[j].y1) sel_c = j;
        }
        offs[l->ncar] = k;
        texto[k] = 0;
    }

    /* Diccionario + deconjugador */
    Dic dics[MAX_DICS];
    int ndics = 0;
    DicInfo dinfo[MAX_DICS];
    int ninfo = dics_leer(dinfo, MAX_DICS);
    for (int i = 0; i < ninfo && ndics < MAX_DICS; i++) {
        if (dinfo[i].activo && !dic_abrir(&dics[ndics], dinfo[i].ruta)) {
            if (dics[ndics].frecuencias) {
                dic_cerrar(&dics[ndics]);
                continue;
            }
            ndics++;
        }
    }
    Deconj *dc = NULL;
    if (!datos_ruta("deconjugator.json", r_reglas, sizeof r_reglas))
        dc = deconj_cargar(r_reglas);

    Resultado res[32];
    int nres = 0;
    char termino[256] = "", lectura[256] = "", glosa[512] = "";
    if (sel_l >= 0 && ndics > 0 && dc && texto[offs[sel_c]]) {
        nres = buscar(dics, ndics, dc, texto + offs[sel_c], res, 32);
        if (nres > 0) {
            Entrada en = dic_entrada(&dics[res[0].dic], res[0].entrada);
            snprintf(termino, sizeof termino, "%s", en.termino);
            snprintf(lectura, sizeof lectura, "%s", en.lectura);
            /* Primeras 2 líneas de la glosa */
            size_t g = 0;
            int saltos = 0;
            for (const char *p = en.glosa; *p && g + 1 < sizeof glosa; p++) {
                if (*p == '\x01') break;
                if (*p == '\n') {
                    if (++saltos >= 2) break;
                    glosa[g++] = ' ';
                } else {
                    glosa[g++] = *p;
                }
            }
            glosa[g] = 0;

            /* Resaltar palabra encontrada */
            Linea *l = &lineas[sel_l];
            int fin_b = offs[sel_c] + res[0].largo;
            int jc = sel_c;
            while (jc + 1 < l->ncar && offs[jc + 1] < fin_b) jc++;
            if (out_rgba && sel_c < l->ncar && jc < l->ncar) {
                dibujar_relleno(out_rgba, out_w, out_h,
                                l->car[sel_c].x0 - 2, l->y0 - 2,
                                l->car[jc].x1 + 2, l->y1 + 2,
                                0x8A, 0x8A, 0xB8, 0x70);
            }
        }
    }

    if (out_rgba) {
        if (nres > 0)
            renderizar_tarjeta_egl(out_rgba, out_w, out_h, termino, lectura, glosa);
        else if (sel_l >= 0)
            renderizar_tarjeta_egl(out_rgba, out_w, out_h, texto,
                                   ndics ? "(sin coincidencia en diccionario)" : "(sin diccionario .ydx)",
                                   "Copiá jitendex.ydx a files/yomiocr/");
    }

    snprintf(resumen, cap,
             "yomiocr %s | carga %.0f ms | det %.0f ms (%d líneas) | rec %.0f ms\n"
             "OCR: %s\n"
             "Diccionarios activos: %d | Resultados: %d\n"
             "%s%s%s%s%s",
             YOMI_VERSION, t_carga, t_det, nlineas, t_rec,
             texto[0] ? texto : "(nada detectado)",
             ndics, nres,
             termino[0] ? termino : "",
             lectura[0] ? " 【" : "", lectura, lectura[0] ? "】\n" : "",
             glosa);

    for (int i = 0; i < ndics; i++) dic_cerrar(&dics[i]);
    deconj_liberar(dc);
    ocr_cerrar(ocr);
    free(im.rgb);
    return 0;
}

int android_probar_captura(int px, int py, char *resumen, size_t cap)
{
    double t0 = plat_ms();
    Monitor m;
    if (plat_monitor_en(0, 0, &m)) {
        snprintf(resumen, cap, "sin métricas de pantalla");
        return -1;
    }
    Imagen im = {0};
    if (capturar(&m, 0, 0, 0, 0, &im) || !im.rgb) {
        snprintf(resumen, cap, "no se pudo capturar la pantalla (¿MediaProjection activa?)");
        return -1;
    }
    double t_cap = plat_ms() - t0;

    uint8_t *rgba = malloc((size_t)im.w * (size_t)im.h * 4);
    if (!rgba) {
        imagen_liberar(&im);
        snprintf(resumen, cap, "sin memoria para conversión RGBA");
        return -1;
    }
    for (size_t i = 0; i < (size_t)im.w * (size_t)im.h; i++) {
        rgba[i * 4] = im.rgb[i * 3];
        rgba[i * 4 + 1] = im.rgb[i * 3 + 1];
        rgba[i * 4 + 2] = im.rgb[i * 3 + 2];
        rgba[i * 4 + 3] = 255;
    }
    char det[1800];
    int r = android_probar_imagen(rgba, im.w, im.h, px, py, NULL, 0, 0, det, sizeof det);
    snprintf(resumen, cap, "Captura %dx%d en %.0f ms\n%s", im.w, im.h, t_cap, det);
    LOGI("%s", resumen);
    free(rgba);
    imagen_liberar(&im);
    return r;
}
