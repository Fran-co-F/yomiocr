// SPDX-License-Identifier: GPL-3.0-or-later
/* Estado de Shift leído directo del kernel por evdev (hace falta estar en el grupo "input").
 * Así funciona aunque el foco esté en el juego: ningún compositor se mete en el medio. */
#ifndef TECLA_H
#define TECLA_H

/* Abre los teclados; devuelve cuántos fds dejó en fds (para meterlos en poll). */
int tecla_abrir(int *fds, int max);
/* Procesa los eventos pendientes de un fd. */
void tecla_leer(int fd);
int tecla_shift(void);
void tecla_soltar(void);
#endif
