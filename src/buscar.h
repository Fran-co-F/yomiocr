// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef BUSCAR_H
#define BUSCAR_H
#include "deconj.h"
#include "dic.h"

typedef struct {
    uint32_t entrada;
    int largo;          /* bytes del texto original que cubre la coincidencia */
    int32_t puntaje;
    char proceso[192];  /* deconjugación aplicada ("" si coincidió tal cual) */
} Resultado;

/* Busca desde el comienzo de texto la coincidencia más larga, como Yomitan. */
int buscar(const Dic *d, const Deconj *dc, const char *texto, Resultado *out, int max);
#endif
