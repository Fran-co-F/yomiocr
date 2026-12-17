// SPDX-License-Identifier: GPL-3.0-or-later
/* Lo que comparten ocr.c (meikiocr) y ocr_mida.c (mida + VOCR6): no es parte de la interfaz. */
#ifndef OCR_INTERNO_H
#define OCR_INTERNO_H
#include "ocr.h"
#include "onnxruntime_c_api.h"

extern const OrtApi *ocr_ort;
/* Sesión para el modelo en ruta; hilos < 0: los de las opciones; 1: modelo chico (con arena de
 * memoria). En la GPU si gpu y se puede. */
OrtSession *ocr_sesion(Ocr *o, const char *ruta, int gpu, int hilos);
OrtMemoryInfo *ocr_mem(Ocr *o);

typedef struct Mida Mida;
Mida *mida_abrir(Ocr *o, const char *det, const char *rec, const char *vrec);
void mida_cerrar(Mida *m);
int mida_detectar(Mida *m, const Imagen *im, Linea *out, int max);
int mida_reconocer(Mida *m, const Imagen *im, Linea *l);
void mida_calentar(Mida *m);
#endif
