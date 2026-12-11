// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagen.h"

#include <stddef.h>
#include <stdio.h> /* antes de jpeglib.h, que los usa sin incluirlos */

#include <jpeglib.h>
#include <png.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>

int imagen_leer_ppm(const char *ruta, Imagen *im)
{
    FILE *f = fopen(ruta, "rb");
    int max;
    if (!f || fscanf(f, "P6 %d %d %d", &im->w, &im->h, &max) != 3 || max != 255) {
        if (f) fclose(f);
        return -1;
    }
    fgetc(f); /* el blanco que separa la cabecera de los datos */
    size_t n = (size_t)im->w * (size_t)im->h * 3;
    im->rgb = malloc(n);
    int ok = fread(im->rgb, 1, n, f) == n;
    fclose(f);
    return ok ? 0 : -1;
}

void imagen_liberar(Imagen *im)
{
    free(im->rgb);
    im->rgb = NULL;
}

/* libjpeg avisa los errores con longjmp (si no, termina el programa). */
typedef struct {
    struct jpeg_error_mgr pub;
    jmp_buf salto;
} ErrorJpeg;
static void jpeg_fallo(j_common_ptr c) { longjmp(((ErrorJpeg *)c->err)->salto, 1); }

static uint8_t *leer_jpeg(FILE *f, int max_lado, int *w, int *h)
{
    struct jpeg_decompress_struct c;
    ErrorJpeg e;
    uint8_t *volatile rgba = NULL;
    uint8_t *volatile fila = NULL;
    c.err = jpeg_std_error(&e.pub);
    e.pub.error_exit = jpeg_fallo;
    if (setjmp(e.salto)) {
        jpeg_destroy_decompress(&c);
        free(fila);
        free(rgba);
        return NULL;
    }
    jpeg_create_decompress(&c);
    jpeg_stdio_src(&c, f);
    jpeg_read_header(&c, TRUE);
    c.out_color_space = JCS_RGB;
    jpeg_start_decompress(&c);
    int ancho = (int)c.output_width, alto = (int)c.output_height;
    if (ancho <= 0 || alto <= 0 || ancho > max_lado || alto > max_lado || c.output_components != 3) {
        jpeg_destroy_decompress(&c);
        return NULL;
    }
    rgba = malloc((size_t)ancho * (size_t)alto * 4);
    fila = malloc((size_t)ancho * 3);
    if (!rgba || !fila) {
        free(fila);
        jpeg_destroy_decompress(&c);
        free(rgba);
        return NULL;
    }
    while (c.output_scanline < c.output_height) {
        int y = (int)c.output_scanline;
        JSAMPROW r = fila;
        jpeg_read_scanlines(&c, &r, 1);
        for (int x = 0; x < ancho; x++) {
            uint8_t *o = rgba + ((size_t)y * (size_t)ancho + (size_t)x) * 4;
            memcpy(o, fila + x * 3, 3);
            o[3] = 255;
        }
    }
    free(fila);
    jpeg_finish_decompress(&c);
    jpeg_destroy_decompress(&c);
    *w = ancho;
    *h = alto;
    return rgba;
}

uint8_t *imagen_rgba_leer(const char *ruta, int max_lado, int *w, int *h)
{
    FILE *f = fopen(ruta, "rb");
    if (!f) return NULL;
    uint8_t magia[8] = {0};
    size_t n = fread(magia, 1, sizeof magia, f);
    rewind(f);
    uint8_t *r = NULL;
    if (n >= 3 && magia[0] == 0xFF && magia[1] == 0xD8 && magia[2] == 0xFF) {
        r = leer_jpeg(f, max_lado, w, h);
    } else if (n == 8 && !png_sig_cmp(magia, 0, 8)) {
        /* la API simplificada de libpng 1.6: cualquier PNG (paleta, gris, 16 bits...) a RGBA */
        png_image im;
        memset(&im, 0, sizeof im);
        im.version = PNG_IMAGE_VERSION;
        if (png_image_begin_read_from_stdio(&im, f)) {
            im.format = PNG_FORMAT_RGBA;
            if (im.width && im.height && (int)im.width <= max_lado && (int)im.height <= max_lado &&
                (r = malloc(PNG_IMAGE_SIZE(im)))) {
                if (png_image_finish_read(&im, NULL, r, 0, NULL)) {
                    *w = (int)im.width;
                    *h = (int)im.height;
                } else {
                    free(r);
                    r = NULL;
                }
            }
            png_image_free(&im);
        }
    }
    fclose(f);
    return r;
}
