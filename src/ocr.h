// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * OCR con los modelos de meikiocr (rtr46/meiki.text.*) corriendo en onnxruntime desde C.
 * Dos pasos, igual que meikiocr:
 *   1. detección: la imagen entera reducida a 960x544 -> cajas de líneas de texto;
 *   2. reconocimiento: cada línea reducida a alto 32 -> caracteres con su caja.
 * Acá el paso 2 se hace solo para la línea que está bajo el mouse (es el caro de repetir).
 * Horizontal y vertical (縦書き): cada uno con su modelo de reconocimiento.
 */
#ifndef OCR_H
#define OCR_H
#include <stdint.h>

#include "imagen.h"

#define OCR_MAX_CARS 96 /* horizontal: 48 por línea; vertical: 24 por tramo, varios tramos */

typedef struct {
    uint32_t cp;          /* code point Unicode (el modelo devuelve esto directamente) */
    int x0, y0, x1, y1;   /* caja en píxeles de la imagen */
} Car;

typedef struct {
    int x0, y0, x1, y1;   /* caja de la línea en píxeles de la imagen */
    int vertical;         /* columna de 縦書き (más alta que ancha) */
    int reconocida;
    Car car[OCR_MAX_CARS];
    int ncar;
} Linea;

typedef struct Ocr Ocr;

enum { OCR_MEIKI, OCR_MIDA }; /* modelos de meikiocr, o mida + VOCR6 (ver ocr_mida.c) */

typedef struct {
    int motor;              /* OCR_MEIKI u OCR_MIDA: de qué son los tres modelos de ocr_abrir */
    int hilos;              /* hilos de onnxruntime por sesión; 0 = auto (hasta 8) */
    const char *plugin_gpu; /* ruta del plugin WebGPU de onnxruntime para la detección, o NULL: todo en la CPU */
} OcrOpciones;

/* Detector, reconocedor horizontal y vertical del motor op->motor (meikiocr si op es NULL).
 * modelo_vrec puede ser NULL: entonces se ignoran las columnas verticales.
 * Si el plugin de GPU no carga o no encuentra placa, sigue en la CPU (y lo avisa). */
Ocr *ocr_abrir(const char *modelo_det, const char *modelo_rec, const char *modelo_vrec, const OcrOpciones *op);
/* Corre cada modelo una vez con una imagen vacía: la primera corrida es la lenta (reserva memoria
 * y, en la GPU, compila los shaders). Para hacerla antes de que alguien busque algo. */
void ocr_calentar(Ocr *o);
/* 1 si la detección corre en la GPU. */
int ocr_en_gpu(const Ocr *o);
/* Descarga los modelos y devuelve la memoria al sistema. */
void ocr_cerrar(Ocr *o);
/* Detecta líneas (ordenadas de arriba a abajo). Devuelve cuántas escribió en out. */
int ocr_detectar(Ocr *o, const Imagen *im, Linea *out, int max);
/* Reconoce los caracteres de una línea ya detectada. */
int ocr_reconocer(Ocr *o, const Imagen *im, Linea *l);
#endif
