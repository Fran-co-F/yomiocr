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
    if (argc > 1) snprintf(aj.fuente, sizeof aj.fuente, "%s", argv[1]); /* auto, ccrt, no */
    static JuegoDatos d;
    char est[512];
    juego_estado(est, sizeof est);
    printf("estado: %s\n", est);
    /* con argumentos: palabra [antes [después]] para buscar en el historial; si no, la línea en pantalla */
    JuegoPedido q = {.antes = argc > 3 ? argv[3] : "", .texto = argc > 2 ? argv[2] : NULL,
                     .despues = argc > 4 ? argv[4] : "", .audio = 1, .imagen = 1, .tope_ms = 1500};
    const FuenteJuego *f = juego_pedir(&d, &q);
    if (!f) {
        printf(d.abierto[0] ? "%s abierto, pero sin esa palabra\n" : "ninguna fuente respondió\n", d.abierto);
        return 1;
    }
    printf("fuente: %s\nlínea: %zu bytes, %d páginas atrás, hablante: %zu bytes\nvoz: %s\nimagen: %s\n", f->id,
           strlen(d.texto), d.atras, strlen(d.hablante), d.audio[0] ? d.audio : "(no)", d.imagen[0] ? d.imagen : "(no)");
    return 0;
}
