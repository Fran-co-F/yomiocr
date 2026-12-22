// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * FuenteJuego: ccrt (reimplementación del motor de CROSS†CHANNEL, https://github.com/Fran-co-F/ccrt).
 * Protocolo: ws://127.0.0.1:6677/ccrt, JSON (docs/protocolo.md de ccrt). Le pasa la palabra con el
 * contexto del OCR («buscar», protocolo 2): ccrt la busca en la pantalla y en su historial y devuelve la
 * línea, su voz (WAV) y la captura de ese momento (PNG); ccrt escribe los archivos y contesta la ruta.
 * Con un ccrt de protocolo 1, pide la línea en pantalla y la compara acá.
 */
#include "juego.h"

#include "ws.h"

#include <json-c/json.h>
#include <stdio.h>
#include <string.h>

#define PUERTO 6677

/* Manda el pedido y espera la respuesta de ese tipo (o error). Lo que no es (líneas nuevas que llegan
 * en el medio, el saludo) se descarta. Devuelve el objeto (liberar con json_object_put) o NULL. */
static json_object *pedir(Ws *w, const char *pedido, const char *tipo, char *err, size_t cap)
{
    if (ws_enviar(w, pedido)) {
        snprintf(err, cap, "no pude mandar el pedido");
        return NULL;
    }
    static char msg[16384];
    for (int vueltas = 0; vueltas < 64; vueltas++) {
        long n = ws_recibir(w, msg, sizeof msg);
        if (n < 0) {
            snprintf(err, cap, n == -2 ? "ccrt no contestó a tiempo" : "ccrt cerró la conexión");
            return NULL;
        }
        json_object *o = json_tokener_parse(msg), *t;
        if (!o) continue;
        const char *s = json_object_object_get_ex(o, "tipo", &t) ? json_object_get_string(t) : "";
        if (!strcmp(s, tipo)) return o;
        if (!strcmp(s, "error")) {
            json_object *p;
            snprintf(err, cap, "ccrt no pudo: %s",
                     json_object_object_get_ex(o, "pedido", &p) ? json_object_get_string(p) : "?");
            json_object_put(o);
            return NULL;
        }
        json_object_put(o);
    }
    snprintf(err, cap, "ccrt no mandó la respuesta");
    return NULL;
}

static void copiar(char *d, size_t cap, json_object *o, const char *clave)
{
    json_object *v;
    snprintf(d, cap, "%s", json_object_object_get_ex(o, clave, &v) ? json_object_get_string(v) : "");
}

/* Protocolo 2: «buscar» la palabra con su contexto en la pantalla y el historial de ccrt. */
static int buscar(Ws *w, JuegoDatos *d, const JuegoPedido *q, char *err, size_t cap)
{
    json_object *p = json_object_new_object();
    json_object_object_add(p, "pedir", json_object_new_string("buscar"));
    json_object_object_add(p, "antes", json_object_new_string(q->antes ? q->antes : ""));
    json_object_object_add(p, "texto", json_object_new_string(q->texto));
    json_object_object_add(p, "despues", json_object_new_string(q->despues ? q->despues : ""));
    if (q->audio || q->imagen) json_object_object_add(p, "archivos", json_object_new_int(1));
    json_object *o = pedir(w, json_object_to_json_string_ext(p, JSON_C_TO_STRING_PLAIN), "encontrada", err, cap);
    json_object_put(p);
    if (!o) return !strcmp(err, "ccrt no pudo: buscar") ? -2 : !strcmp(err, "ccrt no pudo: desconocido") ? -3 : -1;
    copiar(d->texto, sizeof d->texto, o, "texto");
    if (q->audio) copiar(d->audio, sizeof d->audio, o, "ruta_voz");
    if (q->imagen) copiar(d->imagen, sizeof d->imagen, o, "ruta_captura");
    json_object *v;
    d->atras = json_object_object_get_ex(o, "atras", &v) ? json_object_get_int(v) : 0;
    json_object_put(o);
    return 0;
}

static int pedir_ccrt(JuegoDatos *d, const JuegoPedido *q, char *err, size_t cap)
{
    static Ws w; /* el búfer es grande: no en la pila */
    if (ws_abrir(&w, "127.0.0.1", PUERTO, "/ccrt", q->tope_ms)) { /* ccrt contesta en el cuadro siguiente */
        snprintf(err, cap, "ccrt no está abierto");
        return -1;
    }
    int r = -1;
    if (q->texto && q->texto[0]) {
        r = buscar(&w, d, q, err, cap);
        if (r != -3) goto fin;
        r = -1; /* ccrt con el protocolo 1 (sin «buscar»): la línea en pantalla, como antes */
    }
    json_object *l = pedir(&w, "{\"pedir\":\"linea\"}", "linea", err, cap);
    if (!l) {
        if (!strcmp(err, "ccrt no pudo: linea")) r = q->texto ? -2 : 0; /* abierto, pero todavía sin líneas */
        goto fin;
    }
    copiar(d->texto, sizeof d->texto, l, "texto");
    copiar(d->hablante, sizeof d->hablante, l, "hablante");
    json_object *v;
    int voz = json_object_object_get_ex(l, "voz", &v) ? json_object_get_int(v) : -1;
    json_object_put(l);
    if (q->texto && q->texto[0] && !strstr(d->texto, q->texto)) {
        snprintf(err, cap, "la palabra no está en la línea de ccrt");
        d->texto[0] = 0;
        r = -2;
        goto fin;
    }
    r = 0; /* con la línea ya alcanza; voz e imagen son extras */
    if (q->audio && voz >= 0) {
        char p[64];
        snprintf(p, sizeof p, "{\"pedir\":\"voz\",\"id\":%d}", voz);
        json_object *o = pedir(&w, p, "voz", err, cap);
        if (o) {
            copiar(d->audio, sizeof d->audio, o, "ruta");
            json_object_put(o);
        }
    }
    if (q->imagen) {
        json_object *o = pedir(&w, "{\"pedir\":\"captura\"}", "captura", err, cap);
        if (o) {
            copiar(d->imagen, sizeof d->imagen, o, "ruta");
            json_object_put(o);
        }
    }
fin:
    ws_cerrar(&w);
    return r;
}

const FuenteJuego juego_ccrt = {"ccrt", "ccrt (CROSS†CHANNEL)", pedir_ccrt};
