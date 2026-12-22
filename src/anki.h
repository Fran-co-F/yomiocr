// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * AnkiConnect (https://foosoft.net/projects/anki-connect/) con un cliente HTTP mínimo hecho a mano.
 * La configuración (mazo, tipo de nota, campos...) sale de ajustes.c.
 */
#ifndef ANKI_H
#define ANKI_H
#include <stddef.h>

#include "imagen.h"

typedef struct {
    const char *termino, *lectura;
    const char *significado_html; /* las definiciones de cada diccionario, en HTML */
    const char *oracion_html;     /* con la palabra en <b> */
    const Imagen *captura;        /* pantalla completa (o NULL) */
    const Imagen *parrafo;        /* recorte de la línea (o NULL) */
    const char *audio;            /* archivo con la voz de la línea (o NULL), va a aj.c_audio */
} NotaAnki;

/* 1 si ya hay una nota cuyo campo de palabra es el término o su lectura (hiragana o katakana, sin
 * importar espacios/HTML/furigana alrededor), 0 si no, -1 si error. lectura puede ser NULL. */
int anki_existe(const char *termino, const char *lectura, char *err, size_t cap_err);
/* Lo mismo para n palabras de una vez (2 pedidos a Anki en total): existe[i] = 1/0. -1 si error. */
int anki_existen(const char *const *terminos, const char *const *lecturas, int n, int *existe, char *err, size_t cap_err); /* -1: el motivo queda en err */
/* Sube un archivo (las imágenes de los diccionarios) a la carpeta de medios de Anki con ese nombre;
 * si ya hay uno con el mismo nombre, Anki lo reemplaza. 0 o -1 con el motivo en err. */
int anki_subir_archivo(const char *ruta, const char *nombre, char *err, size_t cap_err);
/* Agrega la nota. Devuelve el id (>0) o -1 dejando el motivo en err. */
long long anki_agregar(const NotaAnki *n, char *err, size_t cap_err);
/* Abre el navegador de Anki en las notas de ese término (lo que hace "✓ Anki" en meikipop). */
int anki_ver(const char *termino, const char *lectura, char *err, size_t cap_err);
/* Prueba la conexión y que el tipo de nota tenga los campos configurados; deja el resultado en msg. */
int anki_probar(char *msg, size_t cap);
/* deckNames, modelNames o modelFieldNames (con modelo): hasta max nombres en out. -1 si error. */
int anki_listar(const char *accion, const char *modelo, char (*out)[128], int max, char *err, size_t cap);
/* Normaliza un término/campo para comparar repetidas (sin HTML, furigana, espacios; en hiragana). */
void anki_normalizar(const char *s, char *o, size_t cap);
#endif
