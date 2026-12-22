// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Fuentes de juego: módulos que le piden a un juego (o a su motor reimplementado) la línea que está
 * mostrando, con su voz y una captura limpia, para la nota de Anki. Así la oración sale exacta, sin
 * OCR, y la tarjeta lleva el audio original.
 *
 * Todo es por pedido y sincrónico (se llama al apretar el botón de Anki): conectar, pedir, cerrar.
 * Un juego que no está corriendo responde en milisegundos que no.
 *
 * Para agregar un motor: un archivo src/juego_<motor>.c que defina un `FuenteJuego` con su `pedir`,
 * sumarlo a la lista de juego.c y a OBJS en el Makefile. Ver docs/fuentes.md.
 */
#ifndef JUEGO_H
#define JUEGO_H
#include <stddef.h>

typedef struct {
    char texto[4096];     /* la línea encontrada (o la de la pantalla), UTF-8, sin saltos de línea */
    char hablante[256];   /* "" si no hay */
    char audio[1024];     /* archivo local con la voz de la línea, "" si no hay o no se pidió */
    char imagen[1024];    /* archivo local (PNG/JPEG) con la pantalla del juego en esa línea, "" si no hay */
    int atras;            /* 0 = la línea en pantalla, n = n páginas atrás en el historial del juego */
    char abierto[32];     /* id de una fuente cuyo juego está abierto pero no tiene la palabra (juego_pedir) */
} JuegoDatos;

/* Lo que se le pide al juego. Con texto: la línea (en pantalla o en su historial) que contiene esa
 * palabra, eligiendo por el contexto que leyó el OCR. Sin texto (NULL): la línea en pantalla. */
typedef struct {
    const char *antes, *texto, *despues;
    int audio, imagen;    /* además, los archivos de voz y de captura */
    int tope_ms;          /* para conectar y para cada respuesta */
} JuegoPedido;

typedef struct {
    const char *id;       /* para el ajuste «fuente» y los mensajes */
    const char *nombre;   /* para mostrar */
    /* Llena d según el pedido. 0 si encontró la línea; -1 si el juego no está corriendo o no contestó;
     * -2 si está abierto pero la palabra no está (err dice por qué). */
    int (*pedir)(JuegoDatos *d, const JuegoPedido *q, char *err, size_t cap);
} FuenteJuego;

/* Prueba las fuentes habilitadas (ajuste «fuente»: auto = todas en orden, no = ninguna, o el id de
 * una). Devuelve la que encontró la línea, o NULL (con d->abierto si alguna está abierta). */
const FuenteJuego *juego_pedir(JuegoDatos *d, const JuegoPedido *q);
/* Para la configuración: cada fuente y si su juego está abierto ahora ("ccrt: abierto"). Devuelve
 * cuántas respondieron. */
int juego_estado(char *msg, size_t cap);
#endif
