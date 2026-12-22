// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "ajustes.h"

#include <errno.h>
#include <libgen.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "anki.h"
#include "dic.h"
#include "diccionarios.h"
#include "plat.h"
#include "juego.h"
#include "popup_ui.h"
#include "tema.h"
#include "texto.h"
#include "utf8.h"

Ajustes aj = {
    .tecla = "shift", .px_titulo = 22, .px_glosa = 15, .ancho = 460, .alto_max = 560, .max_resultados = 10, .descargar_min = 5, .cerrar_seg = 4, .motor_ocr = "meikiocr", .actualizar = "instalar", .zona = "1280x720", .tema = "yomiocr", .opacidad = 96, .blur = 1, .resaltar = 1,
    .color_fondo = "#1c1c25", .color_texto = "#e3e3e8", .color_acento = "#8a8ab8",
    .anki = 0, .anki_url = "http://127.0.0.1:8765", .mazo = "Default", .modelo = "Basic",
    .c_palabra = "Front", .c_significado = "Back", .modo_imagen = "paragraph", .etiquetas = "yomiocr", .fuente = "auto",
    .url_audio = "https://assets.languagepod101.com/dictionary/japanese/audiomp3.php?kanji={term}&kana={reading}",
    .duplicados = 0, .alcance_mazo = 1,
};

/* ---------- la tabla: archivo, ventana y límites salen de acá ---------- */

enum { NUM, SINO, OPCION, LISTA, TEXTO, COLOR };
enum { P_POPUP, P_ANKI, P_DICS, P_OCR }; /* pestañas (en pantalla: Popup, OCR, Anki, Diccionarios) */
enum { L_MAZOS, L_MODELOS, L_CAMPOS }; /* listas que se le piden a Anki */

typedef struct {
    const char *clave, *etiqueta, *unidad;
    int tipo, pestana;
    int *v, min, max, paso;           /* NUM, SINO */
    char *s;                          /* OPCION, LISTA, TEXTO */
    size_t cap;
    const char *const *valores;       /* OPCION: lo que se guarda... */
    const char *const *nombres;       /* ...y lo que se muestra */
    int lista;                        /* LISTA: de dónde salen las opciones */
    int vacio_ok;                     /* LISTA: se puede dejar sin campo */
} Fila;

static const char *const modos[] = {"paragraph", "fullscreen", "both", NULL};
static const char *const modos_n[] = {"la línea", "la pantalla", "las dos", NULL};
static const char *const zonas[] = {"pantalla", "1920x1080", "1280x720", "960x540", NULL};
static const char *const zonas_n[] = {"toda la pantalla", "grande (1920×1080)", "media (1280×720)", "chica (960×540)", NULL};
static const char *const temas[] = {"yomiocr", "sistema", "propio", NULL};
static const char *const temas_n[] = {"yomiocr", "del sistema (noctalia)", "propio", NULL};
/* en el orden de BUSCAR_... de plat.h */
static const char *const teclas[] = {"shift", "ctrl", "alt", "raton_atras", "raton_adelante", NULL};
static const char *const teclas_n[] = {"Shift", "Ctrl", "Alt", "mouse: botón de atrás", "mouse: botón de adelante", NULL};
static const char *const motores[] = {"meikiocr", "mida", NULL};
static const char *const motores_n[] = {"meikiocr", "mida + VOCR6", NULL};
#ifdef _WIN32
static const char *const actualizaciones[] = {"instalar", "avisar", "no", NULL};
static const char *const actualizaciones_n[] = {"instalarlas solas", "solo avisar", "no buscar", NULL};
#else /* en Linux no se instala nada: avisa (y el menú abre la página del release) */
static const char *const actualizaciones[] = {"instalar", "no", NULL};
static const char *const actualizaciones_n[] = {"avisar", "no buscar", NULL};
#endif
static const char *const fuentes[] = {"auto", "ccrt", "no", NULL};
static const char *const fuentes_n[] = {"la que esté abierta", "solo ccrt", "ninguna (solo OCR)", NULL};
static const char *const alcances[] = {"1", "0", NULL};
static const char *const alcances_n[] = {"en el mazo", "en toda la colección", NULL};

#define S(campo) .s = aj.campo, .cap = sizeof aj.campo
static const Fila filas[] = {
    {"tecla", "Tecla para buscar", "", OPCION, 0, S(tecla), .valores = teclas, .nombres = teclas_n},
    {"tam_titulo", "Letra del término", "px", NUM, 0, &aj.px_titulo, 14, 40, 1},
    {"tam_texto", "Letra de las definiciones", "px", NUM, 0, &aj.px_glosa, 10, 30, 1},
    {"ancho", "Ancho del popup", "px", NUM, 0, &aj.ancho, 300, 900, 20},
    {"alto_max", "Alto máximo del popup", "px", NUM, 0, &aj.alto_max, 200, 1200, 40},
    {"resultados", "Entradas como máximo", "", NUM, 0, &aj.max_resultados, 1, 20, 1},
    {"zona", "Zona que se lee", "", OPCION, 0, S(zona), .valores = zonas, .nombres = zonas_n},
    {"tema", "Colores", "", OPCION, 0, S(tema), .valores = temas, .nombres = temas_n},
    {"opacidad", "Opacidad del fondo", "%", NUM, 0, &aj.opacidad, 50, 100, 2},
    {"blur", "Difuminar lo de atrás", "", SINO, 0, &aj.blur},
    {"resaltar", "Resaltar la palabra", "", SINO, 0, &aj.resaltar},
    {"solo_apretada", "Solo con la tecla apretada", "", SINO, 0, &aj.solo_apretada},
    {"cerrar_seg", "Cerrar el popup fijo tras", "s", NUM, 0, &aj.cerrar_seg, 0, 30, 1},
    {"copiar_oracion", "Copiar la oración al soltar la tecla", "", SINO, 0, &aj.copiar_oracion},
    {"color_fondo", "Color: fondo", "", COLOR, 0, S(color_fondo)},
    {"color_texto", "Color: texto", "", COLOR, 0, S(color_texto)},
    {"color_acento", "Color: acento", "", COLOR, 0, S(color_acento)},

    {"descargar_min", "Descargar los modelos sin uso tras", "min", NUM, P_OCR, &aj.descargar_min, 0, 60, 1},
    {"motor_ocr", "Motor", "", OPCION, P_OCR, S(motor_ocr), .valores = motores, .nombres = motores_n},
    {"ocr_gpu", "Detección en la GPU", "", SINO, P_OCR, &aj.ocr_gpu},
    {"hilos_ocr", "Hilos en la CPU", "", NUM, P_OCR, &aj.hilos_ocr, 0, 32, 1},
    {"actualizar", "Versiones nuevas", "", OPCION, P_OCR, S(actualizar), .valores = actualizaciones,
     .nombres = actualizaciones_n},

    {"anki", "Botones de Anki", "", SINO, 1, &aj.anki},
    {"anki_url", "AnkiConnect", "", TEXTO, 1, S(anki_url)},
    {"anki_clave", "Clave de AnkiConnect", "", TEXTO, 1, S(anki_clave)},
    {"anki_mazo", "Mazo", "", LISTA, 1, S(mazo), .lista = L_MAZOS},
    {"anki_tipo", "Tipo de nota", "", LISTA, 1, S(modelo), .lista = L_MODELOS},
    {"campo_palabra", "Campo: palabra", "", LISTA, 1, S(c_palabra), .lista = L_CAMPOS},
    {"campo_lectura", "Campo: lectura", "", LISTA, 1, S(c_lectura), .lista = L_CAMPOS, .vacio_ok = 1},
    {"campo_significado", "Campo: significado", "", LISTA, 1, S(c_significado), .lista = L_CAMPOS, .vacio_ok = 1},
    {"campo_oracion", "Campo: oración", "", LISTA, 1, S(c_oracion), .lista = L_CAMPOS, .vacio_ok = 1},
    {"campo_imagen", "Campo: imagen", "", LISTA, 1, S(c_imagen), .lista = L_CAMPOS, .vacio_ok = 1},
    {"imagen", "Imagen de", "", OPCION, 1, S(modo_imagen), .valores = modos, .nombres = modos_n},
    {"campo_audio", "Campo: voz del juego", "", LISTA, 1, S(c_audio), .lista = L_CAMPOS, .vacio_ok = 1},
    {"campo_audio_palabra", "Campo: audio de la palabra", "", LISTA, 1, S(c_audio_palabra), .lista = L_CAMPOS, .vacio_ok = 1},
    {"audio_palabra", "Audio de la palabra de", "", TEXTO, 1, S(url_audio)},
    {"fuente", "Línea, voz y captura del juego", "", OPCION, 1, S(fuente), .valores = fuentes, .nombres = fuentes_n},
    {"etiquetas", "Etiquetas", "", TEXTO, 1, S(etiquetas)},
    {"duplicados", "Permitir repetidas", "", SINO, 1, &aj.duplicados},
    {"repetidas_en", "Buscar repetidas", "", OPCION, 1, .v = &aj.alcance_mazo, .valores = alcances,
     .nombres = alcances_n},
};
#undef S
#define NFILAS (int)(sizeof filas / sizeof filas[0])

int ajustes_tecla(void)
{
    for (int i = 0; teclas[i]; i++)
        if (!strcmp(aj.tecla, teclas[i])) return i;
    return 0;
}

const char *ajustes_tecla_nombre(void) { return teclas_n[ajustes_tecla()]; }

const char *ajustes_ruta(void)
{
    static char r[512];
    if (!r[0]) {
        snprintf(r, sizeof r, "%.480s/yomiocr/config.ini", plat_dir_config());
    }
    return r;
}

static void recortar(char *s)
{
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n && strchr(" \t\r\n", s[n - 1])) s[--n] = 0;
}

static int limitar(const Fila *f, int v) { return v < f->min ? f->min : v > f->max ? f->max : v; }

/* Asigna el valor de texto `v` a la fila (validando). */
static void poner(const Fila *f, const char *v)
{
    if (f->tipo == NUM) *f->v = limitar(f, atoi(v));
    else if (f->tipo == SINO) *f->v = !strcasecmp(v, "true") || !strcmp(v, "1") || !strcasecmp(v, "sí");
    else if (f->tipo == OPCION && f->v) *f->v = atoi(v) != 0;
    else if (f->tipo == OPCION) {
        for (int i = 0; f->valores[i]; i++)
            if (!strcmp(v, f->valores[i])) snprintf(f->s, f->cap, "%s", v);
    } else snprintf(f->s, f->cap, "%s", v);
}

/* La primera vez: la sección [Anki] de meikipop, con sus mismos nombres de clave. */
static void importar_meikipop(void)
{
    static const char *const mapa[][2] = {
        {"anki_enabled", "anki"},          {"anki_url", "anki_url"},
        {"anki_deck", "anki_mazo"},        {"anki_model", "anki_tipo"},
        {"anki_field_expression", "campo_palabra"}, {"anki_field_reading", "campo_lectura"},
        {"anki_field_meaning", "campo_significado"}, {"anki_field_sentence", "campo_oracion"},
        {"anki_field_picture", "campo_imagen"}, {"anki_picture_mode", "imagen"},
        {"anki_tags", "etiquetas"},        {"anki_allow_duplicates", "duplicados"},
    };
    char ruta[512], linea[512];
    snprintf(ruta, sizeof ruta, "%.480s/.config/meikipop/config.ini", plat_home());
    FILE *f = fopen(ruta, "r");
    if (!f) return;
    int en_anki = 0;
    while (fgets(linea, sizeof linea, f)) {
        recortar(linea);
        if (linea[0] == '[') {
            en_anki = !strncasecmp(linea, "[Anki]", 6);
            continue;
        }
        char *eq = strchr(linea, '=');
        if (!en_anki || !eq) continue;
        *eq = 0;
        char *k = linea, *v = eq + 1;
        recortar(k);
        recortar(v);
        if (!strcmp(k, "anki_duplicate_scope")) aj.alcance_mazo = !strcmp(v, "deck");
        for (size_t m = 0; m < sizeof mapa / sizeof mapa[0]; m++)
            if (!strcmp(k, mapa[m][0]))
                for (int i = 0; i < NFILAS; i++)
                    if (!strcmp(filas[i].clave, mapa[m][1])) poner(&filas[i], v);
    }
    fclose(f);
    fprintf(stderr, "ajustes: importé la config de Anki de %s\n", ruta);
}

int ajustes_cargar(void)
{
    static long long visto;
    long long t = plat_mtime_ns(ajustes_ruta());
    if (!t) { /* no existe: primera vez */
        importar_meikipop();
        ajustes_guardar();
        if (!(visto = plat_mtime_ns(ajustes_ruta()))) return 0;
        return 1;
    }
    if (t == visto) return 0;
    visto = t;
    FILE *f = fopen(ajustes_ruta(), "r");
    if (!f) return 0;
    char linea[512];
    while (fgets(linea, sizeof linea, f)) {
        char *eq = strchr(linea, '=');
        if (linea[0] == '#' || !eq) continue;
        *eq = 0;
        char *k = linea, *v = eq + 1;
        recortar(k);
        recortar(v);
        for (int i = 0; i < NFILAS; i++)
            if (!strcmp(k, filas[i].clave)) poner(&filas[i], v);
    }
    fclose(f);
    return 1;
}

int ajustes_guardar(void)
{
    char dir[512], tmp[600];
    snprintf(dir, sizeof dir, "%s", ajustes_ruta());
    *strrchr(dir, '/') = 0;
    for (char *p = dir + 1; *p; p++) /* mkdir -p */
        if (*p == '/') {
            *p = 0;
            plat_mkdir(dir);
            *p = '/';
        }
    plat_mkdir(dir);
    /* Se escribe a un temporal y se renombra: quien lo lea nunca ve un archivo a medias. */
    snprintf(tmp, sizeof tmp, "%s.tmp", ajustes_ruta());
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "# yomiocr: se edita con «yomiocr -c» (o a mano; se relee al apretar la tecla para buscar)\n");
    for (int i = 0; i < NFILAS; i++) {
        const Fila *fl = &filas[i];
        if (!i || fl->pestana != filas[i - 1].pestana)
            fprintf(f, "\n[%s]\n", fl->pestana == P_OCR ? "ocr" : fl->pestana == P_ANKI ? "anki" : "popup");
        if (fl->tipo == NUM || fl->tipo == SINO || (fl->tipo == OPCION && fl->v)) fprintf(f, "%s = %d\n", fl->clave, *fl->v);
        else fprintf(f, "%s = %s\n", fl->clave, fl->s);
    }
    if (fclose(f)) return -1;
    return plat_renombrar(tmp, ajustes_ruta());
}

/* ---------- la ventana ---------- */

#define W_FILAS 600 /* la columna de ajustes; a la derecha va la vista previa */
#define W_PREV 420
#define W (W_FILAS + W_PREV)
#define FILA_ALTO 34
#define Y_FILAS 100
#define NFILAS_PESTANA 18 /* Popup: 17 con tema propio (14 sin); OCR: 5; Anki: 18 */
#define ALTO (Y_FILAS + NFILAS_PESTANA * FILA_ALTO + 96)
#define X_CTRL (W_FILAS - 20 - 260) /* donde empiezan los controles */
#define W_CTRL 260

/* La ventana usa el mismo tema que el popup (tema.h). */
#define C_FONDO (tema.fondo | 0xffu)
#define C_TXT tema.glosa
#define C_TENUE tema.nota
#define C_BOTON tema.boton
#define C_ENCIMA tema.boton_encima
#define C_SI tema.boton_ok
#define C_CAMPO tema.campo
#define C_CAMPO_ACTIVO tema.borde_fijo
#define C_OK tema.info
#define C_MAL tema.aviso
#define C_LINEA tema.separador

enum { B_MENOS, B_MAS, B_SINO, B_ANT, B_SIG, B_TEXTO, B_PESTANA, B_PROBAR,
       B_DIC_ACT, B_DIC_SUBIR, B_DIC_BAJAR, B_DIC_BORRAR, B_DIC_AGREGAR }; /* B_DIC_*: fila = diccionario */
typedef struct { float x, y, w, h; int tipo, fila; } Btn;

static Fuente *fuente;
static Glifos gl;
static Btn btn[4 * NFILAS + 8];
static int nbtn, encima = -1, pestana, editando = -1;
static double px_, py_;
static char estado_anki[600];
static int anki_bien = -1;
static char estado_juegos[300]; /* qué fuentes de juego (juego.h) responden, al tocar «Probar Anki» */

/* Opciones que trae Anki (mazos, tipos de nota, campos del tipo elegido). */
#define MAX_OPC 128
static char opciones[3][MAX_OPC][128];
static int nopciones[3], listas_cargadas;

/* Muestras de color (filas COLOR) y la vista previa: rectángulos que se dibujan antes del texto. */
typedef struct { float x, y, w, h, r; uint32_t c; float marco; } Rect; /* marco > 0: solo el contorno */
static Rect rects[32];
static int nrects;
static float prev_x, prev_y, prev_w, prev_h; /* caja de la vista previa (para el fondo cuadriculado) */
static char antes_edicion[256]; /* para cancelar con Escape o volver atrás un color mal escrito */

/* ---------- pestaña Diccionarios ---------- */

static DicInfo dl[MAX_DICS];
static int ndl, borrar_pend = -1;
static uint32_t dl_entradas[MAX_DICS];
static int dl_freq[MAX_DICS]; /* de frecuencias (JPDB...): no tienen definiciones */
static double dl_mb[MAX_DICS];
static char estado_dic[600];
static int dic_bien = -1;
/* importación en curso: python3 importar.py en un proceso aparte (plat_proceso) */
static int imp_activo;
static int imp_novedad; /* llegó salida o terminó: redibujar */
static char imp_tmp[PATH_MAX], imp_zip[PATH_MAX], imp_sal[8192];
static size_t imp_n;
static time_t imp_t0;

static void recargar_dics(void)
{
    ndl = dics_leer(dl, MAX_DICS);
    for (int i = 0; i < ndl; i++) {
        Dic d = {0};
        dl_entradas[i] = 0;
        dl_mb[i] = 0;
        dl_freq[i] = 0;
        if (!dic_abrir(&d, dl[i].ruta)) {
            dl_entradas[i] = d.nentradas;
            dl_freq[i] = d.frecuencias;
            dl_mb[i] = (double)d.tam / 1e6;
            dic_cerrar(&d);
        }
    }
}

static void guardar_dics(void)
{
    if (dics_guardar(dl, ndl)) {
        snprintf(estado_dic, sizeof estado_dic, "no pude escribir la lista de diccionarios");
        dic_bien = 0;
    }
    recargar_dics();
}

/* Cuántos diccionarios activos de palabras (los de frecuencias no cuentan: no tienen definiciones). */
static int activos(void)
{
    int n = 0;
    for (int i = 0; i < ndl; i++) n += dl[i].activo && !dl_freq[i];
    return n;
}

/* Índice en dl del n-ésimo activo de palabras (o de frecuencias), -1 si no hay tantos. */
static int activo_n(int n, int freq)
{
    for (int i = 0; i < ndl; i++)
        if (dl[i].activo && dl_freq[i] == freq && n-- == 0) return i;
    return -1;
}

/* Nombre de archivo para el índice: el del .zip con solo letras, números, - y _ ("[Bilingual]
 * Jitendex (Recommended).zip" -> "Bilingual_Jitendex_Recommended.ydx"), sin pisar otro. */
static int ruta_destino(const char *zip, char *o, size_t cap)
{
    const char *c = dics_carpeta();
    if (!c) return -1;
    char tmp[PATH_MAX], base[128];
    snprintf(tmp, sizeof tmp, "%s", zip);
    const char *b = basename(tmp);
    size_t k = 0, l = strlen(b);
    if (l > 4 && !strcasecmp(b + l - 4, ".zip")) l -= 4;
    for (size_t i = 0; i < l && k + 1 < sizeof base; i++) {
        unsigned char c = (unsigned char)b[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-';
        if (ok) base[k++] = (char)c;
        else if (k && base[k - 1] != '_') base[k++] = '_';
    }
    while (k && base[k - 1] == '_') k--;
    base[k] = 0;
    if (!k) snprintf(base, sizeof base, "diccionario");
    snprintf(o, cap, "%s/%s.ydx", c, base);
    for (int n = 2; !access(o, F_OK) && n < 100; n++) snprintf(o, cap, "%s/%s-%d.ydx", c, base, n);
    return 0;
}

static void salida_importacion(const char *datos, size_t n);
static void fin_importacion(int codigo);

static void importar(const char *zip)
{
    if (imp_activo) return;
    if (ndl >= MAX_DICS) {
        snprintf(estado_dic, sizeof estado_dic, "ya hay %d diccionarios: borrá alguno antes", MAX_DICS);
        dic_bien = 0;
        return;
    }
    /* el importador: el instalado o, sin instalar, el de tools/ junto al binario */
    char script[PATH_MAX], exe[PATH_MAX];
    snprintf(exe, sizeof exe, "%s", plat_ejecutable());
    snprintf(script, sizeof script, "%s/tools/importar.py", dirname(exe));
    if (access(script, R_OK) && datos_ruta("importar.py", script, sizeof script)) {
        snprintf(estado_dic, sizeof estado_dic, "no encuentro importar.py (¿hiciste make install?)");
        dic_bien = 0;
        return;
    }
    const char *c = dics_carpeta();
    if (!c) {
        snprintf(estado_dic, sizeof estado_dic, "no pude crear la carpeta de diccionarios");
        dic_bien = 0;
        return;
    }
    snprintf(imp_tmp, sizeof imp_tmp, "%s/.importando-%d.ydx", c, (int)getpid());
    snprintf(imp_zip, sizeof imp_zip, "%s", zip);
    const char *argv[] = {PLAT_PYTHON, "-I", script, imp_tmp, imp_zip, NULL};
    imp_n = 0;
    if (plat_proceso(argv, salida_importacion, fin_importacion)) {
        snprintf(estado_dic, sizeof estado_dic, "no pude lanzar el importador");
        dic_bien = 0;
        return;
    }
    imp_activo = 1;
    imp_t0 = time(NULL);
    estado_dic[0] = 0;
    dic_bien = -1;
}

/* Terminó el importador: si salió bien, el índice va a la carpeta y a la lista (activo, al final). */
static void fin_importacion(int codigo)
{
    imp_activo = 0;
    imp_novedad = 1;
    imp_sal[imp_n] = 0;
    char titulo[128] = "", ultima[300] = "";
    for (char *ln = imp_sal, *sig; ln && *ln; ln = sig) {
        sig = strchr(ln, '\n');
        if (sig) *sig++ = 0;
        size_t l = strlen(ln);
        if (l && ln[l - 1] == '\r') ln[l - 1] = 0; /* Python en Windows escribe \r\n */
        if (!strncmp(ln, "TITULO\t", 7)) snprintf(titulo, sizeof titulo, "%s", ln + 7);
        else if (ln[0]) snprintf(ultima, sizeof ultima, "%.299s", ln); /* el error suele ser la última línea */
    }
    int ok = codigo == 0 && !access(imp_tmp, R_OK);
    char dest[PATH_MAX], img_tmp[PATH_MAX], img_dest[PATH_MAX];
    if (ok) {
        ok = !ruta_destino(imp_zip, dest, sizeof dest) && !plat_renombrar(imp_tmp, dest);
    }
    if (ok) { /* las imágenes, si trae */
        dics_carpeta_img(imp_tmp, img_tmp, sizeof img_tmp);
        dics_carpeta_img(dest, img_dest, sizeof img_dest);
        dics_borrar_img(dest); /* restos de uno viejo con el mismo nombre */
        if (!access(img_tmp, F_OK) && plat_renombrar(img_tmp, img_dest)) {
            unlink(dest);
            ok = 0;
        }
    }
    if (!ok) {
        unlink(imp_tmp);
        dics_borrar_img(imp_tmp);
        if (codigo == 127) snprintf(estado_dic, sizeof estado_dic, "no encontré %s", PLAT_PYTHON);
        else snprintf(estado_dic, sizeof estado_dic, "no se pudo importar: %s", ultima[0] ? ultima : "falló sin motivo");
        dic_bien = 0;
        return;
    }
    if (!titulo[0]) {
        char copia[PATH_MAX]; /* basename() de libgen puede modificar lo que recibe */
        snprintf(copia, sizeof copia, "%s", dest);
        snprintf(titulo, sizeof titulo, "%s", basename(copia));
    }
    recargar_dics(); /* la lista pudo cambiar mientras importaba */
    /* recargar_dics ya lo encuentra suelto en la carpeta (con el nombre del archivo): ponerle el título */
    for (int i = 0; i < ndl; i++)
        if (!strcmp(dl[i].ruta, dest)) {
            snprintf(dl[i].nombre, sizeof dl[i].nombre, "%s", titulo);
            dl[i].activo = 1;
            guardar_dics();
            snprintf(estado_dic, sizeof estado_dic, "Listo: «%s» (%u entradas). Se usa desde la próxima búsqueda.", titulo,
                     dl_entradas[i]);
            dic_bien = 1;
            return;
        }
    if (ndl >= MAX_DICS) {
        unlink(dest);
        dics_borrar_img(dest);
        snprintf(estado_dic, sizeof estado_dic, "ya hay %d diccionarios: borrá alguno antes", MAX_DICS);
        dic_bien = 0;
        return;
    }
    DicInfo *d = &dl[ndl++];
    snprintf(d->nombre, sizeof d->nombre, "%s", titulo);
    snprintf(d->ruta, sizeof d->ruta, "%s", dest);
    d->activo = 1;
    guardar_dics();
    snprintf(estado_dic, sizeof estado_dic, "Listo: «%s» (%u entradas). Se usa desde la próxima búsqueda.", titulo,
             ndl ? dl_entradas[ndl - 1] : 0);
    dic_bien = 1;
}

static void salida_importacion(const char *datos, size_t n)
{
    imp_novedad = 1;
    while (n) {
        if (imp_n + 1 >= sizeof imp_sal) { /* se queda con la segunda mitad: el final es lo que importa */
            memmove(imp_sal, imp_sal + sizeof imp_sal / 2, imp_n - sizeof imp_sal / 2);
            imp_n -= sizeof imp_sal / 2;
        }
        size_t k = sizeof imp_sal - 1 - imp_n;
        if (k > n) k = n;
        memcpy(imp_sal + imp_n, datos, k);
        imp_n += k;
        datos += k;
        n -= k;
    }
}

static void cancelar_importacion(void)
{
    if (!imp_activo) return;
    plat_proceso_matar();
    imp_activo = 0;
    unlink(imp_tmp);
    dics_borrar_img(imp_tmp);
}

static Sup ven;
static void refrescar(Sup *s);
static void actualizar_encima(void);

/* Respuesta del selector de archivos. */
static void al_elegir(const char *ruta, const char *err)
{
    if (ruta) importar(ruta);
    else if (err) {
        snprintf(estado_dic, sizeof estado_dic, "%s", err);
        dic_bien = 0;
    }
    refrescar(&ven);
    actualizar_encima();
}

static void mover_dic(int i, int paso)
{
    int j = i + paso;
    if (i < 0 || j < 0 || i >= ndl || j >= ndl) return;
    DicInfo t = dl[i];
    dl[i] = dl[j];
    dl[j] = t;
    guardar_dics();
}

static void borrar_dic(int i)
{
    if (i < 0 || i >= ndl) return;
    const char *c = dics_carpeta();
    size_t lc = c ? strlen(c) : 0;
    int nuestro = c && !strncmp(dl[i].ruta, c, lc) && dl[i].ruta[lc] == '/'; /* importado desde acá */
    if (nuestro && (unlink(dl[i].ruta) || dics_borrar_img(dl[i].ruta))) {
        snprintf(estado_dic, sizeof estado_dic, "no pude borrar %s: %s", dl[i].ruta, strerror(errno));
        dic_bien = 0;
        return;
    }
    if (nuestro) snprintf(estado_dic, sizeof estado_dic, "Borrado «%s».", dl[i].nombre);
    else snprintf(estado_dic, sizeof estado_dic, "Lo saqué de la lista; el archivo queda en %s.", dl[i].ruta);
    dic_bien = 1;
    memmove(&dl[i], &dl[i + 1], sizeof dl[0] * (size_t)(ndl - 1 - i));
    ndl--;
    guardar_dics();
}

/* Las filas de color solo cuentan con el tema propio. */
static int visible(const Fila *f) { return f->tipo != COLOR || !strcmp(aj.tema, "propio"); }

static float ancho_texto(const char *s, int px)
{
    float a;
    Glifos tmp = {0};
    componer(fuente, &tmp, s, (int)strlen(s), (int)(px * ven.escala + 0.5), 0, 0, 0, 0, 0, &a);
    free(tmp.g);
    return a / (float)ven.escala;
}

static float texto(const char *s, int px, uint32_t color, float x, float y, float max)
{
    float E = (float)ven.escala;
    return componer(fuente, &gl, s, (int)strlen(s), (int)(px * E + 0.5f), color, x * E, y * E, max * E, 0, NULL) / E;
}

/* Texto recortado con "…" para que entre en `max` (los nombres de mazos pueden ser largos). */
static void texto_caja(const char *s, int px, uint32_t color, float x, float y, float max, int centrado)
{
    char t[260];
    snprintf(t, 250, "%s", s);
    if (ancho_texto(t, px) > max) {
        size_t n = strlen(t);
        while (n) {
            do n--; while (n && (t[n] & 0xC0) == 0x80); /* retroceder un carácter UTF-8 entero */
            memcpy(t + n, "…", sizeof "…");          /* 3 bytes + el 0 final */
            if (ancho_texto(t, px) <= max) break;
        }
    }
    float a = ancho_texto(t, px);
    texto(t, px, color, centrado ? x + (max - a) / 2 : x, y, 0);
}

static void boton(float x, float y, float w, float h, int tipo, int fila, const char *etq)
{
    btn[nbtn++] = (Btn){x, y, w, h, tipo, fila};
    texto_caja(etq, 15, C_TXT, x + 6, y + (h - 15 * 1.45f) / 2, w - 12, 1);
}

static const char *mostrado(const Fila *f, char *buf, size_t cap)
{
    if (f->tipo == NUM) {
        if ((f->v == &aj.descargar_min || f->v == &aj.cerrar_seg) && !*f->v) return "nunca";
        if (f->v == &aj.hilos_ocr && !*f->v) return "auto";
        snprintf(buf, cap, "%d %s", *f->v, f->unidad);
        return buf;
    }
    if (f->tipo == OPCION) {
        for (int i = 0; f->valores[i]; i++)
            if (f->v ? atoi(f->valores[i]) == *f->v : !strcmp(f->s, f->valores[i])) return f->nombres[i];
        return "?";
    }
    return f->s[0] ? f->s : "(ninguno)";
}

/*
 * Vista previa: un popup de mentira con los tamaños, el ancho y los colores actuales. Dibuja con las
 * mismas piezas que el popup de verdad (texto + rectángulos redondeados).
 */
static void componer_vista(void)
{
    const float x0 = W_FILAS + 10, y0 = Y_FILAS, pad = POP_PAD;
    float w = (float)aj.ancho;
    if (w > W_PREV - 30) w = W_PREV - 30;
    texto("Vista previa", 13, C_TENUE, x0, 62, 0);
    int pt = aj.px_titulo, pg = aj.px_glosa, pl = aj.px_glosa - 1;
    float y = y0 + POP_MARGEN_TOP, a, ytope = ALTO - 50;
    int fondo = nrects; /* borde + fondo: se completan al final, cuando se sabe el alto */
    nrects += 2;
    y += texto("Anki: ya tenés 猫", pl, tema.info, x0 + pad, y, w - 2 * pad) + POP_AVISO_GAP;
    static const struct { const char *t, *l, *p, *g[3]; int ok; } ej[2] = {
        {"猫", "ねこ", "« masu › past", {"① cat (Felis catus)", "② shamisen", "   ★ common · noun"}, 1},
        {"猫舌", "ねこじた", "", {"① sensitivity to hot food", "② person who dislikes hot food", NULL}, 0},
    };
    for (int i = 0; i < 2 && y < ytope; i++) {
        if (i && nrects < 32) rects[nrects++] = (Rect){x0 + pad, y - POP_SEP_GAP, w - 2 * pad, 1, 0, tema.separador};
        float alto_t = texto(ej[i].t, pt, tema.titulo, x0 + pad, y, 0);
        a = ancho_texto(ej[i].t, pt);
        char lec[64];
        snprintf(lec, sizeof lec, "【%s】", ej[i].l);
        texto(lec, pl, tema.lectura, x0 + pad + a + 6, y + (float)pt * POP_BASE_REL - (float)pl * POP_BASE_REL, 0);
        const char *bt = ej[i].ok ? "✓ Anki" : "＋ Anki";
        float bw = ancho_texto(bt, pl) + 2 * POP_BTN_PAD_X, bh = (float)pl * POP_BTN_ALTO_REL;
        float bx = x0 + w - pad - bw, by = y + ((float)pt * POP_TITULO_BTN_REL - bh) / 2;
        if (nrects < 32) rects[nrects++] = (Rect){bx, by, bw, bh, POP_RADIO_BTN, ej[i].ok ? tema.boton_ok : tema.boton};
        texto(bt, pl, tema.boton_txt, bx + POP_BTN_PAD_X, by + (bh - (float)pl * 1.45f) / 2, 0);
        y += alto_t;
        int fq = activo_n(0, 1);
        if (fq >= 0 && y < ytope) { /* etiqueta de frecuencia, como en el popup */
            char dn[64], t[96];
            dics_nombre_corto(dl[fq].nombre, dn, sizeof dn);
            snprintf(t, sizeof t, "%s %d", dn, i ? 15234 : 1834);
            float cw = ancho_texto(t, pl) + 12, ch = (float)pl * 1.35f;
            if (nrects < 32) rects[nrects++] = (Rect){x0 + pad, y + 2, cw, ch, 4, tema.separador};
            texto(t, pl, tema.glosa, x0 + pad + 6, y + 2 + (ch - (float)pl * 1.45f) / 2, 0);
            y += ch + 7;
        }
        if (ej[i].p[0] && y < ytope) y += texto(ej[i].p, pl, tema.proceso, x0 + pad, y, w - 2 * pad);
        /* con más de un diccionario activo, cada bloque de definiciones dice de cuál sale (como en el
         * popup): el primer ejemplo muestra dos diccionarios, el segundo uno */
        int bloques = activos() > 1 ? (i == 0 ? 2 : 1) : 1;
        for (int b = 0; b < bloques && y < ytope; b++) {
            if (activos() > 1) {
                char dn[64];
                dics_nombre_corto(dl[activo_n(b, 0)].nombre, dn, sizeof dn);
                if (b) y += POP_SEP_GAP;
                y += texto(dn, pl, tema.nota, x0 + pad, y, w - 2 * pad);
            }
            if (b == 1) { /* el segundo diccionario: un ejemplo monolingüe */
                y += texto("ネコ科の哺乳類。古くから人家で飼われる。", pg, tema.glosa, x0 + pad, y, w - 2 * pad);
                continue;
            }
            for (int k = 0; k < 3 && ej[i].g[k] && y < ytope; k++) {
                int nota = !strncmp(ej[i].g[k], "   ", 3);
                float ind = nota ? POP_NOTA_INDENT : 0;
                y += texto(ej[i].g[k] + (nota ? 3 : 0), nota ? pl : pg, nota ? tema.nota : tema.glosa, x0 + pad + ind, y,
                           w - 2 * pad - ind);
            }
        }
        y += POP_ENTRADA_GAP;
    }
    float h = y - y0 + POP_PIE_EXTRA;
    prev_x = x0;
    prev_y = y0;
    prev_w = w;
    prev_h = h;
    rects[fondo] =
        (Rect){x0 + POP_MARCO, y0 + POP_MARCO, w - 2 * POP_MARCO, h - 2 * POP_MARCO, POP_RADIO_FONDO, tema.fondo};
    rects[fondo + 1] = (Rect){x0, y0, w, h, POP_RADIO_BORDE, tema.borde_fijo, POP_MARCO};
}

static void componer_dics(void)
{
    const float bw = 32, xb = W_FILAS - 20 - 3 * bw - 8; /* ▲ ▼ ✕ a la derecha */
    if (!ndl) {
        texto("No hay diccionarios. Agregá uno de Yomitan (.zip), por ejemplo Jitendex (jitendex.org).", 15, C_TENUE, 20,
              Y_FILAS + 6, W_FILAS - 40);
    }
    for (int i = 0; i < ndl; i++) {
        float y = Y_FILAS + (float)i * FILA_ALTO, by = y + 3, bh = FILA_ALTO - 6;
        boton(20, by, bh, bh, B_DIC_ACT, i, dl[i].activo ? "✓" : "");
        texto_caja(dl[i].nombre, 15, dl[i].activo ? C_TXT : C_TENUE, 20 + bh + 10, y + 6, xb - 190 - (20 + bh + 10), 0);
        char info[96];
        if (borrar_pend == i) snprintf(info, sizeof info, "¿borrar? tocá × otra vez");
        else if (dl_freq[i])
            snprintf(info, sizeof info, "frecuencias · %u mil", (dl_entradas[i] + 500) / 1000);
        else if (dl_entradas[i] >= 10000)
            snprintf(info, sizeof info, "%u mil entradas · %.0f MB", (dl_entradas[i] + 500) / 1000, dl_mb[i]);
        else if (dl_mb[i] < 1) snprintf(info, sizeof info, "%u entradas · %.0f KB", dl_entradas[i], dl_mb[i] * 1000);
        else snprintf(info, sizeof info, "%u entradas · %.1f MB", dl_entradas[i], dl_mb[i]);
        texto_caja(info, 13, borrar_pend == i ? C_MAL : C_TENUE, xb - 182, y + 8, 174, 0);
        if (i > 0) boton(xb, by, bw, bh, B_DIC_SUBIR, i, "▲");
        if (i < ndl - 1) boton(xb + bw + 4, by, bw, bh, B_DIC_BAJAR, i, "▼");
        boton(xb + 2 * (bw + 4), by, bw, bh, B_DIC_BORRAR, i, "×");
    }
    float y = Y_FILAS + NFILAS_PESTANA * FILA_ALTO + 8;
    boton(20, y, 200, 30, B_DIC_AGREGAR, -1, imp_activo ? "Importando…" : "Agregar diccionario…");
    char m[700];
    uint32_t color = dic_bien < 0 ? C_TENUE : dic_bien ? C_OK : C_MAL;
    if (imp_activo) {
        char z[PATH_MAX];
        snprintf(z, sizeof z, "%s", imp_zip);
        snprintf(m, sizeof m, "Importando %s… %ld s (Jitendex tarda unos 15 s)", basename(z),
                 (long)(time(NULL) - imp_t0));
        color = C_TENUE;
    } else if (estado_dic[0]) {
        snprintf(m, sizeof m, "%s", estado_dic);
    } else {
        snprintf(m, sizeof m, "De Yomitan (.zip): de palabras o de frecuencias (JPDB...). El de arriba va primero.");
    }
    texto(m, 13, color, 232, y + 2, W_FILAS - 252);
}

static void componer_ventana(void)
{
    gl.n = 0;
    nbtn = 0;
    nrects = 0;
    componer_vista();
    texto("yomiocr · configuración", 20, C_TXT, 20, 14, 0);
    boton(20, 52, 110, 30, B_PESTANA, P_POPUP, "Popup");
    boton(136, 52, 90, 30, B_PESTANA, P_OCR, "OCR");
    boton(232, 52, 110, 30, B_PESTANA, P_ANKI, "Anki");
    boton(348, 52, 150, 30, B_PESTANA, P_DICS, "Diccionarios");
    if (pestana == P_DICS) componer_dics();
    int k = 0;
    for (int i = 0; i < NFILAS; i++) {
        const Fila *f = &filas[i];
        if (f->pestana != pestana || !visible(f)) continue;
        float y = Y_FILAS + (float)k++ * FILA_ALTO, by = y + 3, bh = FILA_ALTO - 6;
        texto(f->etiqueta, 15, C_TXT, 20, y + 6, 0);
        char buf[128];
        switch (f->tipo) {
        case SINO:
            boton(X_CTRL, by, W_CTRL, bh, B_SINO, i, *f->v ? "sí" : "no");
            break;
        case NUM:
        case OPCION:
        case LISTA: {
            int menos = f->tipo == NUM ? B_MENOS : B_ANT, mas = f->tipo == NUM ? B_MAS : B_SIG;
            boton(X_CTRL, by, 32, bh, menos, i, f->tipo == NUM ? "−" : "◀");
            texto_caja(mostrado(f, buf, sizeof buf), 15, f->tipo == LISTA && !f->s[0] ? C_TENUE : C_TXT, X_CTRL + 38,
                       y + 6, W_CTRL - 76, 1);
            boton(X_CTRL + W_CTRL - 32, by, 32, bh, mas, i, f->tipo == NUM ? "＋" : "▶");
            break;
        }
        case TEXTO:
        case COLOR: {
            float dx = 0;
            if (f->tipo == COLOR) { /* muestra del color a la izquierda del campo */
                uint32_t c;
                if (!tema_color(f->s, &c) && nrects < 31) { /* con borde: si no, el color del fondo no se ve */
                    rects[nrects++] = (Rect){X_CTRL, by, bh, bh, 6, C_TENUE};
                    rects[nrects++] = (Rect){X_CTRL + 1.5f, by + 1.5f, bh - 3, bh - 3, 5, c};
                }
                dx = bh + 8;
            }
            btn[nbtn++] = (Btn){X_CTRL + dx, by, W_CTRL - dx, bh, B_TEXTO, i};
            char t[256];
            snprintf(t, sizeof t, "%s%s", f->s, editando == i ? "▏" : "");
            texto_caja(t, 15, C_TXT, X_CTRL + dx + 8, y + 6, W_CTRL - dx - 16, 0);
            break;
        }
        }
    }
    float y = Y_FILAS + NFILAS_PESTANA * FILA_ALTO + 8;
    if (pestana == P_POPUP && tema_problema()[0]) texto(tema_problema(), 13, C_MAL, 20, y + 2, W_FILAS - 40);
    if (pestana == P_OCR)
        texto("«mida + VOCR6» lee mejor (sobre todo en vertical) y es el doble de rápido; sus modelos se "
              "bajan con «make modelos-mida» y son de uso no comercial. La GPU (plugin de «make gpu») gana poco "
              "con modelos tan chicos. Los cambios se usan desde la próxima búsqueda.",
              13, C_TENUE, 20, y + 2, W_FILAS - 40);
    if (pestana == P_ANKI) {
        boton(20, y, 200, 30, B_PROBAR, -1, listas_cargadas ? "Probar Anki" : "Conectar con Anki");
        const char *m = estado_anki[0] ? estado_anki
                                       : "Abrí Anki y tocá «Conectar» para elegir mazo, tipo de nota y campos de listas.";
        texto(m, 13, anki_bien < 0 ? C_TENUE : anki_bien ? C_OK : C_MAL, 232, y + 2, W_FILAS - 252);
        char jt[400];
        if (!strcmp(aj.fuente, "no"))
            snprintf(jt, sizeof jt, "Juegos: apagado (la nota sale toda del OCR)");
        else
            snprintf(jt, sizeof jt, "Juegos: %s", estado_juegos[0] ? estado_juegos : "tocá «Probar Anki» para ver cuáles están abiertos");
        texto(jt, 13, C_TENUE, 20, y + 38, W_FILAS - 40);
    }
    if (pestana != P_DICS) { /* en Diccionarios, lugar para mensajes largos (errores del importador) */
        char pie[600];
        snprintf(pie, sizeof pie, "Se guarda solo en %s", ajustes_ruta());
        texto(pie, 12, C_TENUE, 20, ALTO - 30, W - 40);
    }
}

static void pintar(Sup *s)
{
    float E = (float)s->escala;
    dibujo_rect(0, 0, (float)s->bw, (float)s->bh, 0, C_FONDO);
    dibujo_rect(20 * E, 88 * E, (W_FILAS - 40) * E, E, 0, C_LINEA);
    dibujo_rect((W_FILAS - 1) * E, 60 * E, E, (ALTO - 80) * E, 0, C_LINEA);
    if (aj.opacidad < 100 && prev_w > 0 && prev_h > 0) { /* tablero detrás para que se note la opacidad */
        float cel = 14, x0 = prev_x + 4, y0 = prev_y + 4, x1 = prev_x + prev_w - 4, y1 = prev_y + prev_h - 4;
        for (int row = 0; y0 + row * cel < y1; row++)
            for (int col = 0; x0 + col * cel < x1; col++)
                if ((row + col) & 1) {
                    float rx = x0 + col * cel, ry = y0 + row * cel;
                    float rw = rx + cel > x1 ? x1 - rx : cel, rh = ry + cel > y1 ? y1 - ry : cel;
                    dibujo_rect(rx * E, ry * E, rw * E, rh * E, 0, C_LINEA);
                }
    }
    for (int i = 0; i < nrects; i++) {
        const Rect *r = &rects[i];
        if (r->marco > 0) dibujo_marco(r->x * E, r->y * E, r->w * E, r->h * E, r->r * E, r->marco * E, r->c);
        else dibujo_rect(r->x * E, r->y * E, r->w * E, r->h * E, r->r * E, r->c);
    }
    for (int i = 0; i < nbtn; i++) {
        const Btn *b = &btn[i];
        uint32_t c = i == encima ? C_ENCIMA : C_BOTON;
        if (b->tipo == B_SINO && *filas[b->fila].v && i != encima) c = C_SI;
        if (b->tipo == B_DIC_ACT && dl[b->fila].activo && i != encima) c = C_SI;
        if (b->tipo == B_DIC_AGREGAR && imp_activo) c = C_BOTON;
        if (b->tipo == B_PESTANA && b->fila == pestana) { /* pestaña activa: rayita de acento abajo */
            c = C_ENCIMA;
            dibujo_rect((b->x + 8) * E, (b->y + b->h - 3) * E, (b->w - 16) * E, 2 * E, E, C_CAMPO_ACTIVO);
            dibujo_rect(b->x * E, b->y * E, b->w * E, (b->h - 4) * E, 6 * E, c);
            continue;
        }
        if (b->tipo == B_TEXTO) { /* campo de texto: marco + fondo oscuro */
            dibujo_rect(b->x * E, b->y * E, b->w * E, b->h * E, 6 * E,
                        editando == b->fila ? C_CAMPO_ACTIVO : i == encima ? C_ENCIMA : C_BOTON);
            dibujo_rect((b->x + 1.5f) * E, (b->y + 1.5f) * E, (b->w - 3) * E, (b->h - 3) * E, 5 * E, C_CAMPO);
            continue;
        }
        dibujo_rect(b->x * E, b->y * E, b->w * E, b->h * E, 6 * E, c);
    }
    dibujo_glifos(fuente, &gl, 0, gl.n);
}

static void refrescar(Sup *s)
{
    tema_cargar(); /* el tema puede haber cambiado (o noctalia cambió de colores) */
    componer_ventana();
    sup_pintar(s);
}

static void guardar(void)
{
    if (ajustes_guardar()) {
        snprintf(estado_anki, sizeof estado_anki, "no pude escribir %s", ajustes_ruta());
        anki_bien = 0;
    }
}

/* Pide a Anki los mazos, tipos de nota y campos del tipo elegido. */
static void cargar_listas(void)
{
    char err[300];
    int n0 = anki_listar("deckNames", NULL, opciones[L_MAZOS], MAX_OPC, err, sizeof err);
    int n1 = n0 < 0 ? -1 : anki_listar("modelNames", NULL, opciones[L_MODELOS], MAX_OPC, err, sizeof err);
    if (n1 < 0) {
        snprintf(estado_anki, sizeof estado_anki, "%s", err);
        anki_bien = 0;
        listas_cargadas = 0;
        return;
    }
    int n2 = anki_listar("modelFieldNames", aj.modelo, opciones[L_CAMPOS], MAX_OPC, err, sizeof err);
    nopciones[L_MAZOS] = n0;
    nopciones[L_MODELOS] = n1;
    nopciones[L_CAMPOS] = n2 < 0 ? 0 : n2;
    listas_cargadas = 1;
    if (n2 < 0) {
        snprintf(estado_anki, sizeof estado_anki, "%s", err);
        anki_bien = 0;
    } else {
        anki_bien = anki_probar(estado_anki, sizeof estado_anki) == 0;
    }
}

/* ◀ ▶ sobre una lista de Anki: el valor actual puede no estar (se empieza desde el principio). */
static void mover_lista(const Fila *f, int paso)
{
    if (!listas_cargadas) {
        cargar_listas();
        if (!listas_cargadas) return;
    }
    int n = nopciones[f->lista], extra = f->vacio_ok, total = n + extra, actual = -1;
    if (!total) return;
    for (int i = 0; i < n; i++)
        if (!strcmp(opciones[f->lista][i], f->s)) actual = i + extra;
    if (actual < 0 && extra && !f->s[0]) actual = 0;
    actual = actual < 0 ? (paso > 0 ? 0 : total - 1) : (actual + paso + total) % total;
    snprintf(f->s, f->cap, "%s", actual < extra ? "" : opciones[f->lista][actual - extra]);
    if (f->lista == L_MODELOS) { /* otro tipo de nota: otros campos */
        char err[300];
        int n2 = anki_listar("modelFieldNames", aj.modelo, opciones[L_CAMPOS], MAX_OPC, err, sizeof err);
        nopciones[L_CAMPOS] = n2 < 0 ? 0 : n2;
    }
    anki_bien = anki_probar(estado_anki, sizeof estado_anki) == 0;
}

static void terminar_edicion(void)
{
    if (editando < 0) return;
    int era = editando;
    recortar(filas[era].s);
    uint32_t c;
    if (filas[era].tipo == COLOR) {
        if (tema_color(filas[era].s, &c)) snprintf(filas[era].s, filas[era].cap, "%s", antes_edicion); /* inválido */
        else snprintf(filas[era].s, filas[era].cap, "#%06x", c >> 8);                     /* normalizado */
    }
    editando = -1;
    if (filas[era].s == aj.anki_url || filas[era].s == aj.anki_clave) listas_cargadas = 0;
    guardar();
}

static void cancelar_edicion(void)
{
    if (editando < 0) return;
    snprintf(filas[editando].s, filas[editando].cap, "%s", antes_edicion);
    editando = -1;
}

/* Pega la primera línea del portapapeles. */
static void pegar_portapapeles(char *dst, size_t cap)
{
    char buf[256];
    size_t n = plat_pegar(buf, sizeof buf - 1);
    buf[n] = 0;
    size_t l = strlen(dst);
    for (size_t i = 0; i < n;) {
        int nb = 1;
        uint32_t cp = utf8_dec(buf + i, &nb);
        if (nb < 1 || i + (size_t)nb > n) break;
        if (cp == '\r' || cp == '\n') break; /* una sola línea */
        if (cp >= 0x20 && cp != 0x7f) {
            if (l + (size_t)nb >= cap) break; /* no cortar un carácter UTF-8 a la mitad */
            memcpy(dst + l, buf + i, (size_t)nb);
            l += (size_t)nb;
        }
        i += (size_t)nb;
    }
    dst[l] = 0;
}

static int btn_en(double x, double y)
{
    for (int i = 0; i < nbtn; i++)
        if (x >= btn[i].x && x <= btn[i].x + btn[i].w && y >= btn[i].y && y <= btn[i].y + btn[i].h) return i;
    return -1;
}

static void actualizar_encima(void)
{
    int e = btn_en(px_, py_);
    plat_cursor_forma(e < 0 ? 0 : btn[e].tipo == B_TEXTO ? 2 : 1);
    if (e != encima) {
        encima = e;
        sup_pintar(&ven);
    }
}

static void p_enter(Sup *s, double x, double y)
{
    (void)s;
    px_ = x;
    py_ = y;
    actualizar_encima();
}
static void p_leave(Sup *s)
{
    (void)s;
    if (encima >= 0) {
        encima = -1;
        sup_pintar(&ven);
    }
}
static void p_motion(Sup *s, double x, double y)
{
    (void)s;
    px_ = x;
    py_ = y;
    actualizar_encima();
}
static void p_button(Sup *s, uint32_t b, int apretado)
{
    (void)s;
    if (!apretado || b != BOTON_IZQ) return;
    int i = btn_en(px_, py_);
    if (editando >= 0 && (i < 0 || btn[i].tipo != B_TEXTO || btn[i].fila != editando)) terminar_edicion();
    if (i < 0) {
        refrescar(&ven);
        return;
    }
    const Btn *bt = &btn[i];
    const Fila *f = bt->fila >= 0 && bt->tipo < B_PESTANA ? &filas[bt->fila] : NULL;
    if (bt->tipo != B_DIC_BORRAR) borrar_pend = -1;
    switch (bt->tipo) {
    case B_PESTANA: pestana = bt->fila; break;
    case B_PROBAR:
        cargar_listas();
        juego_estado(estado_juegos, sizeof estado_juegos);
        break;
    case B_DIC_ACT:
        dl[bt->fila].activo = !dl[bt->fila].activo;
        guardar_dics();
        break;
    case B_DIC_SUBIR: mover_dic(bt->fila, -1); break;
    case B_DIC_BAJAR: mover_dic(bt->fila, 1); break;
    case B_DIC_BORRAR:
        if (borrar_pend == bt->fila) {
            borrar_pend = -1;
            borrar_dic(bt->fila);
        } else {
            borrar_pend = bt->fila;
        }
        break;
    case B_DIC_AGREGAR: {
        if (imp_activo) break;
        char err[300];
        if (plat_elegir_archivo("Agregar diccionario de Yomitan", "Diccionario de Yomitan (.zip)", "*.zip", al_elegir, err,
                         sizeof err)) {
            snprintf(estado_dic, sizeof estado_dic, "%s", err);
            dic_bien = 0;
        }
        break;
    }
    case B_TEXTO:
        if (editando != bt->fila) snprintf(antes_edicion, sizeof antes_edicion, "%s", f->s);
        editando = bt->fila;
        break;
    case B_SINO: *f->v = !*f->v; guardar(); break;
    case B_MENOS:
    case B_MAS:
        *f->v = limitar(f, *f->v + (bt->tipo == B_MAS ? f->paso : -f->paso));
        guardar();
        break;
    case B_ANT:
    case B_SIG: {
        int paso = bt->tipo == B_SIG ? 1 : -1;
        if (f->tipo == LISTA) mover_lista(f, paso);
        else {
            int n = 0, act = 0;
            while (f->valores[n]) n++;
            for (int k = 0; k < n; k++)
                if (f->v ? atoi(f->valores[k]) == *f->v : !strcmp(f->s, f->valores[k])) act = k;
            act = (act + paso + n) % n;
            if (f->v) *f->v = atoi(f->valores[act]);
            else snprintf(f->s, f->cap, "%s", f->valores[act]);
        }
        guardar();
        break;
    }
    }
    refrescar(&ven);
    actualizar_encima(); /* los botones pueden haber cambiado de lugar (otra pestaña) */
}
/* La rueda sobre una fila numérica también la cambia. */
static void p_axis(Sup *s, double v)
{
    (void)s;
    static double acum;
    acum += v;
    if (acum > -10 && acum < 10) return; /* un "clic" de rueda son 10-15; el touchpad manda de a poco */
    int paso = acum < 0 ? 1 : -1;
    acum = 0;
    int fila = (int)((py_ - Y_FILAS) / FILA_ALTO), k = 0;
    if (py_ < Y_FILAS) return;
    for (int i = 0; i < NFILAS; i++) {
        if (filas[i].pestana != pestana || !visible(&filas[i])) continue;
        if (k++ != fila) continue;
        const Fila *f = &filas[i];
        if (f->tipo != NUM) return;
        int n = limitar(f, *f->v + paso * f->paso);
        if (n == *f->v) return;
        *f->v = n;
        guardar();
        refrescar(&ven);
        return;
    }
}

/* Teclado: solo para el campo de texto que se está editando. */
static void p_tecla(Sup *s, uint32_t sym, const char *utf8)
{
    (void)s;
    if (editando < 0) {
        if (sym == TECLA_ESC) ven.cerrada = 1;
        return;
    }
    const Fila *f = &filas[editando];
    size_t n = strlen(f->s);
    if (sym == TECLA_ESC) {
        cancelar_edicion();
    } else if (sym == TECLA_ENTER || sym == TECLA_ENTER_NUM || sym == TECLA_TAB) {
        terminar_edicion();
    } else if (plat_ctrl() && (sym == 'v' || sym == 'V')) {
        pegar_portapapeles(f->s, f->cap);
    } else if (plat_ctrl() && (sym == 'u' || sym == 'U')) {
        f->s[0] = 0;
    } else if (sym == TECLA_BORRAR) {
        while (n && (f->s[n - 1] & 0xC0) == 0x80) n--; /* bytes de continuación UTF-8 */
        if (n) n--;
        f->s[n] = 0;
    } else if (!plat_ctrl() && (unsigned char)utf8[0] >= 0x20 && utf8[0] != 0x7f && n + strlen(utf8) < f->cap) {
        strcat(f->s, utf8);
    }
    refrescar(&ven);
    actualizar_encima();
}

int ajustes_ventana(const char *patron_fuente)
{
    static const PlatEntrada pt = {p_enter, p_leave, p_motion, p_button, p_axis, p_tecla};
    ajustes_cargar();
    tema_cargar();
    if (plat_iniciar(&pt) || !(fuente = fuente_abrir(patron_fuente))) return 1;
    ven.pintar = pintar;
    ven.refrescar = refrescar;
    recargar_dics();
    sup_ventana(&ven, "yomiocr · configuración", W, ALTO);
    /* Además de las ventanas se espera al importador (su salida) y al selector de archivos. */
    while (!ven.cerrada) {
        int r = plat_esperar(imp_activo ? 1000 : -1); /* importando: refrescar el contador cada 1 s */
        if (r < 0 || (r & PLAT_SALIR)) break;
        /* importando: el contador se redibuja una vez por segundo, no con cada movimiento del mouse */
        static time_t ult;
        if (imp_novedad || (imp_activo && time(NULL) != ult)) {
            imp_novedad = 0;
            ult = time(NULL);
            refrescar(&ven);
            actualizar_encima(); /* puede haber aparecido una fila nueva bajo el mouse */
        }
    }
    cancelar_importacion();
    plat_elegir_cerrar();
    terminar_edicion();
    plat_explicar_error();
    return 0;
}
