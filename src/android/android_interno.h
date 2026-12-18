// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Interfaz interna entre los archivos de src/android/ (archivos, captura, plat, jni).
 */
#ifndef ANDROID_INTERNO_H
#define ANDROID_INTERNO_H

#include <jni.h>
#include <stddef.h>
#include <stdint.h>

/* archivos.c */
void android_rutas_iniciar(const char *files_dir, const char *cache_dir);

/* plat.c */
void android_log_iniciar(void);
void android_pantalla_actualizar(int ancho_px, int alto_px, float escala, int rotacion);
void android_evento_salir(void);

/* Prueba autocontenida (paso 1): OCR + diccionario + dibujo del resultado sobre una imagen RGBA. */
int android_probar_imagen(const uint8_t *rgba, int w, int h, int px, int py,
                          uint8_t *out_rgba, int out_w, int out_h,
                          char *resumen, size_t cap);
/* Prueba paso 2: captura la pantalla real por MediaProjection y corre OCR + diccionario. */
int android_probar_captura(int px, int py, char *resumen, size_t cap);

/* captura.c */
typedef int (*AndroidCapturarFn)(uint8_t **rgba_out, int *w_out, int *h_out, int *stride_out);
void android_captura_registrar(AndroidCapturarFn fn);

/* jni.c */
JavaVM *android_jvm(void);
JNIEnv *android_jni_env(int *detach);
void android_jni_soltar(int detach);

#endif
