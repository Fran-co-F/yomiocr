// SPDX-License-Identifier: GPL-3.0-or-later
/* Deconjugador por reglas (formato deconjugator.json de meikipop/Nazeka). */
#ifndef DECONJ_H
#define DECONJ_H

#define DC_MAX_TAGS 6
#define DC_TEXTO 96

typedef struct {
    char texto[DC_TEXTO];
    char tags[DC_MAX_TAGS][24];
    int ntags;
    char proceso[192]; /* pasos aplicados, ej. "past ‹ negative" */
} Forma;

typedef struct Deconj Deconj;

Deconj *deconj_cargar(const char *ruta_json);
void deconj_liberar(Deconj *dc);
/* Todas las formas base posibles de texto (incluye el texto tal cual). Devuelve cuántas escribió. */
int deconjugar(const Deconj *dc, const char *texto, Forma *out, int max);
#endif
