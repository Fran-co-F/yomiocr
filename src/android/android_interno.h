// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Interfaz interna entre los archivos de src/android/ (archivos, captura, plat, jni).
 */
#ifndef ANDROID_INTERNO_H
#define ANDROID_INTERNO_H

#include <android/native_window.h>
#include <jni.h>
#include <stddef.h>
#include <stdint.h>

/* ocrpop.c compilado con -Dmain=yomi_main */
extern int yomi_main(int argc, char **argv);

/* archivos.c */
void android_rutas_iniciar(const char *files_dir, const char *cache_dir);

/* plat.c */
void android_log_iniciar(void);
void android_pantalla_actualizar(int ancho_px, int alto_px, float escala, int rotacion);
void android_evento_salir(void);
void android_evento_scan_tap(int x_dp, int y_dp);
void android_evento_scan_start(int x_dp, int y_dp);
void android_evento_scan_move(int x_dp, int y_dp);
void android_evento_scan_end(void);
void android_evento_dismiss(void);
void android_evento_enter(int sup_id, double x_dp, double y_dp);
void android_evento_leave(int sup_id);
void android_evento_click(int sup_id, double x_dp, double y_dp);
void android_evento_axis(int sup_id, double v);
void android_overlay_superficie_perdida(int sup_id);

int android_nucleo_iniciar(void);
void android_nucleo_detener(void);
int android_nucleo_activo(void);

/* Pruebas autocontenidas (pasos 1 y 2) */
int android_probar_imagen(const uint8_t *rgba, int w, int h, int px, int py,
                          uint8_t *out_rgba, int out_w, int out_h,
                          char *resumen, size_t cap);
int android_probar_captura(int px, int py, char *resumen, size_t cap);

/* captura.c */
typedef int (*AndroidCapturarFn)(uint8_t **rgba_out, int *w_out, int *h_out, int *stride_out);
void android_captura_registrar(AndroidCapturarFn fn);

/* jni.c */
JavaVM *android_jvm(void);
JNIEnv *android_jni_env(int *detach);
void android_jni_soltar(int detach);
ANativeWindow *android_jni_overlay_mostrar(int id, int x, int y, int w, int h, int recibe);
void android_jni_overlay_input(int id, int recibe);
void android_jni_overlay_ocultar(int id);
void android_jni_sync_captura(void);
void android_jni_restaurar_captura(void);
void android_jni_aviso(const char *msg);
int android_jni_copiar(const char *texto);
void android_jni_abrir_url(const char *url);
void android_captura_marcar_error(int err);

#endif
