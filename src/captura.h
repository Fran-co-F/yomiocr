#ifndef CAPTURA_H
#define CAPTURA_H
#include "imagen.h"

/* Captura una salida entera (resolución física) con grim, sin pasar por disco. 0 si salió bien. */
int capturar(const char *salida, Imagen *im);
#endif
