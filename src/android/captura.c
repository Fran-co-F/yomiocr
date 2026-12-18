// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Captura de pantalla en Android: recibe un cuadro RGBA_8888 (con row stride) desde
 * MediaProjection/ImageReader vía JNI y recorta/convierte a RGB en memoria (como src/win/captura.c).
 */
#include "android_interno.h"
#include "plat.h"

#include <stdlib.h>
#include <string.h>

static AndroidCapturarFn fn_capturar;

/* Último cuadro crudo (RGBA con row stride) para captura diferida (imagen entera para Anki). */
static uint8_t *cruda_rgba;
static int cruda_w, cruda_h, cruda_stride;

void android_captura_registrar(AndroidCapturarFn fn) { fn_capturar = fn; }

static int rgba_a_rgb_zona(const uint8_t *rgba, int stride, int x, int y, int w, int h, Imagen *im)
{
    if (w <= 0 || h <= 0) return -1;
    if (!im->rgb || im->w != w || im->h != h) {
        uint8_t *b = malloc((size_t)w * (size_t)h * 3);
        if (!b) return -1;
        free(im->rgb);
        im->rgb = b;
        im->w = w;
        im->h = h;
    }
    for (int fy = 0; fy < h; fy++) {
        const uint8_t *o = rgba + (size_t)(y + fy) * (size_t)stride + (size_t)x * 4;
        uint8_t *dst = im->rgb + (size_t)fy * (size_t)w * 3;
        for (int fx = 0; fx < w; fx++, o += 4, dst += 3) {
            dst[0] = o[0];
            dst[1] = o[1];
            dst[2] = o[2];
        }
    }
    return 0;
}

static int pedir_cuadro(void)
{
    if (!fn_capturar) {
        android_captura_marcar_error(1);
        return -1;
    }
    uint8_t *rgba = NULL;
    int w = 0, h = 0, stride = 0;
    int r = fn_capturar(&rgba, &w, &h, &stride);
    android_jni_restaurar_captura();
    if (r || !rgba || w <= 0 || h <= 0 || stride < w * 4) {
        free(rgba);
        android_captura_marcar_error(1);
        return -1;
    }
    android_captura_marcar_error(0);
    free(cruda_rgba);
    cruda_rgba = rgba;
    cruda_w = w;
    cruda_h = h;
    cruda_stride = stride;
    return 0;
}

int capturar(const Monitor *m, int x, int y, int w, int h, Imagen *im)
{
    if (pedir_cuadro()) return -1;
    int px = (int)(x * m->escala + 0.5), py = (int)(y * m->escala + 0.5);
    int pw = (int)(w * m->escala + 0.5), ph = (int)(h * m->escala + 0.5);
    if (w <= 0) {
        px = py = 0;
        pw = cruda_w;
        ph = cruda_h;
    }
    if (px < 0) pw += px, px = 0;
    if (py < 0) ph += py, py = 0;
    if (px + pw > cruda_w) pw = cruda_w - px;
    if (py + ph > cruda_h) ph = cruda_h - py;
    return rgba_a_rgb_zona(cruda_rgba, cruda_stride, px, py, pw, ph, im);
}

int capturar_diferida(const Monitor *m, int x, int y, int w, int h, Imagen *zona)
{
    (void)m;
    if (pedir_cuadro()) return -1;
    if (x < 0) w += x, x = 0;
    if (y < 0) h += y, y = 0;
    if (x + w > cruda_w) w = cruda_w - x;
    if (y + h > cruda_h) h = cruda_h - y;
    return rgba_a_rgb_zona(cruda_rgba, cruda_stride, x, y, w, h, zona);
}

int capturar_entera(Imagen *im)
{
    if (!cruda_rgba || cruda_w <= 0 || cruda_h <= 0) return -1;
    return rgba_a_rgb_zona(cruda_rgba, cruda_stride, 0, 0, cruda_w, cruda_h, im);
}

void capturar_liberar(void)
{
    free(cruda_rgba);
    cruda_rgba = NULL;
    cruda_w = cruda_h = cruda_stride = 0;
}
