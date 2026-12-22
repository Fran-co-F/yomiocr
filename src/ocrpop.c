// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * yomiocr: popup de diccionario sobre cualquier cosa en pantalla, como meikipop, en C.
 *
 * La tecla para buscar es Shift salvo que se elija otra (Ctrl, Alt o un botón lateral del mouse).
 *   Tecla apretada  -> captura el monitor (screencopy), detecta líneas (OCR), y mientras la mantenés
 *                      busca la palabra bajo el mouse y muestra el popup al lado.
 *   Soltar la tecla -> el popup queda quieto y se vuelve clickeable: "＋ Anki" agrega la nota,
 *                      "✓ Anki" abre las que ya tenés; la rueda pasa entradas. Se cierra al alejar
 *                      el mouse, o solo tras unos segundos si no entrás (aj.cerrar_seg).
 *
 * Un solo hilo: plat_esperar() (en Linux, poll sobre Wayland, evdev y timers) y un timer de 60 Hz
 * que solo corre mientras hay algo que seguir. En reposo no consume CPU, y tras unos minutos sin
 * buscar descarga los modelos de OCR (vuelven a cargarse, ~0.3 s, en la próxima búsqueda).
 *
 *   yomiocr -c      -> la ventana de configuración.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <getopt.h>
#include <libgen.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "actualizar.h"
#include "ajustes.h"
#include "anki.h"
#include "buscar.h"
#include "diccionarios.h"
#include "juego.h"
#include "ocr.h"
#include "plat.h"
#include "popup_ui.h"
#include "tema.h"
#include "texto.h"
#include "utf8.h"

/* ---------- aspecto ---------- */

/* Tamaños, ancho, etc. vienen de ajustes.c (aj); acá solo lo que se pasa por la línea de comandos. */
static struct {
    const char *fuente;
    int verbose;
} cfg = {"Noto Sans CJK JP", 0};

/* Colores: salen del tema (tema.h: yomiocr, noctalia o propio). */
#define C_FONDO tema.fondo
#define C_BORDE tema.borde
#define C_BORDE_FIJO tema.borde_fijo
#define C_TITULO tema.titulo
#define C_LECTURA tema.lectura
#define C_PROCESO tema.proceso
#define C_GLOSA tema.glosa
#define C_NOTA tema.nota
#define C_SEPARADOR tema.separador
#define C_BOTON tema.boton
#define C_BOTON_OK tema.boton_ok
#define C_BOTON_TXT tema.boton_txt
#define C_BOTON_MAL tema.boton_mal
#define C_BOTON_ENCIMA tema.boton_encima
#define C_BOTON_OK_ENCIMA tema.boton_ok_encima
#define C_AVISO tema.aviso
#define C_INFO tema.info

/* ---------- estado ---------- */

static Dic dics[MAX_DICS];      /* los activos de palabras, en orden de prioridad */
static char dnombre[MAX_DICS][64];
static int ndics;
static char dimg[MAX_DICS][PATH_MAX]; /* carpeta de imágenes de cada uno ("" si no trae) */
static Dic freqs[MAX_DICS];     /* los activos de frecuencias (JPDB...): etiquetas bajo la palabra */
static char fnombre[MAX_DICS][64];
static int nfreqs;
static long long dics_ver = -1; /* versión de la lista cargada (diccionarios.h) */
static const char *dic_fijo;    /* -d: un solo .ydx, sin la lista */
static Deconj *dc;
static Fuente *fuente;
static Ocr *ocr;             /* NULL mientras los modelos están descargados */
static char ruta_det[PATH_MAX], ruta_rec[PATH_MAX], ruta_vrec[PATH_MAX]; /* ruta_vrec vacía: sin vertical */
static int anki_on;
static char anki_msg[512];   /* último mensaje de Anki: se muestra arriba del popup */
static int anki_msg_info;    /* 1: es un aviso ("ya la tenés"), no un error */
static char juego_msg[256];  /* fuente de juego (juego.h): de dónde va a salir la nota; arriba del popup fijo */

enum { INACTIVO, ESCANEANDO, FIJO } estado;

static Imagen captura;       /* lo que lee el OCR: la zona (o el monitor entero), en resolución física */
static Imagen pantalla;      /* el monitor entero al apretar la tecla: la imagen "pantalla" de Anki */
static int pantalla_es_captura; /* sin zona: las dos son la misma imagen y pantalla queda vacía */
static int pantalla_vigente;    /* pantalla ya tiene la captura diferida de esta búsqueda (ver imagen_entera) */

/* El monitor entero de la última búsqueda: la captura misma si no hubo zona, o la diferida convertida
 * ahora (la primera vez que se pide). NULL si no hay. */
static const Imagen *imagen_entera(void)
{
    if (pantalla_es_captura) return captura.rgb ? &captura : NULL;
    if (!pantalla_vigente) {
        if (capturar_entera(&pantalla)) return captura.rgb ? &captura : NULL;
        pantalla_vigente = 1;
    }
    return &pantalla;
}
static Monitor mon;          /* monitor capturado */
static int cap_ox, cap_oy;   /* dónde empieza la captura dentro del monitor (píxeles físicos) */
static int cache_valida;     /* 1 si lineas[] corresponde a hash_ant/ox_ant/oy_ant/mon_ant */
static Linea lineas[64];
static int nlineas;

static int hit_linea = -1, hit_car = -1; /* carácter bajo el mouse */
static char texto_linea[OCR_MAX_CARS * 8 + 1]; /* el renglón y, a veces, el siguiente (ver seguir_mouse) */
static int offs[OCR_MAX_CARS + 1];        /* offset en bytes de cada carácter dentro de texto_linea */

/* Resultados de la búsqueda, y agrupados como en Yomitan: una palabra (término + lectura) con las
 * entradas de todos los diccionarios que la traen. El popup, la rueda y Anki trabajan por grupo. */
#define MAX_RES 256
#define MAX_GRUPOS 64
#define MAX_MIEMBROS 16
static Resultado res[MAX_RES];
static int nres;
typedef struct {
    int m[MAX_MIEMBROS]; /* índices en res[], en orden de prioridad */
    int n;
} Grupo;
static Grupo grupos[MAX_GRUPOS];
static int ngrupos;
/* Desplazamiento del contenido en píxeles lógicos (la rueda mueve el texto, no salta de palabra). */
static float desp;
/* Tope de alto (px lógicos) por el lugar que hay en el monitor: en pantallas chicas el popup
 * no tapa el renglón ni se sale de la pantalla, y lo que no entra se ve con la rueda. */
static int alto_tope;
static float recorte_y;    /* arriba de esto (en px del buffer) no se dibuja contenido: el aviso de Anki */

/* Blur hecho por el programa, donde el compositor no lo ofrece (Windows, compositores sin
 * ext-background-effect): lo que hay detrás del popup sale de la captura de la última búsqueda, achicado
 * y difuminado en la CPU, y va de fondo opaco con el tinte del tema encima. Es una foto: si atrás se
 * mueve algo, el fondo no lo sigue. Lo que cae fuera de la captura (zona chica) estira el borde. */
static unsigned captura_gen = 1; /* cambia con cada captura nueva */
static struct {
    int x, y, w, h;      /* popup (lógico, relativo al monitor) para el que se armó */
    unsigned gen;        /* captura de la que salió */
    uint8_t *rgba;       /* armado y todavía sin subir */
    int tw, th;
    unsigned tex;
} fondo;
static int blur_app;     /* este popup usa el fondo de arriba */
static int glifos_fijos;   /* los glifos [0, glifos_fijos) son el aviso: van sin desplazar ni recortar */
static Entrada entrada_de(int i) { return dic_entrada(&dics[res[i].dic], res[i].entrada); }
static Entrada palabra(int g) { return entrada_de(grupos[g].m[0]); } /* término y lectura del grupo */
enum { A_NADA, A_NUEVA, A_EXISTE, A_AGREGADA, A_ERROR, A_ENVIANDO };
static int anki_estado[MAX_GRUPOS];

/* res[] ya viene ordenado: cada resultado va al grupo de su término y lectura (o abre uno nuevo). */
static void agrupar(void)
{
    ngrupos = 0;
    for (int i = 0; i < nres; i++) {
        Entrada e = entrada_de(i);
        int g = 0;
        for (; g < ngrupos; g++) {
            Entrada p = palabra(g);
            if (!strcmp(p.termino, e.termino) && !strcmp(p.lectura, e.lectura)) break;
        }
        if (g == ngrupos) {
            if (ngrupos >= aj.max_resultados || ngrupos >= MAX_GRUPOS) continue;
            grupos[ngrupos++].n = 0;
        }
        if (grupos[g].n < MAX_MIEMBROS) grupos[g].m[grupos[g].n++] = i;
    }
}

static Sup popup;
static Sup marca;      /* la palabra resaltada (ver marcar) */
static int marca_viva;
static int popup_vivo, popup_x, popup_y, popup_dentro;
static Glifos glifos;
static int encima = -1; /* botón bajo el mouse */
typedef struct { float x, y, w, h; int entrada; } Boton;
static Boton botones[16];
static int nbotones;

static int prueba;
enum { T_SEGUIR, T_DESCARGA, T_CERRAR, T_PRECARGA, T_ACTUALIZAR }; /* timers */

static double ms(void) { return plat_ms(); }

/* El que sigue al mouse: 60 Hz mientras se busca; con el popup fijo solo hay que ver si el mouse se
 * alejó, y alcanza con 20 Hz (en Linux cada vuelta es un pedido a Hyprland). */
static void timer(int activo) { plat_timer(T_SEGUIR, activo ? 16 : 0, activo ? 16 : 0); }
static void timer_fijo(void) { plat_timer(T_SEGUIR, 50, 50); }

/* Cierre solo del popup fijo: corre mientras el mouse no está adentro (entrar lo para, salir lo
 * vuelve a poner). No para el que se fijó a propósito con dos toques. */
static int cierre_auto;
static void cierre(int poner) { plat_timer(T_CERRAR, poner && cierre_auto && aj.cerrar_seg > 0 ? aj.cerrar_seg * 1000 : 0, 0); }

/* ---------- modelos bajo demanda ---------- */

#ifdef _WIN32
#define PLUGIN_GPU "onnxruntime_providers_webgpu.dll"
#else
#define PLUGIN_GPU "libonnxruntime_providers_webgpu.so"
#endif
static int ocr_gpu, ocr_hilos, ocr_motor; /* con qué opciones se cargó ocr */
static int modelo_mida(const char *archivo, char *o, size_t cap);

static int motor_pedido(void) { return !strcmp(aj.motor_ocr, "mida") ? OCR_MIDA : OCR_MEIKI; }
static int opciones_cambiaron(void)
{
    return ocr_gpu != aj.ocr_gpu || ocr_hilos != aj.hilos_ocr || ocr_motor != motor_pedido();
}

static int asegurar_ocr(void)
{
    if (ocr && opciones_cambiaron()) { /* cambiaron en la configuración */
        ocr_cerrar(ocr);
        ocr = NULL;
        nlineas = 0; /* los renglones eran del otro motor: aunque la pantalla no cambie, se rehacen */
        cache_valida = 0;
    }
    if (ocr) return 0;
    double t = ms();
    char plugin[PATH_MAX];
    OcrOpciones op = {OCR_MEIKI, aj.hilos_ocr, NULL};
    if (aj.ocr_gpu) {
        if (!datos_hay(PLUGIN_GPU, plugin, sizeof plugin)) op.plugin_gpu = plugin;
        else fprintf(stderr, "OCR en la GPU: falta %s (make gpu); sigo en la CPU\n", PLUGIN_GPU);
    }
    const char *det = ruta_det, *rec = ruta_rec, *vrec = ruta_vrec[0] ? ruta_vrec : NULL;
    static char mdet[PATH_MAX], mrec[PATH_MAX], mvrec[PATH_MAX];
    if (motor_pedido() == OCR_MIDA) {
        if (modelo_mida("mida_l_alpha_v0.0.2.onnx", mdet, sizeof mdet) ||
            modelo_mida("VOCR6.2_L_fast.onnx", mrec, sizeof mrec))
            fprintf(stderr, "faltan los modelos de mida + VOCR6 (make modelos-mida): uso meikiocr hasta que se "
                            "vuelva a cambiar el motor o se reinicie\n");
        else {
            op.motor = OCR_MIDA;
            det = mdet, rec = mrec;
            vrec = modelo_mida("VOCR6_V_fast.onnx", mvrec, sizeof mvrec) ? NULL : mvrec;
        }
    }
    if (!(ocr = ocr_abrir(det, rec, vrec, &op))) return -1;
    ocr_gpu = aj.ocr_gpu;
    ocr_hilos = aj.hilos_ocr;
    ocr_motor = motor_pedido(); /* aunque haya caído en meikiocr: no reintentar en cada búsqueda */
    if (cfg.verbose) fprintf(stderr, "modelos cargados%s: %.0f ms\n", ocr_en_gpu(ocr) ? " (GPU)" : "", ms() - t);
    return 0;
}

/* Con «descargar» en nunca los modelos se cargan apenas arranca (y cuando se cambian las opciones),
 * con una corrida de prueba: así ni la primera búsqueda espera. Va por timer para no demorar el
 * arranque ni la ventana de configuración. */
static void programar_precarga(void)
{
    if (!aj.descargar_min && (!ocr || opciones_cambiaron())) plat_timer(T_PRECARGA, 1, 0);
}

static void precargar(void)
{
    if (estado != INACTIVO || aj.descargar_min) return;
    double t = ms();
    if (asegurar_ocr()) return;
    ocr_calentar(ocr);
    if (cfg.verbose) fprintf(stderr, "precarga y corrida de prueba: %.0f ms\n", ms() - t);
}

/* Reprograma la descarga: aj.descargar_min después del último uso (0 = nunca). */
static void programar_descarga(void)
{
    plat_timer(T_DESCARGA, aj.descargar_min * 60000, 0);
}

static void descargar_ocr(void)
{
    if (!ocr) return;
    if (estado != INACTIVO) { /* justo se está usando: probar de nuevo más tarde */
        programar_descarga();
        return;
    }
    ocr_cerrar(ocr);
    ocr = NULL;
    imagen_liberar(&captura);
    imagen_liberar(&pantalla);
    captura.w = captura.h = pantalla.w = pantalla.h = 0;
    pantalla_vigente = 0;
    capturar_liberar();                    /* y los buffers de captura que se guardan entre búsquedas */
    if (!popup_vivo) sup_destruir(&popup); /* y el popup guardado (ver sup_ocultar) */
    if (!marca_viva) sup_destruir(&marca);
    captura_gen++;
    nlineas = 0; /* las líneas eran de una captura vieja */
    cache_valida = 0;
    if (cfg.verbose) fprintf(stderr, "modelos descargados (%d min sin uso)\n", aj.descargar_min);
}

/* ---------- popup: composición y dibujo ---------- */

/* "past ‹ (stem) ‹ teiru ‹ passive" -> "« passive › teiru › past" */
static void proceso_legible(const char *p, char *o, size_t cap)
{
    const char *pasos[24];
    int largos[24], n = 0;
    while (*p && n < 24) {
        const char *q = strstr(p, " ‹ ");
        int l = q ? (int)(q - p) : (int)strlen(p);
        if (l && p[0] != '(') { pasos[n] = p; largos[n] = l; n++; }
        p += l + (q ? (int)strlen(" ‹ ") : 0);
    }
    o[0] = 0;
    size_t k = 0;
    for (int i = n - 1; i >= 0 && k + 1 < cap; i--) {
        int w = snprintf(o + k, cap - k, "%s%.*s", i == n - 1 ? "« " : " › ", largos[i], pasos[i]);
        if (w < 0) break;
        k += (size_t)w < cap - k ? (size_t)w : cap - k - 1;
    }
}

static const char *texto_boton(int e)
{
    switch (e) {
    case A_EXISTE: return "✓ Anki";
    case A_AGREGADA: return "✓ agregada";
    case A_ERROR: return "× reintentar";
    case A_ENVIANDO: return "enviando…";
    default: return "＋ Anki";
    }
}

static float seps[64]; /* y (en píxeles del buffer) de las líneas que separan términos */
static int nseps;

/* Compone el contenido en glifos y devuelve el alto lógico. */
/* ---------- imágenes de los diccionarios ---------- */

/* Caché: se decodifican al armar el popup (hace falta el tamaño) y pasan a textura al dibujar. */
#define MAX_IMG 48
typedef struct {
    char ruta[PATH_MAX];
    int w, h, mala; /* mala: no se pudo leer (no reintentar) */
    uint8_t *rgba;  /* hasta que se sube como textura */
    unsigned tex, uso;
} Img;
static Img imgs[MAX_IMG];
static unsigned reloj_img;
static unsigned tex_a_borrar[MAX_IMG]; /* se borran al dibujar, con el contexto GL activo */
static int ntex_a_borrar;

static Img *imagen_de(int dic, const char *rel, size_t lrel)
{
    char ruta[PATH_MAX];
    if (!dimg[dic][0]) return NULL;
    snprintf(ruta, sizeof ruta, "%s/%.*s", dimg[dic], (int)lrel, rel);
    Img *libre = &imgs[0];
    for (int i = 0; i < MAX_IMG; i++) {
        if (imgs[i].ruta[0] && !strcmp(imgs[i].ruta, ruta)) {
            imgs[i].uso = ++reloj_img;
            return imgs[i].mala ? NULL : &imgs[i];
        }
        if (imgs[i].uso < libre->uso) libre = &imgs[i]; /* la usada hace más tiempo */
    }
    if (libre->tex && ntex_a_borrar < MAX_IMG) tex_a_borrar[ntex_a_borrar++] = libre->tex;
    free(libre->rgba);
    memset(libre, 0, sizeof *libre);
    snprintf(libre->ruta, sizeof libre->ruta, "%s", ruta);
    libre->uso = ++reloj_img;
    libre->rgba = imagen_rgba_leer(ruta, 4096, &libre->w, &libre->h);
    libre->mala = !libre->rgba;
    if (libre->mala && cfg.verbose) fprintf(stderr, "imagen: no pude leer %s\n", ruta);
    return libre->mala ? NULL : libre;
}

/* Las imágenes ubicadas en el popup actual. */
typedef struct {
    Img *im;
    float x, y, w, h;
} ImgPuesta;
static ImgPuesta puestas[32];
static int npuestas;

/* Una marca de imagen de la glosa: "\x01ruta|ancho|alto|unidad\x02". Devuelve el largo de la marca. */
typedef struct {
    const char *ruta;
    size_t lruta;
    float ancho, alto; /* 0 si no viene */
    int em;
} Marca;
static size_t leer_marca(const char *p, size_t l, Marca *m)
{
    const char *fin = memchr(p, '\x02', l);
    if (p[0] != '\x01' || !fin) return 0;
    const char *c1 = memchr(p, '|', (size_t)(fin - p));
    const char *c2 = c1 ? memchr(c1 + 1, '|', (size_t)(fin - c1 - 1)) : NULL;
    const char *c3 = c2 ? memchr(c2 + 1, '|', (size_t)(fin - c2 - 1)) : NULL;
    if (!c3) return (size_t)(fin - p) + 1; /* marca rota: se saltea */
    m->ruta = p + 1;
    m->lruta = (size_t)(c1 - p - 1);
    m->ancho = strtof(c1 + 1, NULL);
    m->alto = strtof(c2 + 1, NULL);
    m->em = !strncmp(c3 + 1, "em", 2);
    return (size_t)(fin - p) + 1;
}

/* Tamaño en pantalla de una imagen: el que pide el diccionario (em = tamaño de letra) o el natural,
 * respetando la proporción si falta un lado. */
static void tamano_imagen(const Marca *m, const Img *im, float px, float E, float *w, float *h)
{
    float u = m->em ? px : E;
    *w = m->ancho * u;
    *h = m->alto * u;
    float prop = im && im->h ? (float)im->w / (float)im->h : 1;
    if (*w <= 0 && *h <= 0) {
        *w = im ? (float)im->w * E : 0;
        *h = im ? (float)im->h * E : 0;
    } else if (*w <= 0) {
        *w = *h * prop;
    } else if (*h <= 0) {
        *h = *w / prop;
    }
}

/*
 * Un renglón de la glosa con imágenes. Si la imagen está sola en el renglón (ilustraciones, orden de
 * trazos) va como bloque, achicada para que entre; si no (íconos, caracteres que no están en Unicode)
 * va dentro del texto. Devuelve el alto usado.
 */
static float componer_renglon(int dic, const char *p, int l, int px, uint32_t color, float x, float y, float maxw, float E)
{
    char buf[2048];
    char *txt = (size_t)l + 1 <= sizeof buf ? buf : malloc((size_t)l + 1);
    size_t cap = txt ? ((size_t)l + 1 <= sizeof buf ? sizeof buf : (size_t)l + 1) : sizeof buf;
    if (!txt) txt = buf;
    float anchos[16], altos[16];
    Img *ims[16];
    int nobj = 0, k = 0, solo_blancos = 1;
    for (int i = 0; i < l && (size_t)k + 4 < cap;) {
        Marca m = {0};
        size_t lm = p[i] == '\x01' ? leer_marca(p + i, (size_t)(l - i), &m) : 0;
        if (!lm) {
            if (p[i] != ' ') solo_blancos = 0;
            txt[k++] = p[i++];
            continue;
        }
        i += (int)lm;
        if (!m.ruta || nobj >= 16) continue;
        ims[nobj] = imagen_de(dic, m.ruta, m.lruta);
        tamano_imagen(&m, ims[nobj], (float)px, E, &anchos[nobj], &altos[nobj]);
        if (!ims[nobj]) anchos[nobj] = 0;
        memcpy(txt + k, "\xEF\xBF\xBC", 3); /* U+FFFC: el lugar de la imagen */
        k += 3;
        nobj++;
    }
    txt[k] = 0;
    if (nobj == 1 && solo_blancos) { /* bloque */
        if (txt != buf) free(txt);
        if (!ims[0] || npuestas >= 32) return 0;
        float w = anchos[0], h = altos[0], tope = 240 * E;
        if (w > maxw) { h *= maxw / w; w = maxw; }
        if (h > tope) { w *= tope / h; h = tope; }
        puestas[npuestas++] = (ImgPuesta){ims[0], x, y + 3 * E, w, h};
        return h + 8 * E;
    }
    int g0 = glifos.n;
    float alto = componer_obj(fuente, &glifos, txt, k, px, color, x, y, maxw, 0, NULL, anchos, nobj);
    if (txt != buf) free(txt);
    for (int g = g0; g < glifos.n; g++) {
        const Glifo *gl = &glifos.g[g];
        if (!(gl->gid & GLIFO_OBJETO)) continue;
        int o = (int)(gl->gid & 0xFF);
        if (o >= nobj || !ims[o] || npuestas >= 32) continue;
        float h = altos[o], arriba = gl->y - (float)px * 1.12f, lh = (float)px * 1.45f; /* centrada en el renglón */
        puestas[npuestas++] = (ImgPuesta){ims[o], gl->x, arriba + (lh - h) / 2, anchos[o], h};
    }
    return alto;
}

/* Etiquetas de frecuencia (rectángulos de fondo; el texto va en glifos). */
typedef struct { float x, y, w, h; } Chip;
static Chip chips[32];
static int nchips;

/* La frecuencia de la palabra p en el diccionario de frecuencias f: la de su misma lectura, o si no
 * una sin lectura. NULL si no está. */
static const char *frecuencia_de(const Dic *f, Entrada p)
{
    const uint32_t *refs;
    uint32_t n = dic_buscar(f, p.termino, &refs);
    const char *sin = NULL;
    /* la lectura de la palabra: si el término es solo kana, el importador la deja vacía */
    const char *lp = p.lectura[0] ? p.lectura : p.termino;
    for (uint32_t j = 0; j < n; j++) {
        Entrada e = dic_entrada(f, refs[j]);
        if (!e.lectura[0]) {
            if (!sin) sin = e.glosa;
        } else if (!strcmp(e.lectura, lp)) {
            return e.glosa;
        }
    }
    return sin;
}

/* Copia s en o recortada con "…" para que entre en max píxeles a tamaño px. */
static void recortar_a_ancho(const char *s, int px, float max, char *o, size_t cap)
{
    snprintf(o, cap, "%s", s);
    for (;;) {
        float a;
        Glifos tmp = {0};
        componer(fuente, &tmp, o, (int)strlen(o), px, 0, 0, 0, 0, 0, &a);
        free(tmp.g);
        size_t n = strlen(o);
        if (a <= max || n <= 3) return;
        size_t k = n;
        if (n >= 3 && !strcmp(o + n - 3, "…")) k = n - 3; /* ya tenía "…": sacar un carácter más */
        do k--; while (k && (o[k] & 0xC0) == 0x80);
        if (k + 4 > cap) return;
        memcpy(o + k, "…", 4); /* 3 bytes + el 0 */
    }
}

/* Arma el popup; devuelve el alto en px lógicos. sobra: cuánto (px del buffer) le faltó al
 * contenido para llegar abajo con el desplazamiento actual (0 si llegó). */
static int componer_una_vez(float *sobra)
{
    *sobra = 0;
    double e = popup.escala > 0 ? popup.escala : mon.escala;
    float E = (float)e, pad = POP_PAD * E, y = POP_MARGEN_TOP * E, w = (float)aj.ancho * E - 2 * pad, a;
    float limite = (float)(alto_tope > 0 && alto_tope < aj.alto_max ? alto_tope : aj.alto_max) * E;
    int pt = (int)lround(aj.px_titulo * e), pl = (int)lround((aj.px_glosa - 1) * e), pg = (int)lround(aj.px_glosa * e);
    glifos.n = 0;
    nbotones = 0;
    nseps = 0;
    nchips = 0;
    npuestas = 0;
    glifos_fijos = 0;
    recorte_y = POP_MARCO * E;
    if (!ndics) { /* si no, la tecla no mostraría nada y no se entendería por qué */
        const char *t = "No hay diccionarios activos: agregá uno en la configuración (clic en el ícono de la bandeja).";
        y += componer(fuente, &glifos, t, (int)strlen(t), pl, C_AVISO, pad, y, w, 0, NULL);
        return (int)(y / E) + (int)POP_PIE_EXTRA + 6;
    }
    if (estado == FIJO && anki_on && (anki_msg[0] || juego_msg[0])) { /* el error de Anki, arriba y a la vista */
        char t[600];
        if (juego_msg[0])
            y += componer(fuente, &glifos, juego_msg, (int)strlen(juego_msg), pl, C_INFO, pad, y, w, 0, NULL) +
                 (anki_msg[0] ? 0 : POP_AVISO_GAP * E);
        if (anki_msg[0]) {
            snprintf(t, sizeof t, "Anki: %s", anki_msg);
            y += componer(fuente, &glifos, t, (int)strlen(t), pl, anki_msg_info ? C_INFO : C_AVISO, pad, y, w, 0, NULL) +
                 POP_AVISO_GAP * E;
        }
        recorte_y = y - POP_AVISO_GAP * E / 2;
    } else {
        recorte_y = POP_MARCO * E;
    }
    glifos_fijos = glifos.n;
    y -= desp * E;
    int i = 0;
    for (; i < ngrupos && y < limite; i++) {
        Entrada en = palabra(i);
        if (i > 0 && nseps < 64) seps[nseps++] = y - POP_SEP_GAP * E; /* separador arriba de cada palabra menos la primera */
        float alto_t = componer(fuente, &glifos, en.termino, (int)strlen(en.termino), pt, C_TITULO, pad, y, 0, 0, &a);
        if (en.lectura[0]) {
            char tmp[256];
            snprintf(tmp, sizeof tmp, "【%s】", en.lectura);
            float base = y + (float)pt * POP_BASE_REL;
            componer(fuente, &glifos, tmp, (int)strlen(tmp), pl, C_LECTURA, pad + a + 6 * E,
                     base - (float)pl * POP_BASE_REL, 0, 0, NULL);
        }
        if (estado == FIJO && anki_on && nbotones < 16) { /* botón a la derecha del título */
            const char *t = texto_boton(anki_estado[i]);
            float bw;
            Glifos tmpg = {0};
            componer(fuente, &tmpg, t, (int)strlen(t), pl, C_BOTON_TXT, 0, 0, 0, 0, &bw);
            free(tmpg.g);
            Boton *b = &botones[nbotones++];
            b->w = bw + 2 * POP_BTN_PAD_X * E;
            b->h = (float)pl * POP_BTN_ALTO_REL;
            b->x = (float)aj.ancho * E - pad - b->w;
            b->y = y + ((float)pt * POP_TITULO_BTN_REL - b->h) / 2;
            b->entrada = i;
            if (b->y + b->h <= recorte_y) nbotones--; /* quedó arriba, fuera de la vista: no se toca */
            else
                componer(fuente, &glifos, t, (int)strlen(t), pl, C_BOTON_TXT, b->x + POP_BTN_PAD_X * E,
                         b->y + (b->h - (float)pl * 1.45f) / 2, 0, 0, NULL);
        }
        y += alto_t;
        /* frecuencias: "JPDB 4101" como etiquetas, cortando renglón si no entran */
        float cx = pad, ch = (float)pl * 1.35f;
        int hubo = 0;
        for (int f = 0; f < nfreqs && nchips < 32; f++) {
            const char *v = frecuencia_de(&freqs[f], en);
            if (!v) continue;
            char t[160];
            float an;
            snprintf(t, sizeof t, "%s %s", fnombre[f], v);
            Glifos tmpg = {0};
            componer(fuente, &tmpg, t, (int)strlen(t), pl, 0, 0, 0, 0, 0, &an);
            free(tmpg.g);
            float cw = an + 12 * E;
            if (cx > pad && cx + cw > pad + w) { /* no entra: renglón nuevo */
                y += ch + 4 * E;
                cx = pad;
            }
            chips[nchips++] = (Chip){cx, y + 2 * E, cw, ch};
            componer(fuente, &glifos, t, (int)strlen(t), pl, C_GLOSA, cx + 6 * E, y + 2 * E + (ch - (float)pl * 1.45f) / 2,
                     0, 0, NULL);
            cx += cw + 6 * E;
            hubo = 1;
        }
        if (hubo) y += ch + 7 * E;
        char tmp[256];
        proceso_legible(res[grupos[i].m[0]].proceso, tmp, sizeof tmp);
        if (tmp[0]) y += componer(fuente, &glifos, tmp, (int)strlen(tmp), pl, C_PROCESO, pad, y, w, 0, NULL);
        for (int k = 0; k < grupos[i].n && y < limite; k++) {
            int r = grupos[i].m[k];
            /* con más de un diccionario: de cuál sale cada bloque de definiciones */
            if (ndics > 1 && (k == 0 || res[grupos[i].m[k - 1]].dic != res[r].dic)) {
                char dn[96];
                recortar_a_ancho(dnombre[res[r].dic], pl, w, dn, sizeof dn);
                if (k) y += POP_SEP_GAP * E;
                y += componer(fuente, &glifos, dn, (int)strlen(dn), pl, C_NOTA, pad, y, 0, 0, NULL);
            }
            for (const char *p = entrada_de(r).glosa; *p && y < limite;) {
                const char *q = strchr(p, '\n');
                int l = q ? (int)(q - p) : (int)strlen(p), nota = l > 3 && !strncmp(p, "   ", 3);
                if (memchr(p, '\x01', (size_t)l)) /* con imágenes */
                    y += componer_renglon(res[r].dic, p, l, nota ? pl : pg, nota ? C_NOTA : C_GLOSA,
                                          nota ? pad + POP_NOTA_INDENT * E : pad, y, nota ? w - POP_NOTA_INDENT * E : w, E);
                else
                    y += componer(fuente, &glifos, p, l, nota ? pl : pg, nota ? C_NOTA : C_GLOSA,
                                  nota ? pad + POP_NOTA_INDENT * E : pad, y, nota ? w - POP_NOTA_INDENT * E : w, 0, NULL);
                p += l + (q ? 1 : 0);
            }
        }
        y += POP_ENTRADA_GAP * E;
    }
    if (i == ngrupos && y < limite) *sobra = limite - y;
    if (y > limite || desp > 0) y = limite;
    return (int)(y / E) + (int)POP_PIE_EXTRA;
}

static int componer_popup(void)
{
    float sobra, E = (float)(popup.escala > 0 ? popup.escala : mon.escala);
    int alto = componer_una_vez(&sobra);
    if (sobra > 0 && desp > 0) { /* se pasó del final (la rueda siguió bajando): pegarlo abajo y rehacer */
        desp -= sobra / E;
        if (desp < 0) desp = 0;
        alto = componer_una_vez(&sobra);
    }
    return alto;
}

/* Caja de radio r (promedio de 2r+1) sobre n valores RGB separados por paso, con los bordes estirados. */
static void caja(float *v, int n, int paso, int r, float *tmp)
{
    for (int i = 0; i < n; i++) memcpy(tmp + 3 * i, v + (size_t)3 * i * paso, 3 * sizeof(float));
    for (int i = 0; i < n; i++) {
        float a[3] = {0, 0, 0};
        for (int k = -r; k <= r; k++) {
            int j = i + k < 0 ? 0 : i + k >= n ? n - 1 : i + k;
            a[0] += tmp[3 * j], a[1] += tmp[3 * j + 1], a[2] += tmp[3 * j + 2];
        }
        float *o = v + (size_t)3 * i * paso;
        o[0] = a[0] / (float)(2 * r + 1), o[1] = a[1] / (float)(2 * r + 1), o[2] = a[2] / (float)(2 * r + 1);
    }
}

/* Arma (si cambió algo) el fondo difuminado para el popup en (x, y, w, h). */
static void armar_fondo(int x, int y, int w, int h)
{
    if (fondo.gen == captura_gen && fondo.x == x && fondo.y == y && fondo.w == w && fondo.h == h) return;
    double t = ms(), e = mon.escala;
    /* si el popup cae dentro de la zona alcanza con la captura; si no, el monitor entero */
    int dentro = (int)(x * e) >= cap_ox && (int)(y * e) >= cap_oy && (int)((x + w) * e + 1) <= cap_ox + captura.w &&
                 (int)((y + h) * e + 1) <= cap_oy + captura.h;
    const Imagen *src = dentro && captura.rgb ? &captura : imagen_entera();
    if (!src || !src->rgb || src->w <= 0 || src->h <= 0) return;
    int ox = src == &pantalla ? 0 : cap_ox, oy = src == &pantalla ? 0 : cap_oy;
    /* achicar de a f×f píxeles físicos (unos 4 lógicos) y difuminar lo chico: barato y suave al estirarlo */
    int f = (int)(4 * e + .5), X0 = (int)(x * e + .5) - ox, Y0 = (int)(y * e + .5) - oy;
    if (f < 2) f = 2;
    int tw = ((int)(w * e + .5) + f - 1) / f, th = ((int)(h * e + .5) + f - 1) / f;
    float *v = malloc((size_t)tw * (size_t)th * 3 * sizeof(float)), *tmp = malloc((size_t)(tw > th ? tw : th) * 3 * sizeof(float));
    uint8_t *rgba = malloc((size_t)tw * (size_t)th * 4);
    if (!v || !tmp || !rgba) {
        free(v), free(tmp), free(rgba);
        return;
    }
    for (int j = 0; j < th; j++)
        for (int i = 0; i < tw; i++) {
            float a[3] = {0, 0, 0};
            for (int dy = 0; dy < f; dy += 2) /* uno de cada dos: con lo que se difumina después no se nota */
                for (int dx = 0; dx < f; dx += 2) {
                    int px = X0 + i * f + dx, py = Y0 + j * f + dy;
                    px = px < 0 ? 0 : px >= src->w ? src->w - 1 : px;
                    py = py < 0 ? 0 : py >= src->h ? src->h - 1 : py;
                    const uint8_t *p = src->rgb + ((size_t)py * (size_t)src->w + (size_t)px) * 3;
                    a[0] += p[0], a[1] += p[1], a[2] += p[2];
                }
            float n = (float)(((f + 1) / 2) * ((f + 1) / 2));
            float *o = v + ((size_t)j * (size_t)tw + (size_t)i) * 3;
            o[0] = a[0] / n, o[1] = a[1] / n, o[2] = a[2] / n;
        }
    for (int pasada = 0; pasada < 3; pasada++) { /* tres cajas ≈ gaussiana */
        for (int j = 0; j < th; j++) caja(v + (size_t)j * (size_t)tw * 3, tw, 1, 2, tmp);
        for (int i = 0; i < tw; i++) caja(v + (size_t)i * 3, th, tw, 2, tmp);
    }
    for (size_t k = 0; k < (size_t)tw * (size_t)th; k++) {
        rgba[4 * k] = (uint8_t)(v[3 * k] + .5f), rgba[4 * k + 1] = (uint8_t)(v[3 * k + 1] + .5f);
        rgba[4 * k + 2] = (uint8_t)(v[3 * k + 2] + .5f), rgba[4 * k + 3] = 255;
    }
    free(v), free(tmp), free(fondo.rgba);
    fondo.rgba = rgba, fondo.tw = tw, fondo.th = th;
    fondo.x = x, fondo.y = y, fondo.w = w, fondo.h = h, fondo.gen = captura_gen;
    if (cfg.verbose) fprintf(stderr, "fondo difuminado %dx%d: %.2f ms\n", tw, th, ms() - t);
}

static void pintar(Sup *s)
{
    float E = (float)s->escala;
    if (fondo.rgba) { /* recién armado: a textura */
        if (fondo.tex) dibujo_textura_borrar(fondo.tex);
        fondo.tex = dibujo_textura_crear(fondo.rgba, fondo.tw, fondo.th);
        free(fondo.rgba);
        fondo.rgba = NULL;
    }
    if (blur_app && fondo.tex)
        dibujo_textura_redondeada(fondo.tex, 0, 0, (float)s->bw, (float)s->bh, POP_RADIO_BORDE * E);
    /* fondo y marco por separado: si el borde fuera un rectángulo lleno debajo del fondo, la
     * opacidad del fondo mostraría el borde y no lo que hay detrás del popup */
    dibujo_rect(POP_MARCO * E, POP_MARCO * E, (float)s->bw - 2 * POP_MARCO * E, (float)s->bh - 2 * POP_MARCO * E,
                POP_RADIO_FONDO * E, C_FONDO);
    dibujo_marco(0, 0, (float)s->bw, (float)s->bh, POP_RADIO_BORDE * E, POP_MARCO * E,
                 estado == FIJO ? C_BORDE_FIJO : C_BORDE);
    /* el contenido (incluidos botones), recortado adentro del marco y debajo del aviso de Anki */
    dibujo_recorte(0, recorte_y, (float)s->bw, (float)s->bh - POP_MARCO * E - recorte_y);
    for (int k = 0; k < ntex_a_borrar; k++) dibujo_textura_borrar(tex_a_borrar[k]);
    ntex_a_borrar = 0;
    for (int k = 0; k < npuestas; k++) {
        Img *im = puestas[k].im;
        if (!im->tex && im->rgba) { /* primera vez que se dibuja: a textura y fuera la copia */
            im->tex = dibujo_textura_crear(im->rgba, im->w, im->h);
            free(im->rgba);
            im->rgba = NULL;
        }
        if (im->tex) dibujo_textura(im->tex, puestas[k].x, puestas[k].y, puestas[k].w, puestas[k].h);
    }
    for (int i = 0; i < nbotones; i++) {
        int st = anki_estado[botones[i].entrada];
        uint32_t c = st == A_EXISTE || st == A_AGREGADA ? C_BOTON_OK : st == A_ERROR ? C_BOTON_MAL : C_BOTON;
        if (i == encima && st != A_ENVIANDO) c = st == A_EXISTE || st == A_AGREGADA ? C_BOTON_OK_ENCIMA : C_BOTON_ENCIMA;
        dibujo_rect(botones[i].x, botones[i].y, botones[i].w, botones[i].h, POP_RADIO_BTN * E, c);
    }
    for (int k = 0; k < nchips; k++) dibujo_rect(chips[k].x, chips[k].y, chips[k].w, chips[k].h, 4 * E, C_SEPARADOR);
    for (int k = 0; k < nseps; k++) dibujo_rect(POP_PAD * E, seps[k], (float)s->bw - 2 * POP_PAD * E, E, 0, C_SEPARADOR);
    dibujo_glifos(fuente, &glifos, glifos_fijos, glifos.n);
    dibujo_recorte(0, 0, 0, 0);
    dibujo_glifos(fuente, &glifos, 0, glifos_fijos);
}

static void refrescar(Sup *s)
{
    componer_popup(); /* los glifos dependen de la escala del buffer */
    sup_pintar(s);
}

/* ---------- la palabra resaltada en pantalla (como la selección de Yomitan) ---------- */

/* Una superficie aparte, que el mouse atraviesa, sobre los caracteres de la coincidencia más larga:
 * el color de acento del tema, translúcido. Se oculta con el popup, así nunca sale en una captura. */
#define MAX_MARCAS 4
static struct {
    float x, y, w, h; /* lógicos, relativos a la superficie */
} marcas[MAX_MARCAS];
static int nmarcas;

static void pintar_marca(Sup *s)
{
    float E = (float)s->escala;
    uint32_t c = (C_BORDE_FIJO & 0xFFFFFF00u) | 0x5Cu; /* el acento al 36 % */
    for (int k = 0; k < nmarcas; k++)
        dibujo_rect(marcas[k].x * E, marcas[k].y * E, marcas[k].w * E, marcas[k].h * E, 3 * E, c);
}

static void ocultar_marca(void)
{
    if (!marca_viva) return;
    sup_ocultar(&marca);
    marca_viva = 0;
}

/* El tramo de caracteres [a, b] del renglón l, en píxeles de la captura: a lo ancho (o alto) del
 * renglón entero, así todos los caracteres quedan parejos. */
static int tramo(const Linea *l, int a, int b, int r[][4], int n)
{
    if (a > b || n >= MAX_MARCAS) return n;
    const Car *p = &l->car[a], *q = &l->car[b];
    if (l->vertical) r[n][0] = l->x0, r[n][1] = p->y0, r[n][2] = l->x1, r[n][3] = q->y1;
    else r[n][0] = p->x0, r[n][1] = l->y0, r[n][2] = q->x1, r[n][3] = l->y1;
    return n + 1;
}

/* Marca los `largo` bytes de texto_linea desde el carácter ci del renglón li; si siguen en el renglón
 * sig (la palabra cortada, ver seguir_mouse), también el principio de ese. */
static void marcar(int li, int ci, int largo, int sig)
{
    if (!aj.resaltar || !plat_transparencia() || largo <= 0) {
        ocultar_marca();
        return;
    }
    const Linea *l = &lineas[li];
    int r[MAX_MARCAS][4], n = 0, fin = offs[ci] + largo, j = ci;
    while (j + 1 < l->ncar && offs[j + 1] < fin) j++;
    n = tramo(l, ci, j, r, n);
    if (fin > offs[l->ncar] && sig >= 0) {
        const Linea *s = &lineas[sig];
        int b = offs[l->ncar], k = 0;
        char u[8];
        while (k < s->ncar && b < fin) b += utf8_enc(s->car[k++].cp, u);
        n = tramo(s, 0, k - 1, r, n);
    }
    /* a lógicos del monitor, con un píxel de aire alrededor */
    double e = mon.escala;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, q[MAX_MARCAS][4];
    for (int k = 0; k < n; k++) {
        q[k][0] = (float)((r[k][0] + cap_ox) / e) - 1, q[k][1] = (float)((r[k][1] + cap_oy) / e) - 1;
        q[k][2] = (float)((r[k][2] + cap_ox) / e) + 1, q[k][3] = (float)((r[k][3] + cap_oy) / e) + 1;
        x0 = fminf(x0, q[k][0]), y0 = fminf(y0, q[k][1]), x1 = fmaxf(x1, q[k][2]), y1 = fmaxf(y1, q[k][3]);
    }
    int sx = (int)floorf(x0), sy = (int)floorf(y0), sw = (int)ceilf(x1) - sx, sh = (int)ceilf(y1) - sy;
    if (!n || sw < 2 || sh < 2) {
        ocultar_marca();
        return;
    }
    for (int k = 0; k < n; k++)
        marcas[k].x = q[k][0] - (float)sx, marcas[k].y = q[k][1] - (float)sy, marcas[k].w = q[k][2] - q[k][0],
        marcas[k].h = q[k][3] - q[k][1];
    nmarcas = n;
    if (cfg.verbose) fprintf(stderr, "resaltado: %d tramo(s), %dx%d en %d,%d\n", n, sw, sh, sx, sy);
    sup_input(&marca, 0);
    sup_popup(&marca, &mon, sx, sy, sw, sh);
    marca_viva = 1;
}

static void ocultar(void)
{
    ocultar_marca();
    if (!popup_vivo) return;
    sup_ocultar(&popup);
    popup_vivo = 0;
    popup_dentro = 0;
    cierre_auto = 0;
    cierre(0);
}

/* Muestra/actualiza el popup al lado del carácter (cx0, cy0)-(cx1, cy1), en píxeles de la captura. */
static void mostrar(const Car *c)
{
    double e = mon.escala;
    int mw = (int)(mon.w / e), mh = (int)(mon.h / e);
    /* blur del compositor detrás, con el radio de las esquinas del borde */
    int quiere_blur = aj.blur && aj.opacidad < 100;
    blur_app = quiere_blur && !plat_blur_compositor();
    popup.blur = quiere_blur && !blur_app ? (int)POP_RADIO_BORDE : 0;
    popup_vivo = 1;
    sup_input(&popup, estado == FIJO);
    int alto;
    if (c) {
        int x0 = (int)((c->x0 + cap_ox) / e), x1 = (int)((c->x1 + cap_ox) / e), y0 = (int)((c->y0 + cap_oy) / e),
            y1 = (int)((c->y1 + cap_oy) / e);
        alto_tope = mh - 8; /* nunca más alto que el monitor */
        alto = componer_popup();
        if (hit_linea >= 0 && lineas[hit_linea].vertical) {
            popup_x = x1 + 8; /* a la derecha de la columna; si no entra, a la izquierda */
            if (popup_x + aj.ancho > mw - 4) popup_x = x0 - 8 - aj.ancho;
            if (popup_x < 4) popup_x = 4;
            popup_y = y0 - 16;
            if (popup_y + alto > mh - 4) popup_y = mh - 4 - alto;
            if (popup_y < 4) popup_y = 4;
        } else {
            popup_x = x0 - 16;
            if (popup_x + aj.ancho > mw - 4) popup_x = mw - 4 - aj.ancho;
            if (popup_x < 4) popup_x = 4;
            /* abajo del renglón; si no entra, arriba; si no entra en ninguno, del lado con más lugar y
             * más bajo (con rueda), salvo que quede ridículo: ahí tapa el renglón como antes */
            int abajo = mh - 4 - (y1 + 8), arriba = y0 - 8 - 4;
            if (alto <= abajo) popup_y = y1 + 8;
            else if (alto <= arriba) popup_y = y0 - 8 - alto;
            else if ((abajo > arriba ? abajo : arriba) >= 120) {
                alto_tope = abajo > arriba ? abajo : arriba;
                alto = componer_popup();
                popup_y = abajo > arriba ? y1 + 8 : y0 - 8 - alto;
            } else {
                popup_y = mh - 4 - alto;
            }
            if (popup_y < 4) popup_y = 4;
        }
    } else {
        alto = componer_popup();
    }
    if (blur_app) armar_fondo(popup_x, popup_y, aj.ancho, alto);
    sup_popup(&popup, &mon, popup_x, popup_y, aj.ancho, alto);
}

/* ---------- escaneo ---------- */

/* Hash rápido de la captura: si no cambió desde la última búsqueda, las líneas (ya reconocidas) sirven. */
static uint64_t hash_imagen(const Imagen *im)
{
    uint64_t h = 1469598103934665603ULL ^ ((uint64_t)im->w << 32 | (uint64_t)im->h);
    size_t n = (size_t)im->w * (size_t)im->h * 3, i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t v;
        memcpy(&v, im->rgb + i, 8);
        h = (h ^ v) * 0x100000001b3ULL;
        h ^= h >> 29;
    }
    for (; i < n; i++) h = (h ^ im->rgb[i]) * 0x100000001b3ULL;
    return h;
}

/* Zona a capturar (lógica, relativa al monitor). Se centra en el mouse, pero si el mouse sigue
 * lejos de los bordes de la zona anterior se reusa: así la captura sale igual y no hay que detectar. */
static void elegir_zona(int lx, int ly, int *zx, int *zy, int *zw, int *zh)
{
    static char pmon[32];
    static int px = -1, py, pw, ph;
    int mw = (int)(mon.w / mon.escala + .5), mh = (int)(mon.h / mon.escala + .5), w, h;
    if (sscanf(aj.zona, "%dx%d", &w, &h) != 2 || w < 64 || h < 64 || (w >= mw && h >= mh)) {
        *zx = *zy = *zw = *zh = 0; /* pantalla entera */
        px = -1;
        return;
    }
    if (w > mw) w = mw;
    if (h > mh) h = mh;
    int bx = w / 5, by = h / 5;
    if (px >= 0 && !strcmp(pmon, mon.nombre) && pw == w && ph == h && lx >= px + bx && lx < px + w - bx &&
        ly >= py + by && ly < py + h - by) {
        *zx = px, *zy = py, *zw = w, *zh = h;
        return;
    }
    int x = lx - w / 2, y = ly - h / 2;
    if (x + w > mw) x = mw - w;
    if (y + h > mh) y = mh - h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    snprintf(pmon, sizeof pmon, "%s", mon.nombre);
    *zx = px = x, *zy = py = y, *zw = pw = w, *zh = ph = h;
}

static void escanear(void)
{
    ocultar();
    plat_sincronizar(); /* que el popup viejo ya no esté en pantalla al capturar */
    int cx, cy;
    if (plat_cursor(&cx, &cy) || plat_monitor_en(cx, cy, &mon)) {
        fprintf(stderr, "no pude leer el mouse ni el monitor\n");
        return;
    }
    sup_preparar(&popup, &mon); /* si hay que crearlo, ahora y no después del OCR */
    if (aj.resaltar && plat_transparencia()) sup_preparar(&marca, &mon);
    if (asegurar_ocr()) return;
    static char mon_ant[32];
    static int ox_ant = -1, oy_ant;
    static uint64_t hash_ant;
    int zx, zy, zw, zh;
    elegir_zona(cx - mon.x, cy - mon.y, &zx, &zy, &zw, &zh);
    int quiere_pantalla = anki_on && (!strcmp(aj.modo_imagen, "fullscreen") || !strcmp(aj.modo_imagen, "both"));
    double t0 = ms();
    if (zw > 0 && !quiere_pantalla) {
        /* Solo la zona: ahorra copiar y convertir todo el monitor cuando Anki no pide pantalla entera. */
        if (capturar(&mon, zx, zy, zw, zh, &captura)) {
            fprintf(stderr, "no se pudo capturar la pantalla\n");
            nlineas = 0;
            cache_valida = 0;
            return;
        }
        cap_ox = (int)(zx * mon.escala + .5);
        cap_oy = (int)(zy * mon.escala + .5);
        imagen_liberar(&pantalla);
        pantalla.w = pantalla.h = 0;
        pantalla_es_captura = 1;
    } else if (zw == 0) {
        if (capturar(&mon, 0, 0, 0, 0, &captura)) {
            fprintf(stderr, "no se pudo capturar la pantalla\n");
            nlineas = 0;
            cache_valida = 0;
            return;
        }
        cap_ox = cap_oy = 0;
        imagen_liberar(&pantalla);
        pantalla.w = pantalla.h = 0;
        pantalla_es_captura = 1;
    } else {
        /* Anki pide la pantalla entera además de la zona: se captura el monitor, pero a RGB pasa solo
         * la zona; el resto se convierte si de verdad se agrega una nota (imagen_entera). */
        cap_ox = (int)(zx * mon.escala + .5);
        cap_oy = (int)(zy * mon.escala + .5);
        int w = (int)(zw * mon.escala + .5);
        int h = (int)(zh * mon.escala + .5);
        if (cap_ox + w > mon.w) w = mon.w - cap_ox;
        if (cap_oy + h > mon.h) h = mon.h - cap_oy;
        int r = w < 32 || h < 32 ? capturar(&mon, 0, 0, 0, 0, &captura) : capturar_diferida(&mon, cap_ox, cap_oy, w, h, &captura);
        if (r) {
            fprintf(stderr, "no se pudo capturar la pantalla\n");
            nlineas = 0;
            cache_valida = 0;
            return;
        }
        if (w < 32 || h < 32) {
            cap_ox = cap_oy = 0;
            pantalla_es_captura = 1;
        } else {
            pantalla_es_captura = 0;
        }
        pantalla_vigente = 0;
    }
    captura_gen++;
    double t1 = ms();
    uint64_t hash = hash_imagen(&captura);
    int igual = cache_valida && hash == hash_ant && cap_ox == ox_ant && cap_oy == oy_ant && !strcmp(mon.nombre, mon_ant);
    double t2 = ms();
    if (!igual) nlineas = ocr_detectar(ocr, &captura, lineas, 64);
    hash_ant = hash;
    ox_ant = cap_ox;
    oy_ant = cap_oy;
    cache_valida = 1;
    snprintf(mon_ant, sizeof mon_ant, "%s", mon.nombre);
    if (cfg.verbose) {
        if (igual)
            fprintf(stderr, "captura %s %dx%d+%d+%d: %.0f ms, sin cambios (hash %.1f ms): %d líneas ya detectadas\n",
                    mon.nombre, captura.w, captura.h, cap_ox, cap_oy, t1 - t0, t2 - t1, nlineas);
        else
            fprintf(stderr, "captura %s %dx%d+%d+%d: %.0f ms, detección: %.0f ms, %d líneas\n", mon.nombre, captura.w,
                    captura.h, cap_ox, cap_oy, t1 - t0, ms() - t2, nlineas);
    }
    hit_linea = hit_car = -1;
}

/* ¿Qué carácter está bajo el punto (x, y) de la captura? Cada carácter "se estira" hasta el
 * siguiente, así no hay huecos entre caracteres donde el popup parpadee. */
static int buscar_car(int x, int y, int *li, int *ci)
{
    for (int i = 0; i < nlineas; i++) {
        Linea *l = &lineas[i];
        int v = l->vertical, margen = (v ? l->x1 - l->x0 : l->y1 - l->y0) / 6;
        if (y < l->y0 - margen || y > l->y1 + margen || x < l->x0 - margen || x > l->x1 + margen) continue;
        if (!l->reconocida) {
            double t = ms();
            ocr_reconocer(ocr, &captura, l);
            if (cfg.verbose) fprintf(stderr, "reconocimiento línea %d: %.0f ms, %d caracteres\n", i, ms() - t, l->ncar);
        }
        int p = v ? y : x; /* posición sobre el eje de lectura */
        for (int k = 0; k < l->ncar; k++) {
            const Car *c = &l->car[k], *sig = k + 1 < l->ncar ? &l->car[k + 1] : NULL;
            int ini = v ? c->y0 : c->x0, fin = sig ? (v ? sig->y0 : sig->x0) : (v ? c->y1 : c->x1);
            if (p >= ini - (k ? 0 : margen) && p < fin + (sig ? 0 : margen)) {
                *li = i;
                *ci = k;
                return 1;
            }
        }
    }
    return 0;
}

static int cierra_oracion(const Linea *l);
static int abre_oracion(const Linea *l);
static int renglon_siguiente(int a);
static void texto_renglon(int i, char *o, size_t cap, size_t *n);

/* (cx, cy): cursor en coordenadas lógicas globales, como las da Hyprland. */
static void seguir_mouse(int cx, int cy)
{
    int x = (int)((cx - mon.x) * mon.escala) - cap_ox, y = (int)((cy - mon.y) * mon.escala) - cap_oy;
    int li, ci;
    int hay = buscar_car(x, y, &li, &ci);
    if (cfg.verbose) { /* una línea por cambio, no 60 por segundo */
        static int ult = -2;
        int ahora = hay ? li * 1000 + ci : -1;
        if (ahora != ult)
            fprintf(stderr, "cursor %d,%d (captura %d,%d): %s\n", cx, cy, x, y, hay ? "sobre texto" : "fuera de las líneas");
        ult = ahora;
    }
    if (!hay) {
        if (hit_linea >= 0) ocultar();
        hit_linea = hit_car = -1;
        return;
    }
    if (li == hit_linea && ci == hit_car) return;
    hit_linea = li;
    hit_car = ci;
    Linea *l = &lineas[li];
    int k = 0;
    for (int j = 0; j < l->ncar; j++) {
        offs[j] = k;
        k += utf8_enc(l->car[j].cp, texto_linea + k);
    }
    offs[l->ncar] = k;
    texto_linea[k] = 0;
    /* Cerca del final del renglón, una palabra puede seguir en el de abajo (ベッ|ド): se le suma el
     * renglón siguiente del párrafo, salvo que este cierre la oración o el otro abra un diálogo. Lo
     * sumado queda después de offs[ncar], fuera de los caracteres del renglón. */
    int sig, sumado = -1;
    if (l->ncar - ci <= 16 && !cierra_oracion(l) && (sig = renglon_siguiente(li)) >= 0) {
        if (!lineas[sig].reconocida) ocr_reconocer(ocr, &captura, &lineas[sig]);
        if (!abre_oracion(&lineas[sig])) {
            size_t n = (size_t)k;
            texto_renglon(sig, texto_linea, sizeof texto_linea, &n);
            sumado = sig;
        }
    }
    if (!es_japones(l->car[ci].cp)) {
        nres = ngrupos = 0;
        ocultar();
        return;
    }
    double t = ms();
    nres = buscar(dics, ndics, dc, texto_linea + offs[ci], res, MAX_RES);
    agrupar();
    if (cfg.verbose)
        fprintf(stderr, "búsqueda \"%s\": %.2f ms, %d resultados en %d palabras%s%s\n", texto_linea + offs[ci], ms() - t,
                nres, ngrupos, ngrupos ? ", la primera: " : "", ngrupos ? palabra(0).termino : "");
    desp = 0;
    memset(anki_estado, 0, sizeof anki_estado);
    anki_msg[0] = 0;
    juego_msg[0] = 0;
    /* primero la marca: si se tocaran, el popup queda arriba */
    if (ngrupos) marcar(li, ci, res[grupos[0].m[0]].largo, sumado);
    else ocultar_marca();
    if (ngrupos || !ndics) mostrar(&l->car[ci]); /* sin diccionarios: el popup lo avisa */
    else ocultar();
}

/* Latino = no japonés y fuera de los signos CJK (「」、。・ etc. siguen siendo parte de la oración). */
static int es_latino(uint32_t c) { return !es_japones(c) && !(c >= 0x3000 && c <= 0x303F) && !(c >= 0xFF00 && c <= 0xFFEF); }

/*
 * Límites (en bytes de texto_linea) de la oración alrededor de [ini, fin): se corta en la primera
 * tira de 3+ caracteres latinos a cada lado, y se recortan los latinos sueltos de las puntas.
 * "PC" o "Ｗｉｎｄｏｗｓ" dentro de una oración sobreviven; "omusubikoroi.Labo..." no.
 */
static void recortar_oracion(int ini, int fin, int *desde, int *hasta)
{
    const Linea *l = &lineas[hit_linea];
    int a = 0, b = l->ncar, ci = 0, cf = l->ncar;
    while (ci < l->ncar && offs[ci] < ini) ci++;
    while (cf > 0 && offs[cf - 1] >= fin) cf--;
    for (int k = ci - 1, run = 0; k >= 0; k--) { /* hacia atrás */
        run = es_latino(l->car[k].cp) ? run + 1 : 0;
        if (run >= 3) { a = k + run; break; }
    }
    for (int k = cf, run = 0; k < l->ncar; k++) { /* hacia adelante */
        run = es_latino(l->car[k].cp) ? run + 1 : 0;
        if (run >= 3) { b = k - run + 1; break; }
    }
    while (a < ci && es_latino(l->car[a].cp)) a++;
    while (b > cf && es_latino(l->car[b - 1].cp)) b--;
    *desde = offs[a];
    *hasta = offs[b];
}

/* ---------- la oración al portapapeles ---------- */

/* ¿El renglón termina una oración? (。！？」』 al final, sin contar espacios) */
static int cierra_oracion(const Linea *l)
{
    for (int k = l->ncar - 1; k >= 0; k--) {
        uint32_t c = l->car[k].cp;
        if (c == ' ' || c == 0x3000) continue;
        return c == 0x3002 || c == 0xFF01 || c == 0xFF1F || c == '!' || c == '?' || c == 0x300D || c == 0x300F ||
               c == 0xFE42 || c == 0xFE44; /* 」』 verticales */
    }
    return 0;
}

/* ¿El renglón empieza otra oración? (「『（【 al principio: diálogo nuevo) */
static int abre_oracion(const Linea *l)
{
    for (int k = 0; k < l->ncar; k++) {
        uint32_t c = l->car[k].cp;
        if (c == ' ' || c == 0x3000) continue;
        return c == 0x300C || c == 0x300E || c == 0xFF08 || c == 0x3010 || c == 0xFE41 || c == 0xFE43;
    }
    return 0;
}

/* El renglón que sigue a a en el mismo párrafo (abajo en horizontal, a la izquierda en vertical),
 * o -1. Tiene que estar cerca y alineado con a. */
static int renglon_siguiente(int a)
{
    const Linea *la = &lineas[a];
    int mejor = -1, dist_mejor = 1 << 30;
    for (int i = 0; i < nlineas; i++) {
        const Linea *b = &lineas[i];
        if (i == a || b->vertical != la->vertical) continue;
        int dist, grosor, solapa;
        if (!la->vertical) {
            grosor = la->y1 - la->y0;
            dist = b->y0 - la->y1;
            solapa = b->x0 < la->x1 && la->x0 < b->x1;
        } else {
            grosor = la->x1 - la->x0;
            dist = la->x0 - b->x1;
            solapa = b->y0 < la->y1 && la->y0 < b->y1;
        }
        if (solapa && dist > -grosor / 2 && dist < grosor && dist < dist_mejor) {
            mejor = i;
            dist_mejor = dist;
        }
    }
    return mejor;
}

static int renglon_anterior(int a)
{
    for (int i = 0; i < nlineas; i++)
        if (i != a && renglon_siguiente(i) == a) return i;
    return -1;
}

/* Texto de un renglón (reconociéndolo si hace falta) agregado a o. */
static void texto_renglon(int i, char *o, size_t cap, size_t *n)
{
    Linea *l = &lineas[i];
    if (!l->reconocida) ocr_reconocer(ocr, &captura, l);
    for (int k = 0; k < l->ncar && *n + 5 < cap; k++) *n += (size_t)utf8_enc(l->car[k].cp, o + *n);
    o[*n] = 0;
}

/* Copia al portapapeles la oración del renglón bajo el mouse: si sigue en el renglón de abajo (no
 * termina en 。！？」 y el otro no empieza con 「『（【) o empezó en el de arriba, los suma. Con wl-copy, que se
 * queda sirviendo el portapapeles en segundo plano. */
static void copiar_oracion(void)
{
    if (hit_linea < 0 || !ocr) return;
    int ini = hit_linea, fin = hit_linea;
    for (int k = 0, p; k < 6 && !abre_oracion(&lineas[ini]) && (p = renglon_anterior(ini)) >= 0; k++) {
        if (!lineas[p].reconocida) ocr_reconocer(ocr, &captura, &lineas[p]);
        if (cierra_oracion(&lineas[p])) break;
        ini = p;
    }
    for (int k = 0, s; k < 6 && !cierra_oracion(&lineas[fin]) && (s = renglon_siguiente(fin)) >= 0; k++) {
        if (!lineas[s].reconocida) ocr_reconocer(ocr, &captura, &lineas[s]);
        if (abre_oracion(&lineas[s])) break;
        fin = s;
    }
    char t[4096];
    size_t n = 0;
    t[0] = 0;
    for (int i = ini, k = 0; i >= 0 && k < 13; i = renglon_siguiente(i), k++) {
        texto_renglon(i, t, sizeof t, &n);
        if (i == fin) break;
    }
    if (!n) return;
    if (!plat_copiar(t) && cfg.verbose) fprintf(stderr, "portapapeles: %s\n", t);
}

/* El pedido para las fuentes de juego (juego.h): la palabra que encontró el OCR (la de la entrada g) y
 * lo que leyó a los costados en ese renglón, para que el juego elija la línea (también del historial). */
static void pedido_juego(int g, JuegoPedido *q, char *sup, char *antes, char *despues, size_t cap)
{
    int ini = offs[hit_car], fin = ini + res[grupos[g].m[0]].largo, largo = (int)strlen(texto_linea);
    int a = ini - (int)cap + 1 < 0 ? 0 : ini - (int)cap + 1, b = fin + (int)cap - 1 > largo ? largo : fin + (int)cap - 1;
    while (a < ini && (texto_linea[a] & 0xc0) == 0x80) a++;  /* no empezar a mitad de un carácter */
    while (b > fin && (texto_linea[b] & 0xc0) == 0x80) b--;
    snprintf(sup, cap, "%.*s", fin - ini, texto_linea + ini);
    snprintf(antes, cap, "%.*s", ini - a, texto_linea + a);
    snprintf(despues, cap, "%.*s", b - fin, texto_linea + fin);
    *q = (JuegoPedido){.antes = antes, .texto = sup, .despues = despues};
}

/* ¿La nota va a salir del juego? Se pregunta al fijar el popup (sin archivos, tope corto) para avisarlo
 * arriba: lo mismo que va a buscar agregar_a_anki, con la palabra de la primera entrada. */
static void avisar_juego(void)
{
    juego_msg[0] = 0;
    if (!strcmp(aj.fuente, "no") || !ngrupos) return;
    static JuegoDatos d;
    char sup[512], antes[512], despues[512];
    JuegoPedido q;
    pedido_juego(0, &q, sup, antes, despues, sizeof sup);
    q.tope_ms = 300;
    const FuenteJuego *f = juego_pedir(&d, &q);
    if (f && d.atras > 0)
        snprintf(juego_msg, sizeof juego_msg, "%s: oración%s del historial (%d %s atrás)", f->id, aj.c_audio[0] ? " y voz" : "",
                 d.atras, d.atras == 1 ? "página" : "páginas");
    else if (f)
        snprintf(juego_msg, sizeof juego_msg, "%s: oración%s%s del juego", f->id, aj.c_audio[0] ? ", voz" : "",
                 aj.c_imagen[0] && strcmp(aj.modo_imagen, "paragraph") ? " y captura" : "");
    else if (d.abierto[0])
        snprintf(juego_msg, sizeof juego_msg, "%s: la palabra no está en el juego, va el OCR", d.abierto);
    /* ningún juego abierto: no hace falta decir nada */
}

/* Al soltar la tecla: el popup queda fijo y se le pregunta a Anki cuáles de las palabras ya tenés
 * (mientras está apretada no: ahí el popup cambia con cada carácter). */
static void fijar(void)
{
    estado = FIJO;
    encima = -1;
    anki_msg[0] = 0;
    juego_msg[0] = 0;
    anki_msg_info = 0;
    /* Mostrar el borde fijo y los botones de inmediato, sin esperar a que AnkiConnect conteste. Hasta
     * que conteste, todas cuentan como nuevas (no el estado que dejó el popup anterior); al tocar
     * «＋ Anki» se vuelve a preguntar si existe antes de agregar. */
    for (int i = 0; i < MAX_GRUPOS; i++) anki_estado[i] = A_NUEVA;
    mostrar(NULL);
    plat_vaciar();
    if (aj.copiar_oracion) copiar_oracion();
    if (anki_on) {
        char ya[400] = "";
        size_t k = 0;
        const char *terms[64], *lects[64];
        int existe[64], n = ngrupos;
        for (int i = 0; i < n; i++) {
            terms[i] = palabra(i).termino;
            lects[i] = palabra(i).lectura;
        }
        double t = ms();
        if (anki_existen(terms, lects, n, existe, anki_msg, sizeof anki_msg)) { /* Anki cerrado o mal configurado */
            fprintf(stderr, "Anki: %s\n", anki_msg);
        } else {
            if (cfg.verbose) fprintf(stderr, "Anki: %d palabras consultadas en %.0f ms\n", n, ms() - t);
            for (int i = 0; i < n; i++) {
                anki_estado[i] = existe[i] ? A_EXISTE : A_NUEVA;
                if (!existe[i]) continue;
                int dup = 0;
                for (int j = 0; j < i; j++)
                    if (existe[j] && !strcmp(terms[j], terms[i])) { dup = 1; break; }
                if (!dup && k + strlen(terms[i]) + 8 < sizeof ya) {
                    int w = snprintf(ya + k, sizeof ya - k, "%s%s", k ? "、" : "", terms[i]);
                    if (w > 0 && (size_t)w < sizeof ya - k) k += (size_t)w;
                }
            }
        }
        if (!anki_msg[0] && ya[0]) {
            snprintf(anki_msg, sizeof anki_msg, "ya tenés %s", ya);
            anki_msg_info = 1;
        }
        avisar_juego();
        mostrar(NULL);
    }
}

/* ¿El cursor (global, lógico) se alejó del popup fijo? Margen generoso: se puede ir en diagonal
 * desde la palabra hasta un botón sin que se cierre. */
static int lejos_del_popup(int cx, int cy)
{
    int x0 = mon.x + popup_x, y0 = mon.y + popup_y, x1 = x0 + aj.ancho, y1 = y0 + popup.h, m = 48;
    int dx = cx < x0 ? x0 - cx : cx > x1 ? cx - x1 : 0, dy = cy < y0 ? y0 - cy : cy > y1 ? cy - y1 : 0;
    return dx > m || dy > m;
}

/* ---------- Anki ---------- */

static void html_escapar(const char *s, size_t n, char *o, size_t cap)
{
    size_t k = 0;
    for (size_t i = 0; i < n && s[i] && k + 7 < cap; i++) {
        const char *r = s[i] == '<' ? "&lt;" : s[i] == '>' ? "&gt;" : s[i] == '&' ? "&amp;" : s[i] == '"' ? "&quot;" : NULL;
        if (r) k += (size_t)snprintf(o + k, cap - k, "%s", r);
        else o[k++] = s[i];
    }
    o[k] = 0;
}

/* Texto que crece (el significado de una palabra con varios diccionarios monolingües es largo). */
typedef struct {
    char *s;
    size_t n, cap;
} Texto;

static void texto_agregar(Texto *t, const char *s, size_t n)
{
    if (t->n + n + 1 > t->cap) {
        size_t c = t->cap ? t->cap : 4096;
        while (t->n + n + 1 > c) c *= 2;
        char *x = realloc(t->s, c);
        if (!x) return; /* sin memoria: queda lo que había */
        t->s = x;
        t->cap = c;
    }
    memcpy(t->s + t->n, s, n);
    t->n += n;
    t->s[t->n] = 0;
}
static void texto_poner(Texto *t, const char *s) { texto_agregar(t, s, strlen(s)); }

static void texto_poner_html(Texto *t, const char *s, size_t n)
{
    size_t i = 0, ini = 0;
    for (; i < n; i++) {
        const char *r = s[i] == '&' ? "&amp;" : s[i] == '<' ? "&lt;" : s[i] == '>' ? "&gt;" : NULL;
        if (!r) continue;
        if (i > ini) texto_agregar(t, s + ini, i - ini);
        texto_poner(t, r);
        ini = i + 1;
    }
    if (i > ini) texto_agregar(t, s + ini, i - ini);
}

/* ¿La línea empieza con el número de acepción del importador ("① ", "· ")? Devuelve sus bytes. */
static int numero_acepcion(const char *p, size_t l)
{
    int n;
    uint32_t c0 = utf8_dec(p, &n);
    return ((c0 >= 0x2460 && c0 <= 0x2473) || c0 == 0xB7) && (size_t)(n + 1) <= l && p[n] == ' ' ? n + 1 : 0;
}

/*
 * Las definiciones de una entrada en HTML: las acepciones numeradas como <ol><li> (sin el número:
 * la lista ya numera), y el texto libre de los monolingües como párrafo con <br> (no un <li> por
 * renglón). Un renglón sin número después de una acepción sigue esa acepción.
 */
/* Una imagen de la glosa para Anki: la sube con un nombre fijo por diccionario y archivo (Anki no
 * guarda dos copias si se repite) y pone el <img>. Si no se puede, la saltea. */
static void imagen_html(Texto *t, int dic, const Marca *m, int *img_ok)
{
    char rel[PATH_MAX], ruta[PATH_MAX * 2], nombre[512], err[256];
    if (!*img_ok || !dimg[dic][0] || m->lruta >= sizeof rel) return;
    memcpy(rel, m->ruta, m->lruta);
    rel[m->lruta] = 0;
    snprintf(ruta, sizeof ruta, "%s/%s", dimg[dic], rel);
    if (access(ruta, R_OK)) return; /* falta el archivo local: saltear solo esta imagen */
    /* yomiocr_<carpeta del diccionario>_<ruta con _ en vez de />, solo con caracteres seguros */
    const char *b = strrchr(dimg[dic], '/');
    b = b ? b + 1 : dimg[dic];
    int lb = (int)strlen(b) - 4; /* sin el ".img" */
    snprintf(nombre, sizeof nombre, "yomiocr_%.*s_%.300s", lb > 0 && lb < 100 ? lb : 100, b, rel);
    for (char *c = nombre; *c; c++)
        if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '.' || *c == '-'))
            *c = '_';
    if (anki_subir_archivo(ruta, nombre, err, sizeof err)) {
        fprintf(stderr, "Anki: sin imagen: %s\n", err);
        *img_ok = 0; /* si Anki no contesta, no insistir con el resto de las imágenes */
        return;
    }
    char tag[700];
    if (m->em && m->alto > 0) /* dentro del texto, del alto de la letra */
        snprintf(tag, sizeof tag, "<img src=\"%s\" style=\"height:%gem;vertical-align:middle\">", nombre, m->alto);
    else if (m->em && m->ancho > 0)
        snprintf(tag, sizeof tag, "<img src=\"%s\" style=\"width:%gem;vertical-align:middle\">", nombre, m->ancho);
    else
        snprintf(tag, sizeof tag, "<img src=\"%s\" style=\"max-width:100%%\">", nombre);
    texto_poner(t, tag);
}

/* Un renglón de la glosa en HTML: el texto escapado y las marcas de imagen como <img>. */
static void renglon_html(Texto *t, int dic, const char *p, size_t l, int *img_ok)
{
    while (l) {
        const char *m = memchr(p, '\x01', l);
        size_t n = m ? (size_t)(m - p) : l;
        texto_poner_html(t, p, n);
        p += n;
        l -= n;
        if (!l) break;
        Marca mk = {0};
        size_t lm = leer_marca(p, l, &mk);
        if (!lm) lm = 1; /* \x01 suelto: fuera */
        if (mk.ruta) imagen_html(t, dic, &mk, img_ok);
        p += lm;
        l -= lm;
    }
}

static void glosa_html(Texto *t, int dic, const char *glosa, int *img_ok)
{
    int numeradas = 0, en_lista = 0, abierto = 0; /* abierto: hay un <li> o <div> sin cerrar */
    for (const char *p = glosa; *p;) {
        const char *q = strchr(p, '\n');
        size_t l = q ? (size_t)(q - p) : strlen(p);
        numeradas += numero_acepcion(p, l) > 0;
        p += l + (q ? 1 : 0);
    }
    if (numeradas) {
        texto_poner(t, "<ol>");
        en_lista = 1;
    }
    for (const char *p = glosa; *p;) {
        const char *q = strchr(p, '\n');
        size_t l = q ? (size_t)(q - p) : strlen(p);
        if (strncmp(p, "   ", 3)) { /* las notas (※) no van a Anki */
            int nb = numero_acepcion(p, l);
            if (nb || (numeradas && !abierto) || (!numeradas && !abierto)) {
                if (abierto) texto_poner(t, en_lista ? "</li>" : "</div>");
                texto_poner(t, en_lista ? "<li>" : "<div>");
                abierto = 1;
            } else {
                texto_poner(t, "<br>");
            }
            renglon_html(t, dic, p + nb, l - (size_t)nb, img_ok);
        }
        p += l + (q ? 1 : 0);
    }
    if (abierto) texto_poner(t, en_lista ? "</li>" : "</div>");
    if (en_lista) texto_poner(t, "</ol>");
}

static void agregar_a_anki(int g)
{
    Entrada en = palabra(g);
    int i = grupos[g].m[0]; /* para la oración: lo que cubre la coincidencia */
    /* Significado: las definiciones de todos los diccionarios que traen la palabra, cada bloque con
     * el nombre de su diccionario (como Yomitan) si hay más de uno activo. */
    Texto sig = {0};
    int img_ok = 1;
    for (int k = 0; k < grupos[g].n; k++) {
        int r = grupos[g].m[k];
        if (ndics > 1 && (k == 0 || res[grupos[g].m[k - 1]].dic != res[r].dic)) {
            char esc[256];
            html_escapar(dnombre[res[r].dic], strlen(dnombre[res[r].dic]), esc, sizeof esc);
            texto_poner(&sig, "<div><i>(");
            texto_poner(&sig, esc);
            texto_poner(&sig, ")</i></div>");
        }
        glosa_html(&sig, res[r].dic, entrada_de(r).glosa, &img_ok);
    }
    /* Oración: la línea con la parte encontrada en negrita, sin la basura latina de los costados
     * (subtítulos en romaji/traducción que el OCR pega al japonés). */
    char antes[4096], medio[512], despues[4096], oracion[9000];
    int ini = offs[hit_car], fin = ini + res[i].largo, desde, hasta;
    /* Fuente de juego (juego.h): si hay un juego que habla con yomiocr y la palabra está en una línea que
     * mostró (en pantalla o en su historial), la oración sale de ahí (exacta, sin OCR) y vienen su voz y
     * la captura de ese momento. Si no está (el mouse estaba sobre otra cosa), se usa el OCR. */
    static JuegoDatos fd;
    char sup[512], c_antes[512], c_despues[512];
    JuegoPedido q;
    pedido_juego(g, &q, sup, c_antes, c_despues, sizeof sup);
    q.audio = aj.c_audio[0] != 0;
    q.imagen = aj.c_imagen[0] && strcmp(aj.modo_imagen, "paragraph");
    q.tope_ms = 1500;
    const FuenteJuego *f = juego_pedir(&fd, &q);
    /* la aparición de la palabra con más contexto igual al del OCR (puede estar más de una vez) */
    const char *en_juego = NULL;
    size_t la = strlen(c_antes), mejor = 0;
    for (const char *o = f ? strstr(fd.texto, sup) : NULL; o; o = strstr(o + 1, sup)) {
        size_t n = 0, m = 0;
        while (n < la && o - n > fd.texto && o[-1 - (long)n] == c_antes[la - 1 - n]) n++;
        while (c_despues[m] && o[strlen(sup) + m] == c_despues[m]) m++;
        if (!en_juego || n + m > mejor) { en_juego = o; mejor = n + m; }
    }
    if (f && !en_juego) f = NULL; /* no debería pasar: la fuente la buscó */
    if (!f && fd.abierto[0]) fprintf(stderr, "Anki: «%s» no está en %s: uso el OCR\n", sup, fd.abierto);
    if (f) {
        size_t a = (size_t)(en_juego - fd.texto), b = a + strlen(sup);
        html_escapar(fd.texto, a, antes, sizeof antes);
        html_escapar(sup, strlen(sup), medio, sizeof medio);
        html_escapar(fd.texto + b, strlen(fd.texto + b), despues, sizeof despues);
    } else {
        recortar_oracion(ini, fin, &desde, &hasta);
        if (hasta < fin) hasta = fin; /* la palabra siguió en el renglón de abajo (ver seguir_mouse) */
        html_escapar(texto_linea + desde, (size_t)(ini - desde), antes, sizeof antes);
        html_escapar(texto_linea + ini, (size_t)(fin - ini), medio, sizeof medio);
        html_escapar(texto_linea + fin, (size_t)(hasta - fin), despues, sizeof despues);
    }
    snprintf(oracion, sizeof oracion, "%s<b>%s</b>%s", antes, medio, despues);
    /* Imagen del párrafo: recorte de la línea con algo de aire. */
    Linea *l = &lineas[hit_linea];
    int m = (l->vertical ? l->x1 - l->x0 : l->y1 - l->y0) / 2, x0 = l->x0 - m < 0 ? 0 : l->x0 - m, y0 = l->y0 - m < 0 ? 0 : l->y0 - m;
    int x1 = l->x1 + m > captura.w ? captura.w : l->x1 + m, y1 = l->y1 + m > captura.h ? captura.h : l->y1 + m;
    Imagen par = {0};
    if (captura.rgb && x1 > x0 && y1 > y0) {
        par.w = x1 - x0;
        par.h = y1 - y0;
        par.rgb = malloc((size_t)par.w * (size_t)par.h * 3);
        if (par.rgb)
            for (int y = y0; y < y1; y++)
                memcpy(par.rgb + (size_t)(y - y0) * (size_t)par.w * 3,
                       captura.rgb + ((size_t)y * (size_t)captura.w + (size_t)x0) * 3, (size_t)par.w * 3);
    }
    const Imagen *entera = NULL;
    Imagen juego = {0}; /* la captura que dio la fuente de juego: reemplaza a la de la pantalla */
    if (f && fd.imagen[0]) {
        uint8_t *rgba = imagen_rgba_leer(fd.imagen, 4096, &juego.w, &juego.h);
        if (rgba && (juego.rgb = malloc((size_t)juego.w * (size_t)juego.h * 3))) {
            for (size_t k = 0; k < (size_t)juego.w * (size_t)juego.h; k++) memcpy(juego.rgb + k * 3, rgba + k * 4, 3);
            entera = &juego;
        }
        free(rgba);
    }
    if (!entera) entera = imagen_entera();
    NotaAnki nota = {en.termino, en.lectura, sig.s ? sig.s : "", oracion, entera, par.rgb ? &par : NULL,
                     f && fd.audio[0] ? fd.audio : NULL};
    char err[512] = "";
    long long id = anki_agregar(&nota, err, sizeof err);
    free(par.rgb);
    free(juego.rgb);
    free(sig.s);
    if (id > 0) {
        anki_estado[g] = A_AGREGADA;
        anki_msg[0] = 0;
        fprintf(stderr, "Anki: agregada %s (nota %lld)%s%s%s\n", en.termino, id, f ? ", línea de " : "", f ? f->id : "",
                f && fd.atras ? " (historial)" : "");
    } else {
        anki_estado[g] = A_ERROR;
        snprintf(anki_msg, sizeof anki_msg, "%s", err[0] ? err : "falló sin motivo (avisame)");
        fprintf(stderr, "Anki: %s\n", anki_msg);
    }
}

/* ---------- puntero (solo llega cuando el popup está fijo) ---------- */

static double ptr_x, ptr_y;

static int boton_en(Sup *s, double x, double y)
{
    float bx = (float)(x * s->escala), by = (float)(y * s->escala);
    if (by < recorte_y || by > (float)s->bh - POP_MARCO * (float)s->escala) return -1;
    for (int i = 0; i < nbotones; i++) {
        const Boton *b = &botones[i];
        if (bx >= b->x && bx <= b->x + b->w && by >= b->y && by <= b->y + b->h) return i;
    }
    return -1;
}

static void actualizar_encima(Sup *s)
{
    int e = boton_en(s, ptr_x, ptr_y);
    plat_cursor_forma(e >= 0 ? 1 : 0); /* mano sobre los botones */
    if (e != encima) {
        encima = e;
        sup_pintar(s);
    }
}

static void p_enter(Sup *s, double x, double y)
{
    ptr_x = x;
    ptr_y = y;
    popup_dentro = 1;
    cierre(0);
    actualizar_encima(s);
}
/* Salir del popup no lo cierra de golpe: lo cierra el timer si el mouse se aleja (ver main). */
static void p_leave(Sup *s)
{
    popup_dentro = 0;
    cierre(1);
    if (encima >= 0) {
        encima = -1;
        sup_pintar(s);
    }
}
static void p_motion(Sup *s, double x, double y)
{
    ptr_x = x;
    ptr_y = y;
    actualizar_encima(s);
}
static void p_button(Sup *s, uint32_t b, int apretado)
{
    if (!apretado || b != BOTON_IZQ) return;
    int i = boton_en(s, ptr_x, ptr_y);
    if (i < 0) return;
    int ent = botones[i].entrada, e = anki_estado[ent];
    if (e == A_ENVIANDO) return;
    anki_msg_info = 0; /* lo que salga de este clic es error, salvo el "ya la tenés" */
    if (e == A_EXISTE || e == A_AGREGADA) {
        if (anki_ver(palabra(ent).termino, palabra(ent).lectura, anki_msg, sizeof anki_msg) == 0)
            anki_msg[0] = 0;
    } else {
        /* Antes de agregar, ¿ya la tenés? (salvo que se permitan repetidas) */
        const char *term = palabra(ent).termino;
        int r = aj.duplicados ? 0 : anki_existe(term, palabra(ent).lectura, anki_msg, sizeof anki_msg);
        if (r < 0) {
            anki_estado[ent] = A_ERROR;
            fprintf(stderr, "Anki: %s\n", anki_msg);
        } else if (r > 0) {
            anki_estado[ent] = A_EXISTE;
            snprintf(anki_msg, sizeof anki_msg, "ya tenés «%s»; tocá ✓ para verla", term);
            anki_msg_info = 1;
        } else {
            anki_estado[ent] = A_ENVIANDO; /* que se vea que algo pasa: subir la imagen tarda */
            mostrar(NULL);
            plat_vaciar();
            agregar_a_anki(ent);
        }
    }
    mostrar(NULL);
    actualizar_encima(s);
}
static void p_axis(Sup *s, double v)
{
    /* rueda: 10-15 por clic, unos dos renglones; touchpad: de a poco. El final lo ajusta componer_popup. */
    float ant = desp;
    desp += (float)v * 2.5f;
    if (desp < 0) desp = 0;
    if (desp != ant) {
        encima = -1;
        mostrar(NULL);
        actualizar_encima(s);
    }
}
static const PlatEntrada puntero = {p_enter, p_leave, p_motion, p_button, p_axis, NULL};

/* ---------- bandeja ---------- */

static int pausado, salir;

/* La tecla de los ajustes: que se lea esa, y que la bandeja diga cuál es. */
static void usar_tecla(void)
{
    char t[128];
    plat_tecla_buscar(ajustes_tecla());
    snprintf(t, sizeof t, "Mantené %s sobre texto japonés", ajustes_tecla_nombre());
    tray_ayuda(t);
}

/* La salida de la ventana de configuración va a la nuestra. */
static void config_salida(const char *d, size_t n) { fwrite(d, 1, n, stderr); }
/* Al cerrarla se releen los ajustes: si cambió la tecla, la vieja ya no serviría para releerlos. */
static void config_fin(int codigo)
{
    (void)codigo;
    if (ajustes_cargar() && popup_vivo) {
        ocultar();
        estado = INACTIVO;
        timer(0);
    }
    usar_tecla();
    programar_precarga();
}

static void abrir_config(void)
{
    const char *argv[] = {plat_ejecutable(), "-c", "-f", cfg.fuente, NULL};
    if (plat_proceso(argv, config_salida, config_fin)) plat_lanzar(argv); /* ya hay una abierta (u otro proceso) */
}

static void pedir_salir(void) { salir = 1; }
static int sin_popup(void) { return estado == INACTIVO; }

static void accion_tray(int que)
{
    if (que == TRAY_CONFIG) abrir_config();
    else if (que == TRAY_SALIR) salir = 1;
    else if (que == TRAY_ACTUALIZAR) act_click();
    else if (que == TRAY_PAUSA) {
        pausado = !pausado;
        if (pausado) {
            ocultar();
            estado = INACTIVO;
            timer(0);
        }
        tray_pausado(pausado);
        fprintf(stderr, "%s\n", pausado ? "en pausa" : "activo");
    }
}

/* ---------- archivos ---------- */

/* Los de mida + VOCR6: los que bajó meikipop (su proveedor «mida + VOCR6») o «make modelos-mida». */
static int modelo_mida(const char *archivo, char *o, size_t cap)
{
    snprintf(o, cap, "%.3000s/meikipop/models/mida_vocr6/%.200s", plat_dir_datos(), archivo);
    if (!access(o, R_OK)) return 0;
    char rel[256];
    snprintf(rel, sizeof rel, "modelos/%s", archivo);
    return datos_hay(rel, o, cap);
}

/* Busca datos en ~/.local/share/yomiocr, al lado del ejecutable (data/) y en /usr/share/yomiocr. */
/* Los modelos: los de meikipop (caché de huggingface) o los bajados con «make modelos». */
static int modelo(const char *repo, const char *archivo, char *o, size_t cap)
{
    /* .../models--rtr46--<repo>/snapshots/<cualquiera>/<archivo> */
    char snaps[PATH_MAX];
    snprintf(snaps, sizeof snaps, "%s/.cache/huggingface/hub/models--rtr46--%s/snapshots", plat_home(), repo);
    DIR *d = opendir(snaps);
    if (d) {
        struct dirent *e;
        int ok = 0;
        while (!ok && (e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            snprintf(o, cap, "%.2000s/%.200s/%.200s", snaps, e->d_name, archivo);
            ok = !access(o, R_OK);
        }
        closedir(d);
        if (ok) return 0;
    }
    char rel[256];
    snprintf(rel, sizeof rel, "modelos/%s", archivo);
    return datos_ruta(rel, o, cap);
}

/* ---------- main ---------- */

/* Abre los diccionarios activos de la lista (o el de -d). */
static void cargar_diccionarios(void)
{
    for (int i = 0; i < ndics; i++) dic_cerrar(&dics[i]);
    for (int i = 0; i < nfreqs; i++) dic_cerrar(&freqs[i]);
    ndics = nfreqs = 0;
    if (dic_fijo) {
        if (!dic_abrir(&dics[0], dic_fijo)) {
            snprintf(dnombre[0], sizeof dnombre[0], "%s", dic_fijo);
            ndics = 1;
        }
        return;
    }
    dics_ver = dics_version();
    DicInfo l[MAX_DICS];
    int n = dics_leer(l, MAX_DICS);
    for (int i = 0; i < n; i++)
        if (l[i].activo && !dic_abrir(&dics[ndics], l[i].ruta)) {
            if (dics[ndics].frecuencias) { /* va a la otra lista */
                freqs[nfreqs] = dics[ndics];
                dics_nombre_corto(l[i].nombre, fnombre[nfreqs], sizeof fnombre[nfreqs]);
                nfreqs++;
                memset(&dics[ndics], 0, sizeof dics[ndics]);
                continue;
            }
            dics_nombre_corto(l[i].nombre, dnombre[ndics], sizeof dnombre[ndics]);
            /* las imágenes que extrajo el importador: x.ydx -> x.img/ */
            struct stat st;
            dics_carpeta_img(l[i].ruta, dimg[ndics], sizeof dimg[ndics]);
            if (stat(dimg[ndics], &st) || !S_ISDIR(st.st_mode)) dimg[ndics][0] = 0;
            ndics++;
        }
    if (cfg.verbose || !ndics)
        fprintf(stderr, ndics ? "%d diccionario(s) activo(s)\n"
                              : "sin diccionarios activos: agregá uno en yomiocr -c, pestaña Diccionarios\n",
                ndics);
}

int main(int argc, char **argv)
{
    salir = pausado = 0;
    estado = INACTIVO;
    popup_vivo = marca_viva = popup_dentro = 0;
    cache_valida = 0;
    nlineas = 0;
    hit_linea = hit_car = -1;
    optind = 1;
    char ruta_reglas[PATH_MAX];
    const char *pd = NULL, *prueba_arg = NULL;
    int o, config = 0;
    while ((o = getopt(argc, argv, "d:f:vt:chV")) != -1) {
        if (o == 'c') config = 1;
        else if (o == 'd') pd = optarg;
        else if (o == 't') prueba_arg = optarg;
        else if (o == 'f') cfg.fuente = optarg;
        else if (o == 'v') cfg.verbose = 1;
        else if (o == 'V') {
            printf("yomiocr %s\n", YOMI_VERSION);
            return 0;
        } else {
            fprintf(stderr, "uso: %s [-c] [-v] [-V] [-d dic.ydx] [-f fuente] [-t captura.ppm:x,y]\n"
                            "  (sin opciones) queda en la bandeja; mantené Shift (u otra tecla, ver -c) sobre texto japonés\n"
                            "  -c  ventana de configuración\n"
                            "  -v  tiempos de cada paso\n"
                            "  -V  la versión\n"
                            "  -t  prueba sin Hyprland: la imagen hace de captura y (x,y) de mouse\n", argv[0]);
            return o == 'h' ? 0 : 2;
        }
    }
    if (config) {
        if (plat_una_instancia("yomiocr-config")) return 0; /* ya está abierta */
        return ajustes_ventana(cfg.fuente);
    }
    if (!prueba_arg && plat_una_instancia("yomiocr")) {
        fprintf(stderr, "ya hay un yomiocr corriendo\n");
        return 1;
    }
    ajustes_cargar();
    usar_tecla();
    dic_fijo = pd;
    if (datos_ruta("deconjugator.json", ruta_reglas, sizeof ruta_reglas) ||
        modelo("meiki.text.detect.v0", "meiki.text.detect.v0.1.960x544.onnx", ruta_det, sizeof ruta_det) ||
        modelo("meiki.txt.recognition.v0", "meiki.text.rec.v0.960x32.onnx", ruta_rec, sizeof ruta_rec))
        return 1;
    if (modelo("meiki.txt.recognition.v0", "meiki.text.rec.v0.vertical.32x480.onnx", ruta_vrec, sizeof ruta_vrec)) {
        ruta_vrec[0] = 0; /* no es obligatorio: sin él, solo texto horizontal */
        fprintf(stderr, "(texto vertical deshabilitado: corré make modelos para bajar el modelo)\n");
    }
    cargar_diccionarios();
    if ((dic_fijo && !ndics) || !(dc = deconj_cargar(ruta_reglas)) ||
        (!fuente && !(fuente = fuente_abrir(cfg.fuente))) || plat_iniciar(&puntero))
        return 1;
    popup.pintar = pintar;
    popup.refrescar = refrescar;
    marca.pintar = pintar_marca;
    tema_cargar();
    anki_on = aj.anki;

    if (prueba_arg) { /* imagen como captura + mouse fijo: todo el camino salvo grim/IPC/evdev */
        char ruta[PATH_MAX];
        int px, py;
        const char *dos = strrchr(prueba_arg, ':');
        if (!dos || sscanf(dos + 1, "%d,%d", &px, &py) != 2) return 2;
        snprintf(ruta, sizeof ruta, "%.*s", (int)(dos - prueba_arg), prueba_arg);
        if (imagen_leer_ppm(ruta, &captura)) return 1;
        mon = (Monitor){"", 0, 0, captura.w, captura.h, 1.0};
        prueba = 1;
        estado = ESCANEANDO;
        if (asegurar_ocr()) return 1;
        double t = ms();
        nlineas = ocr_detectar(ocr, &captura, lineas, 64);
        fprintf(stderr, "prueba: detección %.0f ms, %d líneas\n", ms() - t, nlineas);
        seguir_mouse(px, py);
        plat_sincronizar();
        if (popup_vivo) fijar();
    } else if (plat_shift_iniciar(cfg.verbose)) {
        return 1;
    }
    int hay_tray = !prueba && tray_iniciar(fuente, accion_tray) == 0;
    fprintf(stderr, "listo: mantené %s sobre texto japonés%s%s\n", ajustes_tecla_nombre(), anki_on ? " (Anki habilitado)" : "",
            prueba || hay_tray ? "" : " (sin bandeja)");

    int antes = 0, codigo = 0, doble = 0;
    double soltada = -1e9; /* cuándo se soltó la tecla la última vez */
    programar_precarga();
    act_iniciar(cfg.verbose, pedir_salir, sin_popup);
    /* la primera, un rato después de arrancar (y esa puede instalar sola); después, dos veces por día */
    if (!prueba) plat_timer(T_ACTUALIZAR, 20000, 12 * 3600 * 1000);
    int buscadas = 0;
    while (!salir) {
        int r = plat_esperar(-1);
        if (r < 0) {
            codigo = 1;
            break;
        }
        if (r & PLAT_SALIR) break;
        if (r & (1 << T_DESCARGA)) descargar_ocr();
        if (r & (1 << T_PRECARGA)) precargar();
        if (r & (1 << T_ACTUALIZAR)) act_buscar(!buscadas++);
        if (estado == INACTIVO) act_pendiente();
        if ((r & (1 << T_CERRAR)) && estado == FIJO && !popup_dentro) {
            ocultar();
            estado = INACTIVO;
            timer(0);
        }
        int ahora = !pausado && plat_shift();
        if (ahora && !antes) { /* tecla apretada: nueva captura */
            /* popup solo con la tecla apretada: dos toques seguidos lo dejan fijo (para Anki) */
            doble = ms() - soltada < 400;
            /* "|" a propósito (sin cortocircuito): tema_cargar() siempre corre para releer noctalia */
            if ((ajustes_cargar() | tema_cargar()) && popup_vivo) ocultar();
            usar_tecla();
            if (!dic_fijo && dics_version() != dics_ver) { /* se cambió la lista en la configuración */
                if (popup_vivo) ocultar();
                nres = ngrupos = 0;
                cargar_diccionarios();
            }
            anki_on = aj.anki;
            estado = ESCANEANDO;
            escanear();
            programar_descarga();
            timer(1);
            r |= 1 << T_SEGUIR; /* buscar ya (abajo), sin esperar el primer tick del timer */
        } else if (!ahora && antes && estado == ESCANEANDO) { /* soltado: fijar o terminar */
            soltada = ms();
            if (popup_vivo && (!aj.solo_apretada || doble)) {
                fijar();
                timer_fijo();
                cierre_auto = !aj.solo_apretada;
                if (!popup_dentro) cierre(1);
            } else {
                if (popup_vivo && aj.copiar_oracion) copiar_oracion();
                ocultar();
                estado = INACTIVO;
                timer(0);
            }
        }
        antes = ahora;

        if ((r & (1 << T_SEGUIR)) && !prueba) {
            int cx, cy;
            if (estado == ESCANEANDO && !plat_cursor(&cx, &cy)) seguir_mouse(cx, cy);
            else if (estado == FIJO && !popup_dentro && !plat_cursor(&cx, &cy) && lejos_del_popup(cx, cy)) {
                ocultar();
                estado = INACTIVO;
                timer(0);
            }
        }
    }
    ocultar();
    sup_destruir(&popup);
    sup_destruir(&marca);
    tray_cerrar();
    ocr_cerrar(ocr);
    ocr = NULL;
    deconj_liberar(dc);
    dc = NULL;
    for (int i = 0; i < ndics; i++) dic_cerrar(&dics[i]);
    for (int i = 0; i < nfreqs; i++) dic_cerrar(&freqs[i]);
    ndics = nfreqs = 0;
    imagen_liberar(&captura);
    imagen_liberar(&pantalla);
    captura.w = captura.h = pantalla.w = pantalla.h = 0;
    capturar_liberar();
    if (codigo) plat_explicar_error();
    return codigo;
}
