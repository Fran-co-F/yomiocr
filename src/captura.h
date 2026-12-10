// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CAPTURA_H
#define CAPTURA_H
#include "hypr.h"
#include "imagen.h"

/*
 * Captura la zona (x, y, w, h) del monitor m (píxeles lógicos, relativos al monitor) en
 * resolución física. Con w <= 0, el monitor entero. 0 si salió bien.
 */
int capturar(const Monitor *m, int x, int y, int w, int h, Imagen *im);
#endif
