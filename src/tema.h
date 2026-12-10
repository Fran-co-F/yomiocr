// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Colores del popup y de la ventana de configuración. Salen de una paleta chica con roles al estilo
 * Material, los mismos que genera noctalia 5:
 *   aj.tema = "yomiocr" -> los colores de siempre
 *             "sistema" -> la paleta de noctalia: noctalia la escribe en ~/.config/yomiocr/noctalia.ini
 *                          con la plantilla de usuario ~/.config/noctalia/yomiocr.toml (make install);
 *                          se relee sola cuando cambia
 *             "propio"  -> fondo, texto y acento elegidos en la configuración
 */
#ifndef TEMA_H
#define TEMA_H
#include <stdint.h>

typedef struct {
    uint32_t fondo, borde, borde_fijo, separador;
    uint32_t titulo, lectura, proceso, glosa, nota;
    uint32_t boton, boton_encima, boton_ok, boton_ok_encima, boton_mal, boton_txt;
    uint32_t aviso, info;
    uint32_t campo; /* fondo de los campos de texto en la ventana */
} Tema;

extern Tema tema;

/* Recalcula el tema según los ajustes (y relee noctalia si su archivo cambió). 1 si cambió algo. */
int tema_cargar(void);
/* Si el tema es "sistema" y no se pudo leer la paleta: por qué (si no, ""). */
const char *tema_problema(void);
/* "#rrggbb" -> 0xRRGGBBff. -1 si no es un color. */
int tema_color(const char *s, uint32_t *c);
#endif
