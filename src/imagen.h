// SPDX-License-Identifier: GPL-3.0-or-later
/* Imagen RGB de 8 bits, filas contiguas (sin relleno). */
#ifndef IMAGEN_H
#define IMAGEN_H
#include <stdint.h>

typedef struct {
    int w, h;
    uint8_t *rgb; /* w*h*3 bytes */
} Imagen;

int imagen_leer_ppm(const char *ruta, Imagen *im); /* para pruebas */
void imagen_liberar(Imagen *im);

/* PNG o JPEG (por el contenido, no la extensión) a RGBA de 8 bits sin premultiplicar, w*h*4 bytes.
 * Devuelve NULL si no se puede leer o es más grande que max_lado de lado. Liberar con free(). */
uint8_t *imagen_rgba_leer(const char *ruta, int max_lado, int *w, int *h);
#endif
