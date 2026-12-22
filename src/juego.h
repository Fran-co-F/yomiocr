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
    char texto[4096];     /* la línea en pantalla, UTF-8, sin saltos de línea */
    char hablante[256];   /* "" si no hay */
    char audio[1024];     /* archivo local con la voz de la línea, "" si no hay o no se pidió */
    char imagen[1024];    /* archivo local (PNG/JPEG) con la pantalla del juego, "" si no hay */
} JuegoDatos;

typedef struct {
    const char *id;       /* para el ajuste «fuente» y los mensajes */
    const char *nombre;   /* para mostrar */
    /* Llena d con la línea actual y, si se piden, los archivos de voz e imagen, esperando cada
     * respuesta hasta tope_ms. 0 si el juego respondió; -1 si no está corriendo o no contestó (err
     * dice por qué). */
    int (*pedir)(JuegoDatos *d, int audio, int imagen, int tope_ms, char *err, size_t cap);
} FuenteJuego;

/* Prueba las fuentes habilitadas (ajuste «fuente»: auto = todas en orden, no = ninguna, o el id de
 * una). Devuelve la que respondió, o NULL. */
const FuenteJuego *juego_pedir(JuegoDatos *d, int audio, int imagen, int tope_ms);
/* Para la configuración: cada fuente y si su juego está abierto ahora ("ccrt: abierto"). Devuelve
 * cuántas respondieron. */
int juego_estado(char *msg, size_t cap);
#endif
