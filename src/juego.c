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

const FuenteJuego *juego_pedir(JuegoDatos *d, int audio, int imagen)
{
    if (!strcmp(aj.fuente, "no")) return NULL;
    for (int i = 0; fuentes[i]; i++) {
        const FuenteJuego *f = fuentes[i];
        if (strcmp(aj.fuente, "auto") && strcmp(aj.fuente, f->id)) continue;
        memset(d, 0, sizeof *d);
        char err[256] = "";
        if (!f->pedir(d, audio, imagen, err, sizeof err) && d->texto[0]) return f;
        if (err[0] && (strcmp(aj.fuente, "auto") || getenv("YOMI_DEBUG_JUEGO"))) fprintf(stderr, "fuente %s: %s\n", f->id, err);
    }
    return NULL;
}
