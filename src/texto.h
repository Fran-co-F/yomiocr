// SPDX-License-Identifier: GPL-3.0-or-later
/* Texto y dibujo en GLES2: HarfBuzz para dar forma, FreeType para rasterizar a un atlas. */
#ifndef TEXTO_H
#define TEXTO_H
#include <stdint.h>

typedef struct Fuente Fuente;

typedef struct {
    uint32_t gid;
    float x, y;     /* origen del glifo sobre la línea base, en píxeles del buffer */
    float avance;
    int px;
    uint32_t color; /* 0xRRGGBBAA */
    int cluster;    /* offset en bytes dentro del texto original (+ base) */
} Glifo;

typedef struct {
    Glifo *g;
    int n, cap;
} Glifos;

Fuente *fuente_abrir(const char *patron_fontconfig);

/* Ícono lado × lado: el carácter cp en blanco sobre un cuadrado redondeado de color fondo
 * (0xRRGGBBAA). Sale en ARGB32 big-endian (lo que pide StatusNotifierItem), lado*lado*4 bytes. */
void fuente_icono(Fuente *f, uint32_t cp, int lado, uint32_t fondo, uint8_t *argb);

/* Compone un párrafo (sin '\n') arrancando en (x, y_arriba), cortando líneas en max_ancho
 * (0 = sin corte). Agrega los glifos a gs. Devuelve el alto usado y deja en *ancho el ancho
 * de la línea más larga. cluster_base se suma a los offsets para poder mapear al texto fuente. */
float componer(Fuente *f, Glifos *gs, const char *s, int len, int px, uint32_t color, float x, float y_arriba,
               float max_ancho, int cluster_base, float *ancho);
float alto_linea(int px);

void dibujo_inicio(int ancho, int alto);
void dibujo_rect(float x, float y, float w, float h, float radio, uint32_t color);
/* Solo el contorno (de `grosor` píxeles hacia adentro): lo de adentro queda sin pintar. */
void dibujo_marco(float x, float y, float w, float h, float radio, float grosor, uint32_t color);
void dibujo_glifos(Fuente *f, const Glifos *gs, int desde, int hasta);
void dibujo_fin(void);
#endif
