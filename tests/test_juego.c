// SPDX-License-Identifier: GPL-3.0-or-later
/* Prueba a mano de las fuentes de juego: pide línea, voz y captura a lo que esté abierto (ccrt) e
 * imprime solo largos y rutas, no el texto (puede ser un spoiler). make test-juego */
#include "ajustes.h"
#include "juego.h"

#include <stdio.h>
#include <string.h>

Ajustes aj = {.fuente = "auto"};

int main(int argc, char **argv)
{
    if (argc > 1) snprintf(aj.fuente, sizeof aj.fuente, "%s", argv[1]);
    static JuegoDatos d;
    char est[512];
    juego_estado(est, sizeof est);
    printf("estado: %s\n", est);
    const FuenteJuego *f = juego_pedir(&d, 1, 1, 1500);
    if (!f) {
        printf("ninguna fuente respondió\n");
        return 1;
    }
    printf("fuente: %s\nlínea: %zu bytes, hablante: %zu bytes\nvoz: %s\nimagen: %s\n", f->id, strlen(d.texto),
           strlen(d.hablante), d.audio[0] ? d.audio : "(no)", d.imagen[0] ? d.imagen : "(no)");
    return 0;
}
