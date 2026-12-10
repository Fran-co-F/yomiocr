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
#endif
