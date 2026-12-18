// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Android, etapa 1: el núcleo portable corriendo desde adb shell (yomiocr -t img.ppm:x,y), sin
 * ventanas. Las superficies, la captura y el overlay vienen en la etapa 2 (ver src/plat.h).
 * Los archivos, la red y el portapapeles salen de src/linux/archivos.c (POSIX puro).
 */
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

#include "plat.h"

double plat_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

int plat_iniciar(const PlatEntrada *e) { (void)e; return 0; } /* sin pantalla: solo -t */
int plat_esperar(int max_ms) { (void)max_ms; return PLAT_SALIR; }
void plat_sincronizar(void) {}
void plat_explicar_error(void) {}
int plat_ctrl(void) { return 0; }
void plat_tecla_buscar(int cual) { (void)cual; }
int plat_shift_iniciar(int verbose) { (void)verbose; return -1; }
void sup_ventana(Sup *s, const char *t, int w, int h) { (void)s; (void)t; (void)w; (void)h; }
void sup_pintar(Sup *s) { (void)s; }

int tray_iniciar(struct Fuente *f, void (*accion)(int)) { (void)f; (void)accion; return -1; }
void tray_actualizacion(const char *e) { (void)e; }
void tray_aviso(const char *t, const char *x) { (void)t; (void)x; }
void tray_ayuda(const char *t) { (void)t; }

int plat_elegir_archivo(const char *t, const char *n, const char *p,
                        void (*listo)(const char *, const char *), char *err, size_t cap)
{
    (void)t; (void)n; (void)p; (void)listo;
    snprintf(err, cap, "no disponible");
    return -1;
}
void plat_elegir_cerrar(void) {}
void plat_proceso_matar(void) {}
void plat_abrir_url(const char *url) { (void)url; }
int plat_https(const char *url, const char *archivo, void (*listo)(int, const char *, size_t))
{
    (void)url; (void)archivo; (void)listo;
    return -1;
}

/* Fuentes: las del sistema (Noto CJK viene en todos los Android). */
int plat_fuente(const char *patron, char *ruta, size_t cap, int *indice)
{
    static const char *const c[] = {
        "/system/fonts/NotoSansCJK-Regular.ttc", "/system/fonts/NotoSansCJKjp-Regular.otf",
        "/system/fonts/NotoSerifCJK-Regular.ttc", "/system/fonts/DroidSansJapanese.ttf",
        "/system/fonts/MiLanProVF.ttf", "/system/fonts/Roboto-Regular.ttf", NULL};
    struct stat st;
    if (patron && patron[0] == '/') {
        if (stat(patron, &st)) return -1;
        snprintf(ruta, cap, "%s", patron);
        *indice = 0;
        return 0;
    }
    for (int i = 0; c[i]; i++)
        if (!stat(c[i], &st)) {
            snprintf(ruta, cap, "%s", c[i]);
            *indice = 0; /* en los .ttc de Noto CJK el 0 es JP */
            return 0;
        }
    return -1;
}

/* El resto de plat.h: sin pantalla todavía. */
void plat_timer(int id, int primera_ms, int periodo_ms) { (void)id; (void)primera_ms; (void)periodo_ms; }
void plat_vaciar(void) {}
int plat_shift(void) { return 0; }
int plat_transparencia(void) { return 1; }
void plat_cursor_forma(int f) { (void)f; }
int plat_cursor(int *x, int *y) { (void)x; (void)y; return -1; }
int plat_monitor_en(int x, int y, Monitor *m) { (void)x; (void)y; (void)m; return -1; }
int capturar(const Monitor *m, int x, int y, int w, int h, Imagen *im) { (void)m; (void)x; (void)y; (void)w; (void)h; (void)im; return -1; }
int capturar_diferida(const Monitor *m, int x, int y, int w, int h, Imagen *z) { (void)m; (void)x; (void)y; (void)w; (void)h; (void)z; return -1; }
void capturar_liberar(void) {}
void sup_popup(Sup *s, const Monitor *m, int x, int y, int w, int h) { (void)s; (void)m; (void)x; (void)y; (void)w; (void)h; }
void sup_preparar(Sup *s, const Monitor *m) { (void)s; (void)m; }
void sup_ocultar(Sup *s) { (void)s; }
void sup_destruir(Sup *s) { (void)s; }
void sup_input(Sup *s, int r) { (void)s; (void)r; }
void tray_cerrar(void) {}
void tray_pausado(int si) { (void)si; }
int plat_proceso(const char *const argv[], void (*salida)(const char *, size_t), void (*fin)(int))
{
    (void)argv; (void)salida; (void)fin;
    return -1;
}
void plat_lanzar(const char *const argv[]) { (void)argv; }
size_t plat_pegar(char *buf, size_t cap) { (void)buf; (void)cap; return 0; }
int capturar_entera(Imagen *im) { (void)im; return -1; }
int plat_blur_compositor(void) { return 0; }
int plat_copiar(const char *t) { (void)t; return -1; }
