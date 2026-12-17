// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Actualizaciones: pregunta a los releases de GitHub si hay una versión más nueva que esta.
 *   Windows, instalado con el instalador: baja el setup, lo verifica contra el SHA256SUMS.txt del
 *     release y lo corre en silencio (cierra yomiocr; el instalador lo vuelve a abrir).
 *   Linux, o Windows desde el .zip: solo avisa; el ítem de la bandeja abre la página del release.
 * Todo asíncrono (plat_https): no frena el bucle.
 */
#ifndef ACTUALIZAR_H
#define ACTUALIZAR_H

#ifndef YOMI_VERSION
#define YOMI_VERSION "0.0.0"
#endif

/* salir(): cerrar yomiocr para que corra el instalador. libre(): se puede instalar ya (sin popup). */
void act_iniciar(int verbose, void (*salir)(void), int (*libre)(void));
/* Buscar ahora. instalar: si hay una nueva y aj.actualizar lo permite, instalarla sin preguntar. */
void act_buscar(int instalar);
void act_click(void);     /* el ítem de la bandeja */
void act_pendiente(void); /* desde el bucle, cuando no hay popup: instala lo que quedó esperando */

/* 1 si a es más nueva que b, -1 si más vieja, 0 iguales ("v0.3.0", "0.3", "0.3.0-rc1": solo números) */
int act_comparar(const char *a, const char *b);
#endif
