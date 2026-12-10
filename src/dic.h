// SPDX-License-Identifier: GPL-3.0-or-later
/* Índice de diccionario .ydx (generado por tools/importar.py), mapeado en memoria. */
#ifndef DIC_H
#define DIC_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *termino, *lectura, *reglas, *glosa;
    int32_t puntaje;
    uint32_t dic;
} Entrada;

typedef struct {
    const uint8_t *base;
    size_t tam;
    uint32_t nclaves, nentradas;
    const uint32_t *claves;  /* nclaves × {str, ref_inicio, ref_cant} */
    const uint32_t *refs;
    const uint32_t *entradas; /* nentradas × 6 */
    const char *strings;
    int frecuencias; /* "YDF1": cada entrada es una frecuencia (glosa = texto, puntaje = valor) */
} Dic;

int dic_abrir(Dic *d, const char *ruta);
void dic_cerrar(Dic *d);
/* Devuelve la cantidad de entradas para la clave exacta y deja en *refs sus índices. */
uint32_t dic_buscar(const Dic *d, const char *clave, const uint32_t **refs);
Entrada dic_entrada(const Dic *d, uint32_t i);
#endif
