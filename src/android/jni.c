// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Puente JNI entre la app Android (io.yomiocr.app.NativeBridge) y el núcleo en C.
 */
#include "android_interno.h"
#include "plat.h"

#include <android/bitmap.h>
#include <android/log.h>
#include <jni.h>
#include <stdlib.h>
#include <string.h>

static JavaVM *g_jvm;
static jclass g_bridge_cls;
static jmethodID g_mid_capture;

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
        (*env)->ExceptionClear(env);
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
        if ((*env)->ExceptionCheck(env)) (*env)->ExceptionClear(env);
        android_captura_registrar(jni_capturar_cuadro);
    }
    const char *f = filesDir ? (*env)->GetStringUTFChars(env, filesDir, NULL) : NULL;
    const char *c = cacheDir ? (*env)->GetStringUTFChars(env, cacheDir, NULL) : NULL;
    android_rutas_iniciar(f, c);
    if (f) (*env)->ReleaseStringUTFChars(env, filesDir, f);
    if (c) (*env)->ReleaseStringUTFChars(env, cacheDir, c);
}

JNIEXPORT jstring JNICALL Java_io_yomiocr_app_NativeBridge_testCaptureOcr(JNIEnv *env, jclass cls,
                                                                          jint tapX, jint tapY)
{
    (void)cls;
    char resumen[2048];
    android_probar_captura(tapX, tapY, resumen, sizeof resumen);
    return (*env)->NewStringUTF(env, resumen);
}

JNIEXPORT void JNICALL Java_io_yomiocr_app_NativeBridge_updateDisplay(JNIEnv *env, jclass cls,
                                                                      jint width, jint height,
                                                                      jfloat density, jint rotation)
{
    (void)env; (void)cls;
    android_pantalla_actualizar(width, height, density, rotation);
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

    /* Empaquetar si hubiera stride != w*4 */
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
