// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Segundo motor de OCR: detector mida (rtr46/mida) + reconocedor VOCR6 (bee-san/vita-vn-ocr), el
 * proveedor «mida + VOCR6 (local)» de meikipop (src/meikipop/ocr/providers/mida_vocr6, GPL-3.0) en C.
 * Los números y las cuentas salen de ahí: mida_detector.py (achicar a 600 000 píxeles como máximo,
 * decodificar los mapas), line_crops.py (agrandar las cajas para el reconocedor) y vocr_onnx.py
 * (preprocesado con la aritmética entera de runtime/vocr.c, CTC voraz, celdas de cada carácter).
 * Los pesos de VOCR6 son GPL-3.0 pero de uso no comercial (metadato vocr.licence del modelo).
 */
#include <json-c/json.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ocr_interno.h"

#define ort ocr_ort

#define PASO 8                 /* stride de mida y de VOCR6 */
#define MAX_PIXELES 600000     /* mida: la imagen se achica hasta esto */
#define Q 16                   /* celdas en 1/16 de píxel */

/* calibración de las celdas del horizontal: la de meikipop (la del modelo las corría ~11% a la derecha) */
static const int CAL_H[9] = {-107, 0, 183, 4, 38, 7, -4, 44, 8};

typedef struct {
    OrtSession *s;
    int alto, ancho_max, ancho_min, secciones; /* secciones: tiene la entrada head_sections */
    int ncls;
    uint32_t *cp;   /* code point de cada clase (0 = blank o vacío) */
    uint8_t *grupo; /* grupo de calibración de cada clase */
    int cal[9];
} Rec;

struct Mida {
    Ocr *o;
    OrtSession *det;
    Rec h, v; /* v.s puede faltar: sin vertical */
    float *tensor;
    size_t tensor_cap;
    uint8_t *gris, *red; /* renglón en gris (rotado si es vertical) y la entrada de VOCR */
    size_t gris_cap, red_cap;
};

#define ORTM(llamada, ret)                                                                                         \
    do {                                                                                                           \
        OrtStatus *st_ = (llamada);                                                                                \
        if (st_) {                                                                                                 \
            fprintf(stderr, "onnxruntime: %s\n", ort->GetErrorMessage(st_));                                       \
            ort->ReleaseStatus(st_);                                                                               \
            return ret;                                                                                            \
        }                                                                                                          \
    } while (0)

static void *crecer(void *p, size_t *cap, size_t n)
{
    if (n <= *cap) return p;
    void *q = realloc(p, n);
    if (q) *cap = n;
    return q;
}

/* ---------- el vocabulario y la calibración, de los metadatos del modelo ---------- */

/* 1 si la llamada falló (y suelta el error) */
static int falla(OrtStatus *st)
{
    if (st) ort->ReleaseStatus(st);
    return st != NULL;
}

static char *metadato(OrtSession *s, const char *clave)
{
    OrtModelMetadata *md = NULL;
    OrtAllocator *al = NULL;
    char *v = NULL, *copia = NULL;
    if (falla(ort->GetAllocatorWithDefaultOptions(&al)) || falla(ort->SessionGetModelMetadata(s, &md))) return NULL;
    OrtStatus *st = ort->ModelMetadataLookupCustomMetadataMap(md, al, clave, &v);
    if (st) ort->ReleaseStatus(st);
    else if (v) {
        copia = strdup(v);
        falla(ort->AllocatorFree(al, v));
    }
    ort->ReleaseModelMetadata(md);
    return copia;
}

static int en(uint32_t c, const char *lista)
{
    for (const unsigned char *p = (const unsigned char *)lista; *p;) {
        uint32_t x;
        int n = *p < 0x80 ? 1 : *p < 0xE0 ? 2 : *p < 0xF0 ? 3 : 4;
        x = n == 1 ? *p : (uint32_t)(*p & (0xFF >> (n + 1)));
        for (int i = 1; i < n; i++) x = x << 6 | (p[i] & 0x3F);
        if (x == c) return 1;
        p += n;
    }
    return 0;
}

/* eval/charbox.py group(): 0 otro, 1 cierre, 2 apertura, 3 puntos, 4 chica, 5 larga, 6 signo, 7 medio ancho */
static int grupo_de(uint32_t c)
{
    if (!c) return 0;
    if (en(c, "、。，．」』）】〉》〕｝］〙〗”’")) return 1;
    if (en(c, "「『（【〈《〔｛［〘〖“‘")) return 2;
    if (en(c, "…‥・")) return 3;
    if (en(c, "ぁぃぅぇぉっゃゅょゎゕゖァィゥェォッャュョヮヵヶㇰㇱㇲㇳㇴㇵㇶㇷㇸㇹㇺㇻㇼㇽㇾㇿ")) return 4;
    if (en(c, "ー―─～〜－")) return 5;
    if (en(c, "！？♪☆★♥♡※")) return 6;
    return c < 0x80 || (c >= 0xFF61 && c <= 0xFF9F) ? 7 : 0;
}

static int num_meta(OrtSession *s, const char *clave, int defecto)
{
    char *v = metadato(s, clave);
    int r = v ? atoi(v) : defecto;
    free(v);
    return r;
}

static int abrir_rec(Mida *m, Rec *r, const char *ruta, const int *cal)
{
    /* VOCR6 es chico: un hilo por sesión, como en meikipop, y en la CPU (en la GPU tarda más) */
    if (!(r->s = ocr_sesion(m->o, ruta, 0, 1))) return -1;
    char *k = metadato(r->s, "vocr.kind"), *voc = metadato(r->s, "vocr.vocab");
    int ok = k && !strcmp(k, "recognizer") && voc && num_meta(r->s, "vocr.format", 0) == 1;
    free(k);
    json_object *j = ok ? json_tokener_parse(voc) : NULL;
    free(voc);
    if (!j || !json_object_is_type(j, json_type_array)) {
        fprintf(stderr, "%s: no es un reconocedor VOCR\n", ruta);
        json_object_put(j);
        return -1;
    }
    r->ncls = (int)json_object_array_length(j);
    r->cp = calloc((size_t)r->ncls, sizeof *r->cp);
    r->grupo = calloc((size_t)r->ncls, 1);
    if (!r->cp || !r->grupo) {
        json_object_put(j);
        return -1;
    }
    for (int i = 0; i < r->ncls; i++) {
        const unsigned char *t = (const unsigned char *)json_object_get_string(json_object_array_get_idx(j, (size_t)i));
        if (!t || !*t) continue;
        int n = *t < 0x80 ? 1 : *t < 0xE0 ? 2 : *t < 0xF0 ? 3 : 4;
        uint32_t c = n == 1 ? *t : (uint32_t)(*t & (0xFF >> (n + 1)));
        for (int b = 1; b < n && t[b]; b++) c = c << 6 | (t[b] & 0x3F);
        r->cp[i] = c;
        r->grupo[i] = (uint8_t)(t[n] ? 0 : grupo_de(c)); /* más de un carácter: grupo 0 */
    }
    json_object_put(j);
    r->alto = num_meta(r->s, "vocr.height", 32);
    r->ancho_max = num_meta(r->s, "vocr.max_width", 1024);
    r->ancho_min = num_meta(r->s, "vocr.min_width", 8);
    if (cal) memcpy(r->cal, cal, sizeof r->cal);
    else {
        char *c = metadato(r->s, "vocr.charbox_cal");
        json_object *a = c ? json_tokener_parse(c) : NULL;
        free(c);
        for (int i = 0; i < 9; i++)
            r->cal[i] = a && json_object_is_type(a, json_type_array) && (size_t)i < json_object_array_length(a)
                            ? json_object_get_int(json_object_array_get_idx(a, (size_t)i))
                            : 0;
        json_object_put(a);
    }
    size_t n = 0;
    OrtAllocator *al = NULL;
    if (!falla(ort->GetAllocatorWithDefaultOptions(&al)) && !falla(ort->SessionGetInputCount(r->s, &n)))
        for (size_t i = 0; i < n; i++) {
            char *nom = NULL;
            if (falla(ort->SessionGetInputName(r->s, i, al, &nom))) continue;
            if (!strcmp(nom, "head_sections")) r->secciones = 1;
            falla(ort->AllocatorFree(al, nom));
        }
    return 0;
}

static void cerrar_rec(Rec *r)
{
    if (r->s) ort->ReleaseSession(r->s);
    free(r->cp);
    free(r->grupo);
    memset(r, 0, sizeof *r);
}

Mida *mida_abrir(Ocr *o, const char *det, const char *rec, const char *vrec)
{
    Mida *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->o = o;
    if (!(m->det = ocr_sesion(o, det, 1, -1)) || abrir_rec(m, &m->h, rec, CAL_H)) {
        mida_cerrar(m);
        return NULL;
    }
    if (vrec && abrir_rec(m, &m->v, vrec, NULL)) {
        cerrar_rec(&m->v);
        fprintf(stderr, "sin modelo vertical de VOCR6: solo se lee texto horizontal\n");
    }
    return m;
}

void mida_cerrar(Mida *m)
{
    if (!m) return;
    if (m->det) ort->ReleaseSession(m->det);
    cerrar_rec(&m->h);
    cerrar_rec(&m->v);
    free(m->tensor);
    free(m->gris);
    free(m->red);
    free(m);
}

/* ---------- detección ---------- */

/* cv2.resize(INTER_AREA) para achicar: cada píxel nuevo es el promedio de lo que tapa del original,
 * con las celdas parciales pesadas por lo que tapan (computeResizeAreaTab de OpenCV). */
typedef struct {
    int de, a;
    float peso;
} Tramo;

static int tabla_area(int src, int dst, Tramo *t)
{
    double esc = (double)src / dst;
    int n = 0;
    for (int d = 0; d < dst; d++) {
        double f1 = d * esc, f2 = f1 + esc, celda = fmin(esc, src - f1);
        int s1 = (int)ceil(f1), s2 = (int)floor(f2);
        if (s2 > src - 1) s2 = src - 1;
        if (s1 > s2) s1 = s2;
        if (s1 - f1 > 1e-3) t[n++] = (Tramo){s1 - 1, d, (float)((s1 - f1) / celda)};
        for (int s = s1; s < s2; s++) t[n++] = (Tramo){s, d, (float)(1.0 / celda)};
        if (f2 - s2 > 1e-3) t[n++] = (Tramo){s2, d, (float)(fmin(fmin(f2 - s2, 1.0), celda) / celda)};
    }
    return n;
}

/* Los tramos de tabla_area agrupados por píxel destino: desde qué píxel de origen y hasta 4 pesos. */
#define MAXP 8 /* achicar hasta ~7 veces: un monitor 8K entero a 600 000 píxeles */
typedef struct {
    int de, n;
    float p[MAXP];
} Celda;

static int celdas(const Tramo *t, int nt, int dst, Celda *c)
{
    memset(c, 0, sizeof(Celda) * (size_t)dst);
    for (int i = 0; i < nt; i++) {
        Celda *x = &c[t[i].a];
        if (!x->n) x->de = t[i].de;
        int k = t[i].de - x->de;
        if (k < 0 || k >= MAXP) return -1;
        x->p[k] = t[i].peso;
        if (k + 1 > x->n) x->n = k + 1;
    }
    return 0;
}

/* Una fila del original achicada a lo ancho (3 canales intercalados); f: la fila pasada a float. */
static void fila_area(const uint8_t *s, int w, const Celda *cx, int nw, float *f, float *o)
{
    for (int i = 0; i < 3 * w; i++) f[i] = s[i];
    for (int x = 0; x < nw; x++) {
        const Celda *c = &cx[x];
        const float *p = f + (size_t)c->de * 3;
        float r = 0, g = 0, b = 0;
        for (int k = 0; k < c->n; k++, p += 3) r += p[0] * c->p[k], g += p[1] * c->p[k], b += p[2] * c->p[k];
        o[x * 3] = r, o[x * 3 + 1] = g, o[x * 3 + 2] = b;
    }
}

/* La imagen (achicada si hace falta) al tensor NCHW RGB en [0,1]. */
static int a_tensor_det(Mida *m, const Imagen *im, int nw, int nh)
{
    size_t plano = (size_t)nw * (size_t)nh;
    float *t = crecer(m->tensor, &m->tensor_cap, plano * 3 * sizeof(float));
    if (!t) return -1;
    m->tensor = t;
    static float div255[256]; /* v / 255 sin dividir */
    if (!div255[255])
        for (int i = 0; i < 256; i++) div255[i] = (float)i / 255.f;
    if (nw == im->w && nh == im->h) {
        for (size_t i = 0; i < plano; i++)
            for (int c = 0; c < 3; c++) t[(size_t)c * plano + i] = div255[im->rgb[i * 3 + (size_t)c]];
        return 0;
    }
    Tramo *tx = malloc(sizeof(Tramo) * ((size_t)im->w + (size_t)nw * 2 + 2));
    Tramo *ty = malloc(sizeof(Tramo) * ((size_t)im->h + (size_t)nh * 2 + 2));
    Celda *cx = malloc(sizeof(Celda) * (size_t)nw);
    float *fila = malloc(sizeof(float) * 3 * (size_t)nw * 2), *suma = malloc(sizeof(float) * 3 * (size_t)nw);
    float *orig = malloc(sizeof(float) * 3 * (size_t)im->w);
    int ok = tx && ty && cx && fila && suma && orig;
    int nty = 0;
    if (ok) {
        nty = tabla_area(im->h, nh, ty);
        ok = !celdas(tx, tabla_area(im->w, nw, tx), nw, cx);
    }
    if (!ok) {
        free(tx), free(ty), free(cx), free(fila), free(suma), free(orig);
        return -1;
    }
    /* cada fila del original se achica una vez: la que comparten dos filas destino queda guardada */
    float *hecha[2] = {fila, fila + 3 * (size_t)nw};
    int de[2] = {-1, -1}, turno = 0, k = 0;
    for (int dy = 0; dy < nh; dy++) {
        memset(suma, 0, sizeof(float) * 3 * (size_t)nw);
        for (; k < nty && ty[k].a == dy; k++) {
            int sy = ty[k].de, j = de[0] == sy ? 0 : de[1] == sy ? 1 : -1;
            if (j < 0) {
                j = turno, turno ^= 1, de[j] = sy;
                fila_area(im->rgb + (size_t)sy * (size_t)im->w * 3, im->w, cx, nw, orig, hecha[j]);
            }
            const float *f = hecha[j];
            float p = ty[k].peso;
            for (int i = 0; i < 3 * nw; i++) suma[i] += f[i] * p;
        }
        /* saturate_cast<uchar>: redondeo al par sumando y restando 2^23 (0 <= v < 2^23) */
        for (int c = 0; c < 3; c++) {
            float *o = t + (size_t)c * plano + (size_t)dy * (size_t)nw;
            for (int x = 0; x < nw; x++) {
                float v = suma[x * 3 + c];
                o[x] = div255[v <= 0 ? 0 : v >= 255 ? 255 : (int)((v + 0x1p23f) - 0x1p23f)];
            }
        }
    }
    free(tx), free(ty), free(cx), free(fila), free(suma), free(orig);
    return 0;
}

static double sigm(double x) { return 1.0 / (1.0 + exp(-x)); }

static int raiz(int *p, int i)
{
    while (p[i] != i) i = p[i] = p[p[i]];
    return i;
}

typedef struct {
    double x0, y0, x1, y1, conf;
    int vertical, orden;
} Caja;

static int cmp_conf(const void *a, const void *b)
{
    const Caja *x = a, *y = b;
    if (x->conf != y->conf) return x->conf < y->conf ? 1 : -1;
    return x->orden - y->orden; /* estable, como el sort de Python */
}

static int cmp_y0(const void *a, const void *b) { return ((const Linea *)a)->y0 - ((const Linea *)b)->y0; }

int mida_detectar(Mida *m, const Imagen *im, Linea *out, int max)
{
    if (!im || !im->rgb || im->w < 1 || im->h < 1) return 0;
    int nw = im->w, nh = im->h;
    if ((long)nw * nh > MAX_PIXELES) { /* target_size() */
        double f = sqrt((double)MAX_PIXELES / ((double)nw * nh));
        nw = (int)(nw * f), nh = (int)(nh * f);
        if (nw < 1) nw = 1;
        if (nh < 1) nh = 1;
        while ((long)nw * nh > MAX_PIXELES && (nw > 1 || nh > 1)) {
            if (nw >= nh && nw > 1) nw--;
            else if (nh > 1) nh--;
        }
    }
    if (a_tensor_det(m, im, nw, nh)) return 0;
    int64_t forma[4] = {1, 3, nh, nw};
    OrtValue *ent = NULL, *sal = NULL;
    ORTM(ort->CreateTensorWithDataAsOrtValue(ocr_mem(m->o), m->tensor, sizeof(float) * 3 * (size_t)nw * (size_t)nh,
                                             forma, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &ent),
         0);
    const char *ne[] = {"images"}, *ns[] = {"maps"};
    OrtStatus *st = ort->Run(m->det, NULL, ne, (const OrtValue *const *)&ent, 1, ns, 1, &sal);
    ort->ReleaseValue(ent);
    ORTM(st, 0);
    OrtTensorTypeAndShapeInfo *info = NULL;
    int64_t dims[4] = {0};
    float *mapas = NULL;
    st = ort->GetTensorTypeAndShape(sal, &info);
    if (!st) st = ort->GetDimensions(info, dims, 4);
    if (info) ort->ReleaseTensorTypeAndShapeInfo(info);
    if (!st) st = ort->GetTensorMutableData(sal, (void **)&mapas);
    if (st) {
        ort->ReleaseValue(sal);
        ORTM(st, 0);
    }
    int gh = (int)dims[2], gw = (int)dims[3], n = gh * gw;
    const float *K = mapas, *O = mapas + n, *A1 = mapas + 2 * n, *A2 = mapas + 3 * n;

    /* componentes 4-conexas de K > 0.5 (sigmoide), numeradas en el orden de lectura */
    int *padre = malloc(sizeof(int) * (size_t)n), *id = malloc(sizeof(int) * (size_t)n);
    if (!padre || !id) {
        free(padre), free(id);
        ort->ReleaseValue(sal);
        return 0;
    }
    for (int i = 0; i < n; i++) padre[i] = sigm(K[i]) > 0.5 ? i : -1;
    for (int r = 0; r < gh; r++)
        for (int c = 0; c < gw; c++) {
            int i = r * gw + c;
            if (padre[i] < 0) continue;
            if (c > 0 && padre[i - 1] >= 0) {
                int a = raiz(padre, i - 1), b = raiz(padre, i);
                if (a != b) padre[a > b ? a : b] = a < b ? a : b;
            }
            if (r > 0 && padre[i - gw] >= 0) {
                int a = raiz(padre, i - gw), b = raiz(padre, i);
                if (a != b) padre[a > b ? a : b] = a < b ? a : b;
            }
        }
    int ncomp = 0;
    for (int i = 0; i < n; i++) id[i] = padre[i] >= 0 && raiz(padre, i) == i ? ncomp++ : -1;
    typedef struct {
        double cnt, conf, vert, near, far;
        int lo, hi;
    } Acum;
    Acum *a = calloc((size_t)(ncomp ? ncomp : 1), sizeof *a);
    Caja *cajas = malloc(sizeof(Caja) * (size_t)(ncomp ? ncomp : 1));
    int nl = 0;
    if (a && cajas) {
        for (int i = 0; i < n; i++)
            if (padre[i] >= 0) {
                Acum *x = &a[id[raiz(padre, i)]];
                x->cnt++;
                x->conf += sigm(K[i]);
                x->vert += sigm(O[i]);
            }
        for (int k = 0; k < ncomp; k++) a[k].lo = 1 << 30, a[k].hi = -1;
        for (int i = 0; i < n; i++)
            if (padre[i] >= 0) {
                Acum *x = &a[id[raiz(padre, i)]];
                int r = i / gw, c = i % gw, v = x->vert / x->cnt > 0.5;
                int ai = v ? c : r, al = v ? r : c;
                double cc = PASO * ai + (PASO - 1) / 2.0;
                x->near += cc - (double)A1[i] * PASO;
                x->far += cc + (double)A2[i] * PASO;
                if (al < x->lo) x->lo = al;
                if (al > x->hi) x->hi = al;
            }
        for (int k = 0; k < ncomp; k++) {
            Acum *x = &a[k];
            double conf = x->conf / x->cnt, near = x->near / x->cnt, far = x->far / x->cnt;
            int v = x->vert / x->cnt > 0.5;
            if (x->cnt < 2 || conf < 0.5 || far - near < 2.0) continue;
            double lo = PASO * (double)x->lo, hi = PASO * (double)(x->hi + 1);
            Caja b = v ? (Caja){near, lo, far, hi, conf, 1, k} : (Caja){lo, near, hi, far, conf, 0, k};
            b.x0 = fmax(0, b.x0), b.y0 = fmax(0, b.y0), b.x1 = fmin(nw, b.x1), b.y1 = fmin(nh, b.y1);
            if (b.x1 <= b.x0 || b.y1 <= b.y0) continue;
            cajas[nl++] = b;
        }
        qsort(cajas, (size_t)nl, sizeof *cajas, cmp_conf);
        if (nl > 256) nl = 256;
    }
    free(padre), free(id), free(a);
    ort->ReleaseValue(sal);

    /* de vuelta a la imagen y agrandadas como para el reconocedor (make_crop con DEFAULT_H / DEFAULT_V) */
    double sx = (double)nw / im->w, sy = (double)nh / im->h;
    int r = 0;
    for (int i = 0; i < nl && r < max; i++) {
        Caja b = cajas[i];
        double x0 = b.x0 / sx, y0 = b.y0 / sy, x1 = b.x1 / sx, y1 = b.y1 / sy;
        double largo = b.vertical ? y1 - y0 : x1 - x0, grosor = b.vertical ? x1 - x0 : y1 - y0;
        if (b.conf < 0.5 || largo < 12.0 || grosor < 4.0) continue;
        if (b.vertical && !m->v.s) continue;
        if (b.vertical) {
            double punta = 0.15 * grosor + 4.0, costado = 0.2 * grosor;
            x0 = x0 - costado + 2.0, x1 = x1 + costado + 2.0, y0 -= punta, y1 += punta;
        } else {
            double punta = 0.4 * grosor + 4.0;
            x0 -= punta, x1 += punta;
        }
        Linea *l = &out[r];
        memset(l, 0, sizeof *l);
        l->x0 = (int)fmax(0, floor(x0)), l->y0 = (int)fmax(0, floor(y0));
        l->x1 = (int)fmin(im->w, ceil(x1)), l->y1 = (int)fmin(im->h, ceil(y1));
        l->vertical = b.vertical;
        if (l->x1 > l->x0 && l->y1 > l->y0) r++;
    }
    free(cajas);
    qsort(out, (size_t)r, sizeof *out, cmp_y0);
    return r;
}

/* ---------- reconocimiento ---------- */

/* row_table / col_coef de runtime/vocr.c: índice de origen y fracción, con las cuentas de OpenCV */
static void coef(int nout, int nin, int i, int64_t *s, float *f)
{
    double esc = 1.0 / ((double)nout / (double)nin);
    float ff = (float)((i + 0.5) * esc - 0.5);
    int64_t ss = (int64_t)ff;
    if ((float)ss > ff) ss--;
    *s = ss;
    *f = ff - (float)ss;
}

static int64_t par(float v) { return (int64_t)rintf(v); } /* cvRound: mitades al par */

/* resized_width(): round(w * alto / h), mitades al par, entre min y max */
static int ancho_red(int w, int h, const Rec *r)
{
    int64_t num = (int64_t)w * r->alto, q = (2 * num + h) / (2 * (int64_t)h);
    if ((2 * num + h) % (2 * (int64_t)h) == 0 && (q & 1)) q--;
    return (int)(q < r->ancho_min ? r->ancho_min : q > r->ancho_max ? r->ancho_max : q);
}

/* line_dark(): ¿la letra es más oscura que el fondo? */
static int oscura(const uint8_t *g, int w, int h)
{
    int nb = 2 * w + 2 * h, hist[256] = {0}, bh[256] = {0};
    for (int x = 0; x < w; x++) bh[g[x]]++, bh[g[(size_t)(h - 1) * w + x]]++;
    for (int y = 0; y < h; y++) bh[g[(size_t)y * w]]++, bh[g[(size_t)y * w + w - 1]]++;
    int bg = 0;
    for (int acc = 0; bg < 256; bg++)
        if ((acc += bh[bg]) > nb / 2) break;
    long npx = (long)w * h;
    for (long i = 0; i < npx; i++) hist[g[i]]++;
    long acc = 0, lim_lo = npx * 2 / 100, lim_hi = npx * 98 / 100;
    int lo = -1, hi = -1;
    for (int v = 0; v < 256; v++) {
        acc += hist[v];
        if (lo < 0 && acc >= lim_lo) lo = v;
        if (hi < 0 && acc >= lim_hi) hi = v;
    }
    int d = (hi - lo) / 4 > 16 ? (hi - lo) / 4 : 16;
    long os = 0, cl = 0;
    for (int v = 0; v < 256; v++) {
        if (v < bg - d) os += hist[v];
        if (v > bg + d) cl += hist[v];
    }
    return os > 8 * cl;
}

static int64_t div_red(int64_t a, int64_t b) { return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b); }

static int cmp_i64(const void *a, const void *b)
{
    int64_t x = *(const int64_t *)a, y = *(const int64_t *)b;
    return x < y ? -1 : x > y;
}

int mida_reconocer(Mida *m, const Imagen *im, Linea *l)
{
    l->reconocida = 1;
    l->ncar = 0;
    int cw = l->x1 - l->x0, ch = l->y1 - l->y0;
    Rec *r = l->vertical ? &m->v : &m->h;
    if (!im || !im->rgb || cw < 1 || ch < 1 || !r->s) return -1;
    /* el renglón en gris; las columnas giradas 90° a la izquierda (np.rot90): arriba queda a la izquierda */
    int w = l->vertical ? ch : cw, h = l->vertical ? cw : ch;
    uint8_t *g = crecer(m->gris, &m->gris_cap, (size_t)w * (size_t)h);
    if (!g) return -1;
    m->gris = g;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int sx = l->vertical ? l->x0 + (cw - 1 - y) : l->x0 + x, sy = l->vertical ? l->y0 + x : l->y0 + y;
            const uint8_t *p = im->rgb + ((size_t)sy * (size_t)im->w + (size_t)sx) * 3;
            g[(size_t)y * w + x] = (uint8_t)((77 * p[0] + 150 * p[1] + 29 * p[2]) >> 8);
        }
    if (oscura(g, w, h))
        for (size_t i = 0; i < (size_t)w * h; i++) g[i] = (uint8_t)(255 - g[i]);

    /* preprocess(): al alto del modelo con el bilineal entero de vocr.c; relleno a múltiplo de 8
     * repitiendo la última columna */
    int nw = ancho_red(w, h, r), pad = (nw + PASO - 1) / PASO * PASO, alto = r->alto;
    uint8_t *red = crecer(m->red, &m->red_cap, (size_t)alto * (size_t)pad);
    if (!red) return -1;
    m->red = red;
    int64_t sxs[1024 + PASO], s1s[1024 + PASO], a0s[1024 + PASO], a1s[1024 + PASO];
    if (pad > 1024 + PASO) return -1;
    for (int x = 0; x < nw; x++) {
        int64_t s;
        float f;
        coef(nw, w, x, &s, &f);
        if (s < 0) f = 0, s = 0;
        if (s >= w - 1) f = 0, s = w - 1;
        sxs[x] = s;
        s1s[x] = s + 1 < w ? s + 1 : s;
        a0s[x] = par((1.0f - f) * 2048.0f);
        a1s[x] = par(f * 2048.0f);
    }
    for (int y = 0; y < alto; y++) {
        int64_t s;
        float f;
        coef(alto, h, y, &s, &f);
        int64_t r0 = s < 0 ? 0 : s > h - 1 ? h - 1 : s, r1 = s + 1 < 0 ? 0 : s + 1 > h - 1 ? h - 1 : s + 1;
        int64_t b0 = par((1.0f - f) * 2048.0f), b1 = par(f * 2048.0f);
        const uint8_t *p0 = g + r0 * w, *p1 = g + r1 * w;
        for (int x = 0; x < pad; x++) {
            int c = x < nw ? x : nw - 1;
            int64_t h0 = p0[sxs[c]] * a0s[c] + p0[s1s[c]] * a1s[c], h1 = p1[sxs[c]] * a0s[c] + p1[s1s[c]] * a1s[c];
            red[(size_t)y * pad + x] = (uint8_t)((((b0 * (h0 >> 4)) >> 16) + ((b1 * (h1 >> 4)) >> 16) + 2) >> 2);
        }
    }

    int64_t forma[4] = {1, 1, alto, pad};
    OrtValue *ent[2] = {NULL, NULL}, *sal = NULL;
    bool si = true;
    ORTM(ort->CreateTensorWithDataAsOrtValue(ocr_mem(m->o), red, (size_t)alto * pad, forma, 4,
                                             ONNX_TENSOR_ELEMENT_DATA_TYPE_UINT8, &ent[0]),
         -1);
    OrtStatus *st = r->secciones ? ort->CreateTensorWithDataAsOrtValue(ocr_mem(m->o), &si, sizeof si, NULL, 0,
                                                                     ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL, &ent[1])
                                 : NULL;
    const char *ne[] = {"grey", "head_sections"}, *ns[] = {"best"};
    if (!st) st = ort->Run(r->s, NULL, ne, (const OrtValue *const *)ent, r->secciones ? 2 : 1, ns, 1, &sal);
    for (int i = 0; i < 2; i++)
        if (ent[i]) ort->ReleaseValue(ent[i]);
    ORTM(st, -1);
    OrtTensorTypeAndShapeInfo *info = NULL;
    size_t nf = 0;
    int64_t *mejor = NULL;
    st = ort->GetTensorTypeAndShape(sal, &info);
    if (!st) st = ort->GetTensorShapeElementCount(info, &nf);
    if (info) ort->ReleaseTensorTypeAndShapeInfo(info);
    if (!st) st = ort->GetTensorMutableData(sal, (void **)&mejor);
    if (st) {
        ort->ReleaseValue(sal);
        ORTM(st, -1);
    }

    /* spans(): CTC voraz, cada carácter con sus cuadros f0..f1 */
    int64_t cls[OCR_MAX_CARS], f0[OCR_MAX_CARS], f1[OCR_MAX_CARS];
    int ns_ = 0;
    int64_t ult = 0;
    for (size_t t = 0; t < nf; t++) {
        int64_t c = mejor[t];
        if (c > 0 && c < r->ncls && c != ult && ns_ < OCR_MAX_CARS) cls[ns_] = c, f0[ns_] = f1[ns_] = (int64_t)t, ns_++;
        else if (c > 0 && c == ult && ns_) f1[ns_ - 1] = (int64_t)t;
        ult = c;
    }
    ort->ReleaseValue(sal);
    if (!ns_) return 0;

    /* cells(): el centro de cada carácter (en 1/16 de píxel del renglón) y la celda hasta la mitad
     * de camino a los vecinos */
    int64_t c[OCR_MAX_CARS], d[OCR_MAX_CARS];
    for (int i = 0; i < ns_; i++) {
        int64_t v = (int64_t)Q * PASO * (f0[i] + f1[i] + 1) / 2 + r->cal[0] + r->cal[1 + r->grupo[cls[i]]];
        v = div_red(v * w, nw);
        c[i] = v < 0 ? 0 : v > (int64_t)w * Q ? (int64_t)w * Q : v;
    }
    for (int i = 0; i + 1 < ns_; i++) d[i] = c[i + 1] - c[i];
    qsort(d, (size_t)(ns_ - 1), sizeof *d, cmp_i64);
    int64_t paso = ns_ > 1 ? d[(ns_ - 2) / 2] : (int64_t)h * Q;
    if (paso <= 0) paso = (int64_t)h * Q;
    for (int i = 0; i < ns_; i++) {
        int64_t lo = i ? div_red(c[i - 1] + c[i], 2) : (c[0] - paso / 2 > 0 ? c[0] - paso / 2 : 0);
        int64_t hi = i + 1 < ns_ ? div_red(c[i] + c[i + 1], 2)
                                 : (c[i] + paso / 2 < (int64_t)w * Q ? c[i] + paso / 2 : (int64_t)w * Q);
        if (hi < lo) hi = lo;
        Car *k = &l->car[l->ncar++];
        k->cp = r->cp[cls[i]];
        float a = (float)lo / Q, b = (float)hi / Q;
        if (l->vertical) k->x0 = l->x0, k->x1 = l->x1, k->y0 = l->y0 + (int)lroundf(a), k->y1 = l->y0 + (int)lroundf(b);
        else k->x0 = l->x0 + (int)lroundf(a), k->x1 = l->x0 + (int)lroundf(b), k->y0 = l->y0, k->y1 = l->y1;
    }
    return l->ncar;
}

void mida_calentar(Mida *m)
{
    Imagen im = {960, 544, calloc((size_t)960 * 544 * 3, 1)};
    if (!im.rgb) return;
    static Linea l[4];
    mida_detectar(m, &im, l, 4);
    Linea a = {.x0 = 0, .y0 = 0, .x1 = 400, .y1 = 40};
    mida_reconocer(m, &im, &a);
    if (m->v.s) {
        Linea b = {.x0 = 0, .y0 = 0, .x1 = 40, .y1 = 400, .vertical = 1};
        mida_reconocer(m, &im, &b);
    }
    free(im.rgb);
}
