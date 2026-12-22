// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * FuenteJuego: ccrt (reimplementación del motor de CROSS†CHANNEL, https://github.com/Fran-co-F/ccrt).
 * Protocolo: ws://127.0.0.1:6677/ccrt, JSON (docs/protocolo.md de ccrt). Pide la última línea, su voz
 * (WAV) y una captura limpia (PNG 1280×720); ccrt escribe los archivos y contesta la ruta.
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

static int pedir_ccrt(JuegoDatos *d, int audio, int imagen, int tope_ms, char *err, size_t cap)
{
    static Ws w; /* el búfer es grande: no en la pila */
    if (ws_abrir(&w, "127.0.0.1", PUERTO, "/ccrt", tope_ms)) { /* ccrt contesta en el cuadro siguiente */
        snprintf(err, cap, "ccrt no está abierto");
        return -1;
    }
    int r = -1;
    json_object *l = pedir(&w, "{\"pedir\":\"linea\"}", "linea", err, cap);
    if (!l) {
        if (!strcmp(err, "ccrt no pudo: linea")) r = 0; /* abierto, pero todavía no mostró ninguna (título, menú) */
        goto fin;
    }
    copiar(d->texto, sizeof d->texto, l, "texto");
    copiar(d->hablante, sizeof d->hablante, l, "hablante");
    json_object *v;
    int voz = json_object_object_get_ex(l, "voz", &v) ? json_object_get_int(v) : -1;
    json_object_put(l);
    r = 0; /* con la línea ya alcanza; voz e imagen son extras */
    if (audio && voz >= 0) {
        char p[64];
        snprintf(p, sizeof p, "{\"pedir\":\"voz\",\"id\":%d}", voz);
        json_object *o = pedir(&w, p, "voz", err, cap);
        if (o) {
            copiar(d->audio, sizeof d->audio, o, "ruta");
            json_object_put(o);
        }
    }
    if (imagen) {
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
