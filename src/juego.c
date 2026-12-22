// SPDX-License-Identifier: GPL-3.0-or-later
#include "juego.h"

#include "ajustes.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Los módulos (uno por motor). Para sumar uno: declararlo acá y agregarlo a la lista. */
extern const FuenteJuego juego_ccrt;

static const FuenteJuego *const fuentes[] = {
    &juego_ccrt,
    NULL,
};

const FuenteJuego *juego_pedir(JuegoDatos *d, const JuegoPedido *q)
{
    char abierto[32] = "";
    memset(d, 0, sizeof *d);
    if (!strcmp(aj.fuente, "no")) return NULL;
    for (int i = 0; fuentes[i]; i++) {
        const FuenteJuego *f = fuentes[i];
        if (strcmp(aj.fuente, "auto") && strcmp(aj.fuente, f->id)) continue;
        memset(d, 0, sizeof *d);
        char err[256] = "";
        int r = f->pedir(d, q, err, sizeof err);
        if (!r && d->texto[0]) return f;
        if (r == -2 && !abierto[0]) snprintf(abierto, sizeof abierto, "%s", f->id);
        if (err[0] && (strcmp(aj.fuente, "auto") || getenv("YOMI_DEBUG_JUEGO"))) fprintf(stderr, "fuente %s: %s\n", f->id, err);
    }
    memset(d, 0, sizeof *d);
    snprintf(d->abierto, sizeof d->abierto, "%s", abierto);
    return NULL;
}

int juego_estado(char *msg, size_t cap)
{
    static JuegoDatos d;
    size_t k = 0;
    int abiertos = 0;
    msg[0] = 0;
    for (int i = 0; fuentes[i] && k < cap; i++) {
        const FuenteJuego *f = fuentes[i];
        char err[256] = "";
        memset(&d, 0, sizeof d);
        JuegoPedido q = {.tope_ms = 500};
        int ok = !f->pedir(&d, &q, err, sizeof err);
        abiertos += ok;
        int w = snprintf(msg + k, cap - k, "%s%s: %s", k ? " · " : "", f->id,
                         ok ? (d.texto[0] ? "abierto, con una línea" : "abierto, sin línea todavía") : "cerrado");
        if (w > 0) k += (size_t)w;
    }
    return abiertos;
}
