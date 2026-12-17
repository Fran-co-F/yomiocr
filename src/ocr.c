// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Puerto a C de meikiocr/ocr.py (https://github.com/rtr46/meikiocr, Apache-2.0), con los modelos
 * ONNX de rtr46. Los números mágicos salen de ahí: entradas 960x544, 960x32 y 32x480 (vertical),
 * umbrales 0.5 / 0.1, supresión de solapamientos al 30%, tramos verticales de 420 con 64 de pisada.
 */
#include "ocr.h"
#include "ocr_interno.h"

#ifdef __GLIBC__
#include <malloc.h>
#else
#define malloc_trim(x) ((void)0) /* solo glibc retiene la memoria liberada */
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif

#include "onnxruntime_c_api.h"
#ifdef _WIN32
/* solo esto de windows.h (que choca con las macros SAL del header de onnxruntime) */
#include <wchar.h>
__declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned cp, unsigned long fl, const char *s, int n,
                                                       wchar_t *w, int nw);
__declspec(dllimport) unsigned long __stdcall GetActiveProcessorCount(unsigned short grupo);
#define CP_UTF8 65001
#endif

#define DET_W 960
#define DET_H 544
#define REC_W 960
#define REC_H 32
#define REC_N 48   /* caracteres que devuelve el modelo horizontal */
#define VREC_W 32
#define VREC_H 480
#define VREC_N 24  /* ...y el vertical, por tramo */
#define VREC_TRAMO 420 /* alto de cada tramo cuando una columna no entra en 480 */
#define VREC_PISADA 64 /* cuánto se pisan los tramos (en la escala del modelo) */
#define UMBRAL_DET 0.5f
#define UMBRAL_REC 0.1f
#define SOLAPE 0.3f
#define SOLAPE_PUNT 0.8f /* entre un signo y una letra: las cajas de 「」、。 ocupan la celda entera */

const OrtApi *ocr_ort;
#define ort ocr_ort

struct Ocr {
    OrtEnv *env;
    Mida *mida;             /* OCR_MIDA: todo lo demás está ahí */
    const OrtEpDevice *gpu; /* el dispositivo WebGPU, si se pidió y anduvo */
    int plugin;             /* el plugin quedó registrado en env */
    int hilos;
    OrtSession *det, *rec, *vrec; /* vrec puede faltar: entonces no hay vertical */
    OrtMemoryInfo *mem;
    float *tensor_det; /* 3*544*960, reutilizado */
    float *tensor_rec; /* 3*32*960 */
    float *tensor_vrec; /* 3*480*32 */
};

/* Si una llamada a onnxruntime falla, se imprime el error y se devuelve `ret`. */
#define ORT(llamada, ret)                                                                                          \
    do {                                                                                                           \
        OrtStatus *st_ = (llamada);                                                                                \
        if (st_) {                                                                                                 \
            fprintf(stderr, "onnxruntime: %s\n", ort->GetErrorMessage(st_));                                       \
            ort->ReleaseStatus(st_);                                                                               \
            return ret;                                                                                            \
        }                                                                                                          \
    } while (0)

static OrtSession *abrir_sesion_en(Ocr *o, const char *ruta, int gpu, int hilos)
{
    OrtSessionOptions *op = NULL;
    OrtSession *s = NULL;
    OrtStatus *st = ort->CreateSessionOptions(&op);
    if (!st) st = ort->SetSessionGraphOptimizationLevel(op, ORT_ENABLE_ALL);
    int chica = hilos == 1; /* pedida con un hilo fijo: un modelo chico (VOCR6) */
    if (hilos < 0) hilos = o->hilos;
    if (!st && hilos > 0) st = ort->SetIntraOpNumThreads(op, hilos);
    if (!st) st = ort->SetInterOpNumThreads(op, 1);
    /* En la GPU: lo que el plugin no sepa hacer (el armado final de las cajas) queda en la CPU. */
    if (!st && gpu && o->gpu) st = ort->SessionOptionsAppendExecutionProvider_V2(op, o->env, &o->gpu, 1, NULL, NULL, 0);
    /* Sin "spinning": los hilos no quedan girando en vacío entre consultas (CPU en reposo = 0%). */
    if (!st) st = ort->AddSessionConfigEntry(op, "session.intra_op.allow_spinning", "0");
    if (!st) st = ort->AddSessionConfigEntry(op, "session.inter_op.allow_spinning", "0");
    /* Sin arena ni patrón de memoria: las activaciones intermedias (decenas de MB en la detección)
     * se liberan al terminar cada corrida en vez de quedar reservadas para la próxima. */
    if (!st && !chica) st = ort->DisableCpuMemArena(op); /* los chicos sí lo usan: es poco y ahorra ~0.5 ms */
    if (!st && !chica) st = ort->DisableMemPattern(op);
#ifdef _WIN32
    /* en Windows la ruta va en UTF-16 */
    wchar_t ruta_w[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, ruta, -1, ruta_w, 1024)) ruta_w[0] = 0;
    if (!st) st = ort->CreateSession(o->env, ruta_w, op, &s);
#else
    if (!st) st = ort->CreateSession(o->env, ruta, op, &s);
#endif
    if (op) ort->ReleaseSessionOptions(op);
    if (st) {
        fprintf(stderr, "onnxruntime: %s\n", ort->GetErrorMessage(st));
        ort->ReleaseStatus(st);
        return NULL;
    }
    return s;
}

OrtSession *ocr_sesion(Ocr *o, const char *ruta, int gpu, int hilos)
{
    OrtSession *s = abrir_sesion_en(o, ruta, gpu, hilos);
    if (!s && gpu && o->gpu) {
        const char *b = strrchr(ruta, '/');
        fprintf(stderr, "GPU: %s no anduvo ahí; va en la CPU\n", b ? b + 1 : ruta);
        s = abrir_sesion_en(o, ruta, 0, hilos);
    }
    return s;
}

OrtMemoryInfo *ocr_mem(Ocr *o) { return o->mem; }
static OrtSession *abrir_sesion(Ocr *o, const char *ruta, int gpu) { return ocr_sesion(o, ruta, gpu, -1); }

/* Registra el plugin WebGPU y busca su dispositivo. Si algo falla, o->gpu queda en NULL. */
static void abrir_gpu(Ocr *o, const char *plugin)
{
#ifdef _WIN32
    wchar_t ruta[1024];
    if (!MultiByteToWideChar(CP_UTF8, 0, plugin, -1, ruta, 1024)) return;
#else
    const char *ruta = plugin;
#endif
    OrtStatus *st = ort->RegisterExecutionProviderLibrary(o->env, "webgpu", ruta);
    const OrtEpDevice *const *dev = NULL;
    size_t n = 0;
    if (!st) {
        o->plugin = 1;
        st = ort->GetEpDevices(o->env, &dev, &n);
    }
    if (st) {
        fprintf(stderr, "GPU: %s; sigo en la CPU\n", ort->GetErrorMessage(st));
        ort->ReleaseStatus(st);
        return;
    }
    for (size_t i = 0; i < n && !o->gpu; i++)
        if (strstr(ort->EpDevice_EpName(dev[i]), "WebGpu")) o->gpu = dev[i];
    if (!o->gpu) fprintf(stderr, "GPU: el plugin no encontró ninguna placa (¿falta Vulkan?); sigo en la CPU\n");
}

Ocr *ocr_abrir(const char *modelo_det, const char *modelo_rec, const char *modelo_vrec, const OcrOpciones *op)
{
    ort = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    if (!ort) {
        fprintf(stderr, "onnxruntime: la librería no soporta la API %d\n", ORT_API_VERSION);
        return NULL;
    }
    Ocr *o = calloc(1, sizeof *o);
    if (!o) return NULL;
    OrtStatus *st = ort->CreateEnv(ORT_LOGGING_LEVEL_ERROR, "yomipop", &o->env);
    if (!st) st = ort->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &o->mem);
    if (st) {
        fprintf(stderr, "onnxruntime: %s\n", ort->GetErrorMessage(st));
        ort->ReleaseStatus(st);
        ocr_cerrar(o);
        return NULL;
    }
    if (op) o->hilos = op->hilos;
    if (o->hilos <= 0) { /* auto: hasta 8. Medido: más no acelera y lo que elige onnxruntime va peor */
#ifdef _WIN32
        long n = (long)GetActiveProcessorCount(0xFFFF);
#else
        long n = sysconf(_SC_NPROCESSORS_ONLN);
#endif
        o->hilos = n < 1 ? 1 : n > 8 ? 8 : (int)n;
    }
    if (op && op->plugin_gpu) abrir_gpu(o, op->plugin_gpu);
    if (op && op->motor == OCR_MIDA) {
        if (!(o->mida = mida_abrir(o, modelo_det, modelo_rec, modelo_vrec))) {
            ocr_cerrar(o);
            return NULL;
        }
        return o;
    }
    o->tensor_det = malloc(sizeof(float) * 3 * DET_W * DET_H);
    o->tensor_rec = malloc(sizeof(float) * 3 * REC_W * REC_H);
    o->tensor_vrec = malloc(sizeof(float) * 3 * VREC_W * VREC_H);
    if (!o->tensor_det || !o->tensor_rec || !o->tensor_vrec || !(o->det = abrir_sesion(o, modelo_det, 1)) ||
        !(o->rec = abrir_sesion(o, modelo_rec, 0))) { /* reconocer: en la CPU es más rápido (medido) */
        ocr_cerrar(o);
        return NULL;
    }
    if (modelo_vrec && !(o->vrec = abrir_sesion(o, modelo_vrec, 0)))
        fprintf(stderr, "sin modelo vertical: solo se lee texto horizontal\n");
    return o;
}

void ocr_cerrar(Ocr *o)
{
    if (!o) return;
    mida_cerrar(o->mida);
    if (o->det) ort->ReleaseSession(o->det);
    if (o->rec) ort->ReleaseSession(o->rec);
    if (o->vrec) ort->ReleaseSession(o->vrec);
    if (o->plugin) {
        OrtStatus *st = ort->UnregisterExecutionProviderLibrary(o->env, "webgpu");
        if (st) ort->ReleaseStatus(st);
    }
    if (o->mem) ort->ReleaseMemoryInfo(o->mem);
    if (o->env) ort->ReleaseEnv(o->env);
    free(o->tensor_det);
    free(o->tensor_rec);
    free(o->tensor_vrec);
    free(o);
    malloc_trim(0);
}

/*
 * Redimensiona el recorte (cx, cy, cw, ch) de la imagen a dw x dh con interpolación bilineal
 * (mismas coordenadas que cv2.INTER_LINEAR: centros de píxel en +0.5) y lo escribe en un tensor
 * NCHW de tw x th, normalizado a [0,1], en orden BGR como lo entrega OpenCV a meikiocr.
 * El resto del tensor queda en cero (el relleno que hace meikiocr con np.pad / np.zeros).
 */
static void a_tensor(const Imagen *im, int cx, int cy, int cw, int ch, int dw, int dh, float *t, int tw, int th)
{
    memset(t, 0, sizeof(float) * 3 * (size_t)tw * (size_t)th);
    float fx = (float)cw / (float)dw, fy = (float)ch / (float)dh;
    size_t plano = (size_t)tw * (size_t)th;
    for (int y = 0; y < dh; y++) {
        float sy = ((float)y + 0.5f) * fy - 0.5f;
        if (sy < 0) sy = 0;
        int y0 = (int)sy, y1 = y0 + 1 < ch ? y0 + 1 : ch - 1;
        float b = sy - (float)y0;
        const uint8_t *f0 = im->rgb + 3 * ((size_t)(cy + y0) * (size_t)im->w + (size_t)cx);
        const uint8_t *f1 = im->rgb + 3 * ((size_t)(cy + y1) * (size_t)im->w + (size_t)cx);
        for (int x = 0; x < dw; x++) {
            float sx = ((float)x + 0.5f) * fx - 0.5f;
            if (sx < 0) sx = 0;
            int x0 = (int)sx, x1 = x0 + 1 < cw ? x0 + 1 : cw - 1;
            float a = sx - (float)x0;
            for (int c = 0; c < 3; c++) {
                float v = (1 - b) * ((1 - a) * f0[3 * x0 + c] + a * f0[3 * x1 + c]) +
                          b * ((1 - a) * f1[3 * x0 + c] + a * f1[3 * x1 + c]);
                t[(size_t)(2 - c) * plano + (size_t)y * (size_t)tw + (size_t)x] = v / 255.f; /* RGB -> BGR */
            }
        }
    }
}

/* Corre una sesión con las dos entradas de estos modelos y devuelve sus tres salidas. */
static int correr(Ocr *o, OrtSession *s, float *tensor, int tw, int th, int64_t tam0, int64_t tam1,
                  const char *const *nombres_salida, OrtValue **salidas)
{
    int64_t forma_img[4] = {1, 3, th, tw}, forma_tam[2] = {1, 2}, tam[2] = {tam0, tam1};
    OrtValue *entradas[2] = {NULL, NULL};
    OrtStatus *st = ort->CreateTensorWithDataAsOrtValue(o->mem, tensor, sizeof(float) * 3 * (size_t)tw * (size_t)th,
                                                        forma_img, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &entradas[0]);
    if (!st)
        st = ort->CreateTensorWithDataAsOrtValue(o->mem, tam, sizeof tam, forma_tam, 2,
                                                 ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64, &entradas[1]);
    const char *nombres_entrada[2] = {"images", "orig_target_sizes"};
    salidas[0] = salidas[1] = salidas[2] = NULL;
    if (!st)
        st = ort->Run(s, NULL, nombres_entrada, (const OrtValue *const *)entradas, 2, nombres_salida, 3, salidas);
    if (entradas[0]) ort->ReleaseValue(entradas[0]);
    if (entradas[1]) ort->ReleaseValue(entradas[1]);
    ORT(st, -1);
    return 0;
}

void ocr_calentar(Ocr *o)
{
    if (o->mida) {
        mida_calentar(o->mida);
        return;
    }
    static const char *const salidas_det[3] = {"labels", "boxes", "scores"};
    static const char *const salidas_rec[3] = {"char_codes", "boxes", "scores"};
    OrtValue *sal[3];
    memset(o->tensor_det, 0, sizeof(float) * 3 * DET_W * DET_H);
    memset(o->tensor_rec, 0, sizeof(float) * 3 * REC_W * REC_H);
    memset(o->tensor_vrec, 0, sizeof(float) * 3 * VREC_W * VREC_H);
    struct {
        OrtSession *s;
        float *t;
        int w, h;
        const char *const *nombres;
    } m[3] = {{o->det, o->tensor_det, DET_W, DET_H, salidas_det},
              {o->rec, o->tensor_rec, REC_W, REC_H, salidas_rec},
              {o->vrec, o->tensor_vrec, VREC_W, VREC_H, salidas_rec}};
    for (int i = 0; i < 3; i++) {
        if (!m[i].s || correr(o, m[i].s, m[i].t, m[i].w, m[i].h, m[i].w, m[i].h, m[i].nombres, sal)) continue;
        for (int j = 0; j < 3; j++)
            if (sal[j]) ort->ReleaseValue(sal[j]);
    }
}

int ocr_en_gpu(const Ocr *o) { return o && o->gpu; }

static int cmp_y(const void *a, const void *b) { return ((const Linea *)a)->y0 - ((const Linea *)b)->y0; }

int ocr_detectar(Ocr *o, const Imagen *im, Linea *out, int max)
{
    if (o->mida) {
        int n = mida_detectar(o->mida, im, out, max);
        malloc_trim(0);
        return n;
    }
    if (!im || !im->rgb || im->w < 1 || im->h < 1) return 0;
    /* Escala para que entre en 960x544 sin deformar; el resto queda negro. */
    float esc = fminf((float)DET_W / (float)im->w, (float)DET_H / (float)im->h);
    int rw = (int)((float)im->w * esc), rh = (int)((float)im->h * esc);
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;
    a_tensor(im, 0, 0, im->w, im->h, rw, rh, o->tensor_det, DET_W, DET_H);
    /* orig_target_sizes: el modelo devuelve las cajas ya en coordenadas de la imagen original. */
    static const char *const salidas_det[3] = {"labels", "boxes", "scores"};
    OrtValue *sal[3];
    if (correr(o, o->det, o->tensor_det, DET_W, DET_H, (int64_t)(DET_W / esc), (int64_t)(DET_H / esc), salidas_det,
               sal))
        return 0;
    float *cajas = NULL, *puntajes = NULL;
    OrtStatus *e1 = ort->GetTensorMutableData(sal[1], (void **)&cajas);
    OrtStatus *e2 = e1 ? NULL : ort->GetTensorMutableData(sal[2], (void **)&puntajes);
    if (e1 || e2) {
        fprintf(stderr, "onnxruntime: %s\n", ort->GetErrorMessage(e1 ? e1 : e2));
        ort->ReleaseStatus(e1 ? e1 : e2);
        for (int k = 0; k < 3; k++) ort->ReleaseValue(sal[k]);
        return 0;
    }
    int n = 0;
    for (int i = 0; i < 64 && n < max; i++) { /* el modelo devuelve 64 candidatos fijos */
        if (puntajes[i] <= UMBRAL_DET) continue;
        Linea *l = &out[n];
        memset(l, 0, sizeof *l);
        float *c = cajas + 4 * i;
        l->x0 = (int)fminf(fmaxf(c[0], 0), (float)im->w);
        l->y0 = (int)fminf(fmaxf(c[1], 0), (float)im->h);
        l->x1 = (int)fminf(fmaxf(c[2], 0), (float)im->w);
        l->y1 = (int)fminf(fmaxf(c[3], 0), (float)im->h);
        if (l->x1 <= l->x0 || l->y1 <= l->y0) continue;
        l->vertical = l->y1 - l->y0 > l->x1 - l->x0; /* el mismo criterio que meikiocr */
        if (l->vertical && !o->vrec) continue;
        n++;
    }
    for (int k = 0; k < 3; k++) ort->ReleaseValue(sal[k]);
    malloc_trim(0); /* devolverle al sistema lo que onnxruntime liberó (glibc lo retiene si no) */
    qsort(out, (size_t)n, sizeof *out, cmp_y);
    return n;
}

typedef struct {
    Car c;
    float puntaje;
} Candidato;

/* Signos de puntuación (también las formas verticales): su caja es de celda completa aunque el
 * dibujo ocupe la mitad, así que pisan al carácter de al lado («「音» perdía el 音). */
static int es_puntuacion(uint32_t c)
{
    return (c >= 0x21 && c <= 0x2F) || (c >= 0x3A && c <= 0x40) || (c >= 0x5B && c <= 0x60) || (c >= 0x7B && c <= 0x7E) ||
           (c >= 0x2010 && c <= 0x206F) || (c >= 0x3000 && c <= 0x303F) || (c >= 0xFE10 && c <= 0xFE1F) ||
           (c >= 0xFE30 && c <= 0xFE4F) || (c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) ||
           (c >= 0xFF3B && c <= 0xFF40) || (c >= 0xFF5B && c <= 0xFF65) || c == 0x30FB; /* ・ */
}

static int cmp_puntaje(const void *a, const void *b)
{
    float x = ((const Candidato *)a)->puntaje, y = ((const Candidato *)b)->puntaje;
    return (y > x) - (y < x);
}
static int cmp_x(const void *a, const void *b) { return ((const Car *)a)->x0 - ((const Car *)b)->x0; }
static int cmp_yc(const void *a, const void *b) { return ((const Car *)a)->y0 - ((const Car *)b)->y0; }

/* Pares que el modelo suele devolver al revés (lista de meikiocr). */
static const char *const PARES[][2] = {{"儡傀", "傀儡"}, {"談冗", "冗談"}, {"汰淘", "淘汰"}, {"沱滂", "滂沱"},
                                       {"攣痙", "痙攣"}, {"酊酩", "酩酊"}, {"麭麺", "麺麭"}, {"哭慟", "慟哭"}};

static uint32_t cp_de(const char *s, int i) /* i-ésimo carácter (todos de 3 bytes en esta lista) */
{
    const unsigned char *u = (const unsigned char *)s + 3 * i;
    return ((uint32_t)(u[0] & 0x0F) << 12) | ((uint32_t)(u[1] & 0x3F) << 6) | (u[2] & 0x3F);
}

#define MAX_CAND 256

/*
 * Corre el reconocimiento sobre el recorte (cx, cy, cw, ch) ya escalado a dw x dh dentro del
 * tensor tw x th, y agrega a cand los caracteres con su caja en coordenadas de la imagen.
 */
static int tramo(Ocr *o, OrtSession *s, float *tensor, int tw, int th, int nslots, int cx, int cy, int cw, int ch,
                 int dw, int dh, Candidato *cand, int *nc)
{
    static const char *const salidas_rec[3] = {"char_codes", "boxes", "scores"};
    OrtValue *sal[3];
    if (correr(o, s, tensor, tw, th, tw, th, salidas_rec, sal)) return -1;
    int32_t *cods = NULL;
    float *cajas = NULL, *puntajes = NULL;
    OrtStatus *e = ort->GetTensorMutableData(sal[0], (void **)&cods);
    if (!e) e = ort->GetTensorMutableData(sal[1], (void **)&cajas);
    if (!e) e = ort->GetTensorMutableData(sal[2], (void **)&puntajes);
    if (e) {
        fprintf(stderr, "onnxruntime: %s\n", ort->GetErrorMessage(e));
        ort->ReleaseStatus(e);
        for (int k = 0; k < 3; k++) ort->ReleaseValue(sal[k]);
        return -1;
    }
    for (int i = 0; i < nslots && *nc < MAX_CAND; i++) {
        if (puntajes[i] < UMBRAL_REC) continue;
        float *b = cajas + 4 * i, rx1 = b[0], ry1 = b[1], rx2 = b[2], ry2 = b[3];
        if (rx1 >= (float)dw || ry1 >= (float)dh) continue; /* cae en el relleno */
        rx1 = fminf(fmaxf(rx1, 0), (float)dw);
        rx2 = fminf(fmaxf(rx2, 0), (float)dw);
        ry1 = fminf(fmaxf(ry1, 0), (float)dh);
        ry2 = fminf(fmaxf(ry2, 0), (float)dh);
        if (rx2 <= rx1 || ry2 <= ry1) continue;
        Candidato *c = &cand[(*nc)++];
        c->c.cp = (uint32_t)cods[i];
        c->c.x0 = cx + (int)(rx1 / (float)dw * (float)cw);
        c->c.x1 = cx + (int)(rx2 / (float)dw * (float)cw);
        c->c.y0 = cy + (int)(ry1 / (float)dh * (float)ch);
        c->c.y1 = cy + (int)(ry2 / (float)dh * (float)ch);
        c->puntaje = puntajes[i];
    }
    for (int k = 0; k < 3; k++) ort->ReleaseValue(sal[k]);
    return 0;
}

int ocr_reconocer(Ocr *o, const Imagen *im, Linea *l)
{
    if (o->mida) return mida_reconocer(o->mida, im, l);
    int cw = l->x1 - l->x0, ch = l->y1 - l->y0;
    l->reconocida = 1; /* aunque falle: no reintentar 60 veces por segundo */
    l->ncar = 0;
    if (!im || !im->rgb || cw < 1 || ch < 1) return -1;
    static Candidato cand[MAX_CAND];
    int nc = 0;

    if (!l->vertical) {
        /* Alto 32 manteniendo proporción; si se pasa de 960 de ancho, se achica todo. */
        int nh = REC_H, nw = (int)lroundf((float)cw * (float)REC_H / (float)ch);
        if (nw > REC_W) {
            nh = (int)lroundf((float)nh * (float)REC_W / (float)nw);
            nw = REC_W;
        }
        if (nw < 1 || nh < 1) return -1;
        a_tensor(im, l->x0, l->y0, cw, ch, nw, nh, o->tensor_rec, REC_W, REC_H);
        if (tramo(o, o->rec, o->tensor_rec, REC_W, REC_H, REC_N, l->x0, l->y0, cw, ch, nw, nh, cand, &nc)) return -1;
    } else {
        if (!o->vrec) return -1;
        /* Ancho 32; si la columna escalada no entra en 480 de alto, se parte en tramos de 420 que se
         * pisan 64 (los caracteres repetidos en la pisada los saca la supresión de abajo). */
        float esc = (float)VREC_W / (float)cw, alto = (float)ch * esc;
        float tramo_orig = (float)ch, paso = 0;
        int max_h = VREC_H;
        if (alto > VREC_H) {
            max_h = VREC_TRAMO;
            tramo_orig = VREC_TRAMO / esc;
            paso = (VREC_TRAMO - VREC_PISADA) / esc;
        }
        float inicios[64];
        int ni = 0;
        if (paso > 0) {
            for (float y = (float)l->y0; y + tramo_orig < (float)l->y1 && ni < 63; y += paso) inicios[ni++] = y;
            float ultimo = (float)l->y1 - tramo_orig;
            if (!ni || ultimo > inicios[ni - 1] + 1.0f) inicios[ni++] = ultimo;
        } else {
            inicios[ni++] = (float)l->y0;
        }
        for (int t = 0; t < ni; t++) {
            int sy1 = (int)lroundf(inicios[t]), sy2 = (int)lroundf(inicios[t] + tramo_orig);
            if (sy1 < l->y0) sy1 = l->y0;
            if (sy2 > l->y1) sy2 = l->y1;
            int sh = sy2 - sy1, nh = (int)lroundf((float)sh * esc);
            if (nh > max_h) nh = max_h;
            if (sh < 1 || nh < 1) continue;
            a_tensor(im, l->x0, sy1, cw, sh, VREC_W, nh, o->tensor_vrec, VREC_W, VREC_H);
            if (tramo(o, o->vrec, o->tensor_vrec, VREC_W, VREC_H, VREC_N, l->x0, sy1, cw, sh, VREC_W, nh, cand, &nc))
                return -1;
        }
    }
    malloc_trim(0);

    /* Supresión de solapamientos: de mayor a menor confianza, se descarta lo que pise más del
     * 30% de algo ya aceptado, sobre el eje de lectura (x en horizontal, y en vertical); entre un
     * signo y una letra, solo si están casi en el mismo lugar. */
    qsort(cand, (size_t)nc, sizeof *cand, cmp_puntaje);
    int v = l->vertical;
    for (int i = 0; i < nc && l->ncar < OCR_MAX_CARS; i++) {
        const Car *c = &cand[i].c;
        int c0 = v ? c->y0 : c->x0, c1 = v ? c->y1 : c->x1, pisa = 0;
        for (int j = 0; j < l->ncar && !pisa; j++) {
            const Car *a = &l->car[j];
            int a0 = v ? a->y0 : a->x0, a1 = v ? a->y1 : a->x1;
            if (c0 >= a1 || a0 >= c1) continue;
            float inter = (float)((c1 < a1 ? c1 : a1) - (c0 > a0 ? c0 : a0));
            float menor = fminf((float)(c1 - c0), (float)(a1 - a0)) + 1e-6f;
            pisa = inter / menor > (es_puntuacion(c->cp) != es_puntuacion(a->cp) ? SOLAPE_PUNT : SOLAPE);
        }
        if (!pisa) l->car[l->ncar++] = *c;
    }
    qsort(l->car, (size_t)l->ncar, sizeof l->car[0], v ? cmp_yc : cmp_x);

    for (size_t p = 0; p < sizeof PARES / sizeof PARES[0]; p++)
        for (int i = 0; i + 1 < l->ncar; i++)
            if (l->car[i].cp == cp_de(PARES[p][0], 0) && l->car[i + 1].cp == cp_de(PARES[p][0], 1)) {
                l->car[i].cp = cp_de(PARES[p][1], 0);
                l->car[i + 1].cp = cp_de(PARES[p][1], 1);
            }
    return l->ncar;
}
