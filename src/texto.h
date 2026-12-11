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

/* Como componer, pero cada U+FFFC del texto es un objeto (una imagen en la línea) de obj_ancho[k]
 * píxeles de ancho, en orden. Su glifo sale con gid = GLIFO_OBJETO | k, x = borde izquierdo y y = la
 * línea base; dibujo_glifos lo saltea y el llamador dibuja ahí lo que corresponda. */
#define GLIFO_OBJETO 0x80000000u
float componer_obj(Fuente *f, Glifos *gs, const char *s, int len, int px, uint32_t color, float x, float y_arriba,
                   float max_ancho, int cluster_base, float *ancho, const float *obj_ancho, int nobj);

void dibujo_inicio(int ancho, int alto);
void dibujo_rect(float x, float y, float w, float h, float radio, uint32_t color);
/* Solo el contorno (de `grosor` píxeles hacia adentro): lo de adentro queda sin pintar. */
void dibujo_marco(float x, float y, float w, float h, float radio, float grosor, uint32_t color);
void dibujo_glifos(Fuente *f, const Glifos *gs, int desde, int hasta);
void dibujo_fin(void);
/* Desde acá se dibuja solo dentro de (x, y, w, h), en píxeles del buffer; w <= 0 lo saca. */
void dibujo_recorte(float x, float y, float w, float h);

/* Imágenes: textura desde RGBA de 8 bits sin premultiplicar (con el contexto GL activo), y dibujarla
 * en (x, y, w, h) en píxeles del buffer. */
unsigned dibujo_textura_crear(const uint8_t *rgba, int w, int h);
void dibujo_textura_borrar(unsigned tex);
void dibujo_textura(unsigned tex, float x, float y, float w, float h);
/* La textura opaca (sin mirar su alfa), recortada a un rectángulo de esquinas redondeadas. */
void dibujo_textura_redondeada(unsigned tex, float x, float y, float w, float h, float radio);
#endif
