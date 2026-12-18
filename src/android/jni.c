// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Puente JNI entre la app Android (io.yomiocr.app.NativeBridge) y el núcleo en C.
 */
#include "android_interno.h"
#include "ajustes.h"
#include "anki.h"
#include "diccionarios.h"
#include "plat.h"

#include <android/bitmap.h>
#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <stdlib.h>
#include <string.h>

static JavaVM *g_jvm;
static jclass g_bridge_cls;
static jmethodID g_mid_capture;
static jmethodID g_mid_overlay_show;
static jmethodID g_mid_overlay_input;
static jmethodID g_mid_overlay_hide;
static jmethodID g_mid_sync_capture;
static jmethodID g_mid_restore_capture;
static jmethodID g_mid_lookup_empty;
static jmethodID g_mid_copy_clip;
static jmethodID g_mid_open_url;

static void limpiar_excepcion(JNIEnv *env)
{
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
    }
}

static int jni_capturar_cuadro(uint8_t **rgba_out, int *w_out, int *h_out, int *stride_out)
{
    if (!g_bridge_cls || !g_mid_capture) return -1;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return -1;

    jintArray meta = (*env)->NewIntArray(env, 3);
    if (!meta) {
        android_jni_soltar(detach);
        return -1;
    }
    jbyteArray arr = (jbyteArray)(*env)->CallStaticObjectMethod(env, g_bridge_cls, g_mid_capture, meta);
    if ((*env)->ExceptionCheck(env)) {
        limpiar_excepcion(env);
        (*env)->DeleteLocalRef(env, meta);
        android_jni_soltar(detach);
        return -1;
    }
    if (!arr) {
        (*env)->DeleteLocalRef(env, meta);
        android_jni_soltar(detach);
        return -1;
    }

    jint m[3] = {0, 0, 0};
    (*env)->GetIntArrayRegion(env, meta, 0, 3, m);
    (*env)->DeleteLocalRef(env, meta);

    jsize len = (*env)->GetArrayLength(env, arr);
    int w = m[0], h = m[1], stride = m[2];
    if (w <= 0 || h <= 0 || stride < w * 4 || len < (jsize)((h - 1) * stride + w * 4)) {
        (*env)->DeleteLocalRef(env, arr);
        android_jni_soltar(detach);
        return -1;
    }

    uint8_t *buf = malloc((size_t)len);
    if (!buf) {
        (*env)->DeleteLocalRef(env, arr);
        android_jni_soltar(detach);
        return -1;
    }
    (*env)->GetByteArrayRegion(env, arr, 0, len, (jbyte *)buf);
    (*env)->DeleteLocalRef(env, arr);
    android_jni_soltar(detach);

    *rgba_out = buf;
    *w_out = w;
    *h_out = h;
    *stride_out = stride;
    return 0;
}

ANativeWindow *android_jni_overlay_mostrar(int id, int x, int y, int w, int h, int recibe)
{
    if (!g_bridge_cls || !g_mid_overlay_show) return NULL;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return NULL;
    jobject surf = (*env)->CallStaticObjectMethod(env, g_bridge_cls, g_mid_overlay_show,
                                                  (jint)id, (jint)x, (jint)y, (jint)w, (jint)h,
                                                  (jboolean)(recibe != 0));
    if ((*env)->ExceptionCheck(env)) {
        limpiar_excepcion(env);
        android_jni_soltar(detach);
        return NULL;
    }
    ANativeWindow *anw = surf ? ANativeWindow_fromSurface(env, surf) : NULL;
    if (surf) (*env)->DeleteLocalRef(env, surf);
    android_jni_soltar(detach);
    return anw;
}

void android_jni_overlay_input(int id, int recibe)
{
    if (!g_bridge_cls || !g_mid_overlay_input) return;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return;
    (*env)->CallStaticVoidMethod(env, g_bridge_cls, g_mid_overlay_input, (jint)id, (jboolean)(recibe != 0));
    limpiar_excepcion(env);
    android_jni_soltar(detach);
}

void android_jni_overlay_ocultar(int id)
{
    if (!g_bridge_cls || !g_mid_overlay_hide) return;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return;
    (*env)->CallStaticVoidMethod(env, g_bridge_cls, g_mid_overlay_hide, (jint)id);
    limpiar_excepcion(env);
    android_jni_soltar(detach);
}

void android_jni_sync_captura(void)
{
    if (!g_bridge_cls || !g_mid_sync_capture) return;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return;
    (*env)->CallStaticVoidMethod(env, g_bridge_cls, g_mid_sync_capture);
    limpiar_excepcion(env);
    android_jni_soltar(detach);
}

void android_jni_restaurar_captura(void)
{
    if (!g_bridge_cls || !g_mid_restore_capture) return;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return;
    (*env)->CallStaticVoidMethod(env, g_bridge_cls, g_mid_restore_capture);
    limpiar_excepcion(env);
    android_jni_soltar(detach);
}

void android_jni_aviso(const char *msg)
{
    if (!g_bridge_cls || !g_mid_lookup_empty || !msg) return;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return;
    jstring js = (*env)->NewStringUTF(env, msg);
    if (js) {
        (*env)->CallStaticVoidMethod(env, g_bridge_cls, g_mid_lookup_empty, js);
        limpiar_excepcion(env);
        (*env)->DeleteLocalRef(env, js);
    }
    android_jni_soltar(detach);
}

int android_jni_copiar(const char *texto)
{
    if (!g_bridge_cls || !g_mid_copy_clip || !texto) return -1;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return -1;
    jstring js = (*env)->NewStringUTF(env, texto);
    if (!js) {
        android_jni_soltar(detach);
        return -1;
    }
    jboolean ok = (*env)->CallStaticBooleanMethod(env, g_bridge_cls, g_mid_copy_clip, js);
    limpiar_excepcion(env);
    (*env)->DeleteLocalRef(env, js);
    android_jni_soltar(detach);
    return ok ? 0 : -1;
}

void android_jni_abrir_url(const char *url)
{
    if (!g_bridge_cls || !g_mid_open_url || !url) return;
    int detach = 0;
    JNIEnv *env = android_jni_env(&detach);
    if (!env) return;
    jstring js = (*env)->NewStringUTF(env, url);
    if (js) {
        (*env)->CallStaticVoidMethod(env, g_bridge_cls, g_mid_open_url, js);
        limpiar_excepcion(env);
        (*env)->DeleteLocalRef(env, js);
    }
    android_jni_soltar(detach);
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *reserved)
{
    (void)reserved;
    g_jvm = vm;
    android_log_iniciar();
    return JNI_VERSION_1_6;
}

JavaVM *android_jvm(void) { return g_jvm; }

JNIEnv *android_jni_env(int *detach)
{
    *detach = 0;
    if (!g_jvm) return NULL;
    JNIEnv *env = NULL;
    jint r = (*g_jvm)->GetEnv(g_jvm, (void **)&env, JNI_VERSION_1_6);
    if (r == JNI_OK) return env;
    if (r == JNI_EDETACHED) {
        if ((*g_jvm)->AttachCurrentThread(g_jvm, &env, NULL) == 0) {
            *detach = 1;
            return env;
        }
    }
    return NULL;
}

void android_jni_soltar(int detach)
{
    if (detach && g_jvm) (*g_jvm)->DetachCurrentThread(g_jvm);
}

JNIEXPORT jstring JNICALL Java_io_yomiocr_app_NativeBridge_getVersion(JNIEnv *env, jclass cls)
{
    (void)cls;
    return (*env)->NewStringUTF(env, YOMI_VERSION);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_initPaths(JNIEnv *env, jclass cls,
                                                                  jstring filesDir, jstring cacheDir)
{
    if (!g_bridge_cls) {
        g_bridge_cls = (*env)->NewGlobalRef(env, cls);
        g_mid_capture = (*env)->GetStaticMethodID(env, g_bridge_cls, "captureScreen", "([I)[B");
        g_mid_overlay_show = (*env)->GetStaticMethodID(env, g_bridge_cls, "showOverlay", "(IIIIIZ)Landroid/view/Surface;");
        g_mid_overlay_input = (*env)->GetStaticMethodID(env, g_bridge_cls, "setOverlayInput", "(IZ)V");
        g_mid_overlay_hide = (*env)->GetStaticMethodID(env, g_bridge_cls, "hideOverlay", "(I)V");
        g_mid_sync_capture = (*env)->GetStaticMethodID(env, g_bridge_cls, "syncBeforeCapture", "()V");
        g_mid_restore_capture = (*env)->GetStaticMethodID(env, g_bridge_cls, "restoreAfterCapture", "()V");
        g_mid_lookup_empty = (*env)->GetStaticMethodID(env, g_bridge_cls, "showToast", "(Ljava/lang/String;)V");
        g_mid_copy_clip = (*env)->GetStaticMethodID(env, g_bridge_cls, "copyToClipboard", "(Ljava/lang/String;)Z");
        g_mid_open_url = (*env)->GetStaticMethodID(env, g_bridge_cls, "openUrl", "(Ljava/lang/String;)V");
        limpiar_excepcion(env);
        android_captura_registrar(jni_capturar_cuadro);
    }
    const char *f = filesDir ? (*env)->GetStringUTFChars(env, filesDir, NULL) : NULL;
    const char *c = cacheDir ? (*env)->GetStringUTFChars(env, cacheDir, NULL) : NULL;
    android_rutas_iniciar(f, c);
    if (f) (*env)->ReleaseStringUTFChars(env, filesDir, f);
    if (c) (*env)->ReleaseStringUTFChars(env, cacheDir, c);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_updateDisplay(JNIEnv *env, jclass cls,
                                                                      jint width, jint height,
                                                                      jfloat density, jint rotation)
{
    (void)env; (void)cls;
    android_pantalla_actualizar(width, height, density, rotation);
}

JNIEXPORT jboolean JNICALL Java_io_yomiocr_app_NativeBridge_startCore(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return android_nucleo_iniciar() == 0 ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_stopCore(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    android_nucleo_detener();
}

JNIEXPORT jboolean JNICALL Java_io_yomiocr_app_NativeBridge_isCoreRunning(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    return android_nucleo_activo() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_triggerScanTap(JNIEnv *env, jclass cls, jint xDp, jint yDp)
{
    (void)env; (void)cls;
    android_evento_scan_tap(xDp, yDp);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_triggerScanStart(JNIEnv *env, jclass cls, jint xDp, jint yDp)
{
    (void)env; (void)cls;
    android_evento_scan_start(xDp, yDp);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_triggerScanMove(JNIEnv *env, jclass cls, jint xDp, jint yDp)
{
    (void)env; (void)cls;
    android_evento_scan_move(xDp, yDp);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_triggerScanEnd(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    android_evento_scan_end();
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_sendDismiss(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    android_evento_dismiss();
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_sendPointerEnter(JNIEnv *env, jclass cls, jint id, jdouble x, jdouble y)
{
    (void)env; (void)cls;
    android_evento_enter(id, x, y);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_sendPointerLeave(JNIEnv *env, jclass cls, jint id)
{
    (void)env; (void)cls;
    android_evento_leave(id);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_sendPointerClick(JNIEnv *env, jclass cls, jint id, jdouble x, jdouble y)
{
    (void)env; (void)cls;
    android_evento_click(id, x, y);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_sendPointerAxis(JNIEnv *env, jclass cls, jint id, jdouble v)
{
    (void)env; (void)cls;
    android_evento_axis(id, v);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_onSurfaceLost(JNIEnv *env, jclass cls, jint id)
{
    (void)env; (void)cls;
    android_overlay_superficie_perdida(id);
}

JNIEXPORT jstring JNICALL Java_io_yomiocr_app_NativeBridge_testCaptureOcr(JNIEnv *env, jclass cls,
                                                                          jint tapX, jint tapY)
{
    (void)cls;
    char resumen[2048];
    android_probar_captura(tapX, tapY, resumen, sizeof resumen);
    return (*env)->NewStringUTF(env, resumen);
}

JNIEXPORT jstring JNICALL Java_io_yomiocr_app_NativeBridge_testAnki(JNIEnv *env, jclass cls)
{
    (void)cls;
    ajustes_cargar();
    char msg[512] = "";
    int r = anki_probar(msg, sizeof msg);
    if (!msg[0]) snprintf(msg, sizeof msg, r == 0 ? "AnkiConnect OK" : "No se pudo conectar con AnkiConnect");
    return (*env)->NewStringUTF(env, msg);
}

JNIEXPORT jint JNICALL Java_io_yomiocr_app_NativeBridge_refreshDictionaries(JNIEnv *env, jclass cls)
{
    (void)env; (void)cls;
    DicInfo lista[MAX_DICS];
    int n = dics_leer(lista, MAX_DICS);
    if (n > 0) dics_guardar(lista, n);
    return (jint)n;
}

JNIEXPORT jstring JNICALL Java_io_yomiocr_app_NativeBridge_runImageTest(JNIEnv *env, jclass cls,
                                                                        jobject inBitmap,
                                                                        jint tapX, jint tapY,
                                                                        jobject outBitmap)
{
    (void)cls;
    AndroidBitmapInfo in_info, out_info;
    if (AndroidBitmap_getInfo(env, inBitmap, &in_info) != ANDROID_BITMAP_RESULT_SUCCESS ||
        AndroidBitmap_getInfo(env, outBitmap, &out_info) != ANDROID_BITMAP_RESULT_SUCCESS) {
        return (*env)->NewStringUTF(env, "Error: no pude leer la información de los Bitmaps");
    }
    if (in_info.format != ANDROID_BITMAP_FORMAT_RGBA_8888 ||
        out_info.format != ANDROID_BITMAP_FORMAT_RGBA_8888) {
        return (*env)->NewStringUTF(env, "Error: los Bitmaps deben ser ARGB_8888");
    }

    void *in_px = NULL, *out_px = NULL;
    if (AndroidBitmap_lockPixels(env, inBitmap, &in_px) != ANDROID_BITMAP_RESULT_SUCCESS) {
        return (*env)->NewStringUTF(env, "Error: lockPixels entrada");
    }
    if (AndroidBitmap_lockPixels(env, outBitmap, &out_px) != ANDROID_BITMAP_RESULT_SUCCESS) {
        AndroidBitmap_unlockPixels(env, inBitmap);
        return (*env)->NewStringUTF(env, "Error: lockPixels salida");
    }

    uint8_t *src = (uint8_t *)in_px;
    uint8_t *tmp = NULL;
    if (in_info.stride != in_info.width * 4) {
        tmp = malloc((size_t)in_info.width * (size_t)in_info.height * 4);
        if (tmp) {
            for (uint32_t y = 0; y < in_info.height; y++)
                memcpy(tmp + (size_t)y * in_info.width * 4,
                       (uint8_t *)in_px + (size_t)y * in_info.stride, in_info.width * 4);
            src = tmp;
        }
    }

    uint8_t *dst = (uint8_t *)out_px;
    uint8_t *tmp_out = NULL;
    if (out_info.stride != out_info.width * 4)
        tmp_out = malloc((size_t)out_info.width * (size_t)out_info.height * 4);

    char resumen[2048];
    android_probar_imagen(src, (int)in_info.width, (int)in_info.height, tapX, tapY,
                          tmp_out ? tmp_out : dst, (int)out_info.width, (int)out_info.height,
                          resumen, sizeof resumen);

    if (tmp_out) {
        for (uint32_t y = 0; y < out_info.height; y++)
            memcpy((uint8_t *)out_px + (size_t)y * out_info.stride,
                   tmp_out + (size_t)y * out_info.width * 4, out_info.width * 4);
        free(tmp_out);
    }
    free(tmp);

    AndroidBitmap_unlockPixels(env, outBitmap);
    AndroidBitmap_unlockPixels(env, inBitmap);
    return (*env)->NewStringUTF(env, resumen);
}
