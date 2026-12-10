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
    const char *significado_html; /* <ol><li>...</li></ol> */
    const char *oracion_html;     /* con la palabra en <b> */
    const Imagen *captura;        /* pantalla completa (o NULL) */
    const Imagen *parrafo;        /* recorte de la línea (o NULL) */
} NotaAnki;

/* 1 si ya hay una nota con ese término (en el mazo, según anki_duplicate_scope), 0 si no, -1 si error. */
int anki_existe(const char *termino, char *err, size_t cap_err); /* -1: el motivo queda en err */
/* Agrega la nota. Devuelve el id (>0) o -1 dejando el motivo en err. */
long long anki_agregar(const NotaAnki *n, char *err, size_t cap_err);
/* Abre el navegador de Anki en las notas de ese término (lo que hace "✓ Anki" en meikipop). */
int anki_ver(const char *termino, char *err, size_t cap_err);
/* Prueba la conexión y que el tipo de nota tenga los campos configurados; deja el resultado en msg. */
int anki_probar(char *msg, size_t cap);
/* deckNames, modelNames o modelFieldNames (con modelo): hasta max nombres en out. -1 si error. */
int anki_listar(const char *accion, const char *modelo, char (*out)[128], int max, char *err, size_t cap);
#endif
