// SPDX-License-Identifier: GPL-3.0-or-later
/* Mismo comportamiento que meikipop/anki/client.py. */
#define _GNU_SOURCE
#include "anki.h"

#include "ajustes.h"
#include "plat.h"
#include "utf8.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h> /* antes de jpeglib.h, que usa FILE */
#include <jpeglib.h>
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

/* ---------- configuración: la de ajustes.c (aj) ---------- */

/* "http://host:puerto/..." -> host y puerto */
static void destino(char *host, size_t cap, int *puerto)
{
    const char *u = aj.anki_url, *h = strstr(u, "://") ? strstr(u, "://") + 3 : u;
    size_t lh = strcspn(h, ":/");
    snprintf(host, cap, "%.*s", (int)lh, h);
    *puerto = h[lh] == ':' ? atoi(h + lh + 1) : 8765;
    if (!strcmp(host, "localhost") || !host[0]) snprintf(host, cap, "127.0.0.1");
}

#ifdef _WIN32
static char *strcasestr(const char *h, const char *n) /* no está en Windows */
{
    for (size_t l = strlen(n); *h; h++)
        if (!strncasecmp(h, n, l)) return (char *)h;
    return NULL;
}
#endif

/* ---------- HTTP + JSON ---------- */

/* POST de {"action":..., "version":6, "params":...}. Devuelve "result" (hay que liberar con
 * json_object_put) o NULL dejando el error en err. Se queda con `params`. */
static json_object *invocar(const char *accion, json_object *params, char *err, size_t cap)
{
    json_object *req = json_object_new_object();
    json_object_object_add(req, "action", json_object_new_string(accion));
    json_object_object_add(req, "version", json_object_new_int(6));
    json_object_object_add(req, "params", params ? params : json_object_new_object());
    if (aj.anki_clave[0]) json_object_object_add(req, "key", json_object_new_string(aj.anki_clave)); /* apiKey */
    const char *cuerpo = json_object_to_json_string_ext(req, JSON_C_TO_STRING_PLAIN);

    json_object *res = NULL;
    char host[128];
    int puerto;
    destino(host, sizeof host, &puerto);
    long long fd = plat_tcp_conectar(host, puerto, 4000);
    if (fd == -2) {
        snprintf(err, cap, "dirección de AnkiConnect inválida: %s (usá una IP o localhost)", host);
        goto fin;
    }
    if (fd < 0) {
        snprintf(err, cap, "Anki no está abierto (nadie escucha en %s:%d)", host, puerto);
        goto fin;
    }
    size_t largo = strlen(cuerpo);
    char cab[512];
    int nc = snprintf(cab, sizeof cab,
                      "POST / HTTP/1.1\r\nHost: %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n"
                      "Connection: close\r\n\r\n",
                      host, largo);
    if (nc < 0 || (size_t)nc >= sizeof cab || plat_tcp_enviar(fd, cab, (size_t)nc) < 0 ||
        plat_tcp_enviar(fd, cuerpo, largo) < 0) {
        snprintf(err, cap, "AnkiConnect cortó la conexión");
        goto fin;
    }
    size_t capr = 65536, n = 0;
    char *r = malloc(capr);
    if (!r) {
        snprintf(err, cap, "sin memoria para respuesta de AnkiConnect");
        goto fin;
    }
    long k;
    int err_lectura = 0; /* -1 error, -2 venció el tope */
    for (;;) {
        k = plat_tcp_recibir(fd, r + n, capr - n - 1);
        if (k < 0) {
            err_lectura = (int)k;
            break;
        }
        if (k == 0) break;
        n += (size_t)k;
        if (n + 1 == capr) {
            size_t ncap = capr * 2;
            char *nr = realloc(r, ncap);
            if (!nr) {
                free(r);
                snprintf(err, cap, "sin memoria para respuesta de AnkiConnect");
                goto fin;
            }
            r = nr;
            capr = ncap;
        }
    }
    r[n] = 0;
    char *json = strstr(r, "\r\n\r\n");
    json_object *resp = json ? json_tokener_parse(json + 4) : NULL, *e, *v;
    if (!resp) {
        if (err_lectura == -2)
            snprintf(err, cap, "Anki no contestó en 4 s (¿hay un diálogo abierto en Anki?)");
        else if (!n)
            snprintf(err, cap, "AnkiConnect cerró sin contestar%s", err_lectura ? " (error de red)" : "");
        else /* p. ej. "HTTP/1.1 403 Forbidden" */
            snprintf(err, cap, "AnkiConnect respondió: %.*s", (int)strcspn(r, "\r\n"), r);
        free(r);
        goto fin;
    }
    free(r);
    if (json_object_object_get_ex(resp, "error", &e) && !json_object_is_type(e, json_type_null)) {
        snprintf(err, cap, "%s", json_object_get_string(e));
    } else if (json_object_object_get_ex(resp, "result", &v)) {
        /* un "result": null (guiBrowse) también es éxito: se devuelve un objeto vacío */
        res = v ? json_object_get(v) : json_object_new_object();
    } else {
        snprintf(err, cap, "respuesta de AnkiConnect sin \"result\"");
    }
    json_object_put(resp);
fin:
    plat_tcp_cerrar(fd);
    json_object_put(req);
    return res;
}

/* Nombres reales de los campos del tipo de nota (la config puede venir en otra capitalización). */
static json_object *campos_modelo(char *err, size_t cap)
{
    static json_object *cache;
    static time_t cuando;
    static char de[128], de_url[128], de_clave[128]; /* el tipo de nota, URL y clave de la caché */
    if (cache && time(NULL) - cuando < 20 && !strcmp(de, aj.modelo) && !strcmp(de_url, aj.anki_url) &&
        !strcmp(de_clave, aj.anki_clave))
        return cache;
    json_object *p = json_object_new_object();
    json_object_object_add(p, "modelName", json_object_new_string(aj.modelo));
    json_object *r = invocar("modelFieldNames", p, err, cap);
    if (!r) return NULL;
    if (!json_object_is_type(r, json_type_array)) { /* tipo de nota inexistente */
        json_object_put(r);
        snprintf(err, cap, "no existe el tipo de nota '%s'", aj.modelo);
        return NULL;
    }
    if (cache) json_object_put(cache);
    cache = r;
    cuando = time(NULL);
    snprintf(de, sizeof de, "%s", aj.modelo);
    snprintf(de_url, sizeof de_url, "%s", aj.anki_url);
    snprintf(de_clave, sizeof de_clave, "%s", aj.anki_clave);
    return cache;
}

static const char *resolver(json_object *campos, const char *nombre)
{
    if (!nombre[0] || !campos) return NULL;
    for (size_t i = 0; i < json_object_array_length(campos); i++) {
        const char *c = json_object_get_string(json_object_array_get_idx(campos, i));
        if (!strcasecmp(c, nombre)) return c;
    }
    return NULL;
}

/* Comillas, barras, * y _ se escapan en las búsquedas de Anki. */
static void escapar(const char *s, char *o, size_t cap)
{
    size_t k = 0;
    for (; *s && k + 2 < cap; s++) {
        if (strchr("\\\"*_", *s)) o[k++] = '\\';
        o[k++] = *s;
    }
    o[k] = 0;
}

/* Salta <rt>...</rt> o <rp>...</rp> enteros: el texto del furigana no es parte de la palabra. */
static const char *saltear_ruby(const char *s)
{
    if (s[0] != '<') return NULL;
    const char *tag = NULL;
    if (!strncasecmp(s, "<rt", 3) && (s[3] == '>' || s[3] == ' ' || s[3] == '\t')) tag = "</rt>";
    else if (!strncasecmp(s, "<rp", 3) && (s[3] == '>' || s[3] == ' ' || s[3] == '\t')) tag = "</rp>";
    if (!tag) return NULL;
    const char *fin = strcasestr(s + 3, tag);
    return fin ? fin + strlen(tag) : s + strlen(s);
}

/*
 * Forma "normalizada" de un campo o término, para comparar: sin etiquetas HTML ni <rt>/<rp> de
 * <ruby>, sin &nbsp;, furigana de Anki (猫[ねこ]) ni entre paréntesis (容易 (たやす) い), sin
 * ningún espacio (ASCII ni 　) y con katakana pasado a hiragana.
 */
void anki_normalizar(const char *s, char *o, size_t cap)
{
    size_t k = 0;
    while (*s && k + 5 < cap) {
        const char *ruby = saltear_ruby(s);
        if (ruby) {
            s = ruby;
            continue;
        }
        const char *cierre = NULL;
        if (*s == '<') cierre = strchr(s, '>');
        else if (*s == '[') cierre = strchr(s, ']');
        else if (*s == '(') cierre = strchr(s, ')');
        else if (!strncmp(s, "（", 3)) cierre = strstr(s, "）");
        if (cierre) { /* se saltea el grupo entero */
            s = cierre + (*cierre == ')' || *cierre == '>' || *cierre == ']' ? 1 : 3);
            continue;
        }
        if (!strncmp(s, "&nbsp;", 6)) {
            s += 6;
            continue;
        }
        int n;
        uint32_t c = utf8_dec(s, &n);
        if (n < 1) break;
        s += n;
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0x3000) continue;
        if (c >= 0x30A1 && c <= 0x30F6) c -= 0x60;
        k += (size_t)utf8_enc(c, o + k);
    }
    o[k] = 0;
}

static void a_katakana(const char *s, char *o, size_t cap)
{
    size_t k = 0;
    for (const char *p = s; *p && k + 5 < cap;) {
        int n;
        uint32_t c = utf8_dec(p, &n);
        if (n < 1) break;
        p += n;
        if (c >= 0x3041 && c <= 0x3096) c += 0x60;
        k += (size_t)utf8_enc(c, o + k);
    }
    o[k] = 0;
}

/*
 * Agrega a q una forma de la palabra como regex: cada carácter escapado y, entre carácter y
 * carácter, furigana opcional: paréntesis (容易 (たやす) い), corchetes (食[た]べる) o <ruby>/<rt>.
 */
#define FURI "(?:\\s|[(（][^)）]*[)）]|\\[[^\\]]*\\]|<r[tp][^>]*>[^<]*</r[tp]>|<[^>]*>|&nbsp;)*"
static size_t agregar_forma(char *q, size_t k, size_t cap, const char *forma)
{
    for (const char *p = forma; *p && k + 256 < cap;) {
        int n;
        utf8_dec(p, &n);
        if (n < 1) break;
        if (p != forma) {
            int w = snprintf(q + k, cap - k, "%s", FURI);
            if (w < 0 || k + (size_t)w + 16 >= cap) break;
            k += (size_t)w;
        }
        if (n == 1 && *p == '\\') { /* Anki desescapa \\ -> \ antes de la regex */
            memcpy(q + k, "\\\\\\\\", 4);
            k += 4;
        } else if (n == 1 && *p == '"') {
            memcpy(q + k, "\\\"", 2);
            k += 2;
        } else {
            if (n == 1 && strchr(".^$|?*+()[]{}", *p)) q[k++] = '\\';
            memcpy(q + k, p, (size_t)n);
            k += (size_t)n;
        }
        p += n;
    }
    q[k] = 0;
    return k;
}

/*
 * El corazón de la búsqueda de repetidas: para n palabras (con su lectura) hace 2 pedidos a Anki
 * en total, no 2-3 por palabra:
 *   1) findNotes con una sola regex sobre el campo de palabra que acepta todas las formas
 *      (término, lectura en hiragana y en katakana) con espacios, HTML y furigana alrededor;
 *   2) notesInfo de lo que encontró, para saber cuál nota es de cuál palabra.
 * existe[i] queda en 1/0. Si ids no es NULL, devuelve ahí las notas de la palabra 0.
 */
static int buscar(const char *const *term, const char *const *lect, int n, int *existe, json_object **ids, char *err,
                  size_t cap)
{
    for (int i = 0; i < n; i++) existe[i] = 0;
    if (ids) *ids = NULL;
    json_object *campos = campos_modelo(err, cap);
    if (!campos) return -1;
    const char *campo = resolver(campos, aj.c_palabra);
    if (!campo) {
        snprintf(err, cap, "el tipo de nota '%s' no tiene el campo '%s'", aj.modelo, aj.c_palabra);
        return -1;
    }
    char campo_e[128], mazo_e[512], forma[512], kata[512];
    static char q[32768];
    escapar(campo, campo_e, sizeof campo_e);
    size_t k = 0;
    if (aj.alcance_mazo) {
        escapar(aj.mazo, mazo_e, sizeof mazo_e);
        k += (size_t)snprintf(q, sizeof q, "\"deck:%s\" ", mazo_e);
    }
    k += (size_t)snprintf(q + k, sizeof q - k, "\"%s:re:^%s(?:", campo_e, FURI);
    int primero = 1;
    for (int i = 0; i < n && k + 2500 < sizeof q; i++) {
        const char *formas[2] = {term[i], lect[i]};
        for (int f = 0; f < 2; f++) {
            if (!formas[f] || !formas[f][0]) continue;
            anki_normalizar(formas[f], forma, sizeof forma); /* en hiragana */
            if (!forma[0]) continue;
            a_katakana(forma, kata, sizeof kata);
            const char *v[2] = {forma, kata};
            for (int m = 0; m < 2; m++) {
                if (m && !strcmp(kata, forma)) continue; /* kanji solo: no hay versión katakana */
                if (!primero) q[k++] = '|';
                primero = 0;
                k = agregar_forma(q, k, sizeof q, v[m]);
            }
        }
    }
    snprintf(q + k, sizeof q - k, ")%s$\"", FURI);
    if (primero) return 0; /* nada que buscar */

    json_object *p = json_object_new_object();
    json_object_object_add(p, "query", json_object_new_string(q));
    json_object *cand = invocar("findNotes", p, err, cap);
    if (!cand) return -1;
    if (!json_object_is_type(cand, json_type_array) || !json_object_array_length(cand)) {
        json_object_put(cand);
        if (ids) *ids = json_object_new_array();
        return 0;
    }
    p = json_object_new_object();
    json_object_object_add(p, "notes", cand); /* p se queda con cand */
    json_object *info = invocar("notesInfo", p, err, cap);
    if (!info) return -1;

    /* formas normalizadas de cada palabra, para comparar con cada nota */
    static char nt[64][512], nl[64][512];
    if (n > 64) n = 64;
    for (int i = 0; i < n; i++) {
        anki_normalizar(term[i] ? term[i] : "", nt[i], sizeof nt[i]);
        anki_normalizar(lect[i] ? lect[i] : "", nl[i], sizeof nl[i]);
    }
    if (ids) *ids = json_object_new_array();
    for (size_t a = 0; json_object_is_type(info, json_type_array) && a < json_object_array_length(info); a++) {
        json_object *nota = json_object_array_get_idx(info, a), *fs, *f, *v, *id;
        if (!json_object_object_get_ex(nota, "fields", &fs) || !json_object_object_get_ex(fs, campo, &f) ||
            !json_object_object_get_ex(f, "value", &v) || !json_object_object_get_ex(nota, "noteId", &id))
            continue;
        char val[1024];
        anki_normalizar(json_object_get_string(v), val, sizeof val);
        for (int i = 0; i < n; i++)
            if (!strcmp(val, nt[i]) || (nl[i][0] && !strcmp(val, nl[i]))) {
                existe[i] = 1;
                if (i == 0 && ids) json_object_array_add(*ids, json_object_get(id));
            }
    }
    json_object_put(info);
    return 0;
}

int anki_existen(const char *const *terminos, const char *const *lecturas, int n, int *existe, char *err, size_t cap)
{
    return buscar(terminos, lecturas, n, existe, NULL, err, cap);
}

int anki_existe(const char *termino, const char *lectura, char *err, size_t cap)
{
    int e;
    if (buscar(&termino, &lectura, 1, &e, NULL, err, cap)) return -1;
    return e;
}

static json_object *buscar_notas(const char *termino, const char *lectura, char *err, size_t cap)
{
    int e;
    json_object *ids = NULL;
    if (buscar(&termino, &lectura, 1, &e, &ids, err, cap)) return NULL;
    return ids ? ids : json_object_new_array();
}

int anki_ver(const char *termino, const char *lectura, char *err, size_t cap)
{
    json_object *ids = buscar_notas(termino, lectura, err, cap);
    if (!ids) return -1;
    if (!json_object_is_type(ids, json_type_array) || !json_object_array_length(ids)) {
        json_object_put(ids);
        snprintf(err, cap, "ya no está en el mazo");
        return -1;
    }
    char q[4096] = "nid:";
    for (size_t i = 0; i < json_object_array_length(ids); i++) {
        size_t l = strlen(q);
        snprintf(q + l, sizeof q - l, "%s%lld", i ? "," : "", (long long)json_object_get_int64(json_object_array_get_idx(ids, i)));
    }
    json_object_put(ids);
    json_object *p = json_object_new_object();
    json_object_object_add(p, "query", json_object_new_string(q));
    json_object *r = invocar("guiBrowse", p, err, cap);
    if (!r) return -1;
    json_object_put(r);
    return 0;
}

int anki_probar(char *msg, size_t cap)
{
    if (!aj.anki) {
        snprintf(msg, cap, "los botones de Anki están apagados");
        return -1;
    }
    json_object *campos = campos_modelo(msg, cap);
    if (!campos) return -1;
    if (!json_object_array_length(campos)) {
        snprintf(msg, cap, "no existe el tipo de nota '%s'", aj.modelo);
        return -1;
    }
    char faltan[256] = "";
    const char *conf[] = {aj.c_palabra, aj.c_lectura, aj.c_significado, aj.c_oracion, aj.c_imagen, aj.c_audio, aj.c_audio_palabra};
    for (int i = 0; i < 7; i++)
        if (conf[i][0] && !resolver(campos, conf[i])) {
            size_t l = strlen(faltan);
            snprintf(faltan + l, sizeof faltan - l, "%s%s", l ? ", " : "", conf[i]);
        }
    if (faltan[0]) {
        snprintf(msg, cap, "a '%s' le faltan los campos: %s", aj.modelo, faltan);
        return -1;
    }
    json_object *mazos = invocar("deckNames", NULL, msg, cap);
    if (!mazos) return -1;
    int hay = 0;
    if (json_object_is_type(mazos, json_type_array))
        for (size_t i = 0; i < json_object_array_length(mazos); i++)
            hay |= !strcmp(json_object_get_string(json_object_array_get_idx(mazos, i)), aj.mazo);
    json_object_put(mazos);
    if (!hay) snprintf(msg, cap, "conectado, pero el mazo '%s' no existe (Anki lo crea al agregar)", aj.mazo);
    else snprintf(msg, cap, "conectado: mazo %s, tipo %s, campos bien", aj.mazo, aj.modelo);
    return 0;
}

int anki_listar(const char *accion, const char *modelo, char (*out)[128], int max, char *err, size_t cap)
{
    json_object *p = NULL;
    if (modelo) {
        p = json_object_new_object();
        json_object_object_add(p, "modelName", json_object_new_string(modelo));
    }
    json_object *r = invocar(accion, p, err, cap);
    if (!r) return -1;
    int n = 0;
    if (json_object_is_type(r, json_type_array))
        for (size_t i = 0; i < json_object_array_length(r) && n < max; i++)
            snprintf(out[n++], 128, "%s", json_object_get_string(json_object_array_get_idx(r, i)));
    json_object_put(r);
    return n;
}

/* ---------- imágenes: JPEG en memoria + base64 ---------- */

static unsigned char *a_jpeg(const Imagen *im, int max_ancho, unsigned long *tam)
{
    /* Achicar si hace falta (promedio de cajas: barato y sin aliasing feo). */
    int w = im->w, h = im->h;
    const uint8_t *px = im->rgb;
    uint8_t *chico = NULL;
    if (w < 1 || h < 1 || !px) return NULL;
    if (w > max_ancho) {
        int nw = max_ancho, nh = (int)((long)h * nw / w);
        if (nh < 1) nh = 1;
        chico = malloc((size_t)nw * (size_t)nh * 3);
        if (!chico) return NULL;
        for (int y = 0; y < nh; y++)
            for (int x = 0; x < nw; x++) {
                int x0 = x * w / nw, x1 = (x + 1) * w / nw, y0 = y * h / nh, y1 = (y + 1) * h / nh;
                for (int c = 0; c < 3; c++) {
                    unsigned s = 0, n = 0;
                    for (int yy = y0; yy < y1; yy++)
                        for (int xx = x0; xx < x1; xx++, n++) s += im->rgb[3 * ((size_t)yy * (size_t)w + (size_t)xx) + (size_t)c];
                    chico[3 * ((size_t)y * (size_t)nw + (size_t)x) + (size_t)c] = (uint8_t)(n ? s / n : 0);
                }
            }
        w = nw;
        h = nh;
        px = chico;
    }
    struct jpeg_compress_struct c;
    struct jpeg_error_mgr e;
    unsigned char *salida = NULL;
    c.err = jpeg_std_error(&e);
    jpeg_create_compress(&c);
    jpeg_mem_dest(&c, &salida, tam);
    c.image_width = (JDIMENSION)w;
    c.image_height = (JDIMENSION)h;
    c.input_components = 3;
    c.in_color_space = JCS_RGB;
    jpeg_set_defaults(&c);
    jpeg_set_quality(&c, 82, TRUE);
    jpeg_start_compress(&c, TRUE);
    while (c.next_scanline < c.image_height) {
        JSAMPROW fila = (JSAMPROW)(px + 3 * (size_t)c.next_scanline * (size_t)w);
        jpeg_write_scanlines(&c, &fila, 1);
    }
    jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    free(chico);
    return salida;
}

static char *base64(const unsigned char *d, size_t n)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *o = malloc(4 * ((n + 2) / 3) + 1), *p = o;
    if (!o) return NULL;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)d[i] << 16 | (i + 1 < n ? (uint32_t)d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
        *p++ = T[v >> 18];
        *p++ = T[(v >> 12) & 63];
        *p++ = i + 1 < n ? T[(v >> 6) & 63] : '=';
        *p++ = i + 2 < n ? T[v & 63] : '=';
    }
    *p = 0;
    return o;
}

/* Sube la imagen a la carpeta de medios de Anki y devuelve el <img> para el campo. */
static int guardar_imagen(const Imagen *im, char tipo, int max_ancho, char *html, size_t cap, char *err, size_t caperr)
{
    unsigned long tam = 0;
    unsigned char *jpg = a_jpeg(im, max_ancho, &tam);
    if (!jpg) {
        snprintf(err, caperr, "no pude codificar la imagen");
        return -1;
    }
    char *b64 = base64(jpg, tam);
    free(jpg);
    if (!b64) {
        snprintf(err, caperr, "sin memoria para codificar la imagen");
        return -1;
    }
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    char nombre[96];
    snprintf(nombre, sizeof nombre, "yomipop_%c_%lld.jpg", tipo, (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
    json_object *p = json_object_new_object();
    json_object_object_add(p, "filename", json_object_new_string(nombre));
    json_object_object_add(p, "data", json_object_new_string(b64));
    free(b64);
    json_object *r = invocar("storeMediaFile", p, err, caperr);
    if (!r) return -1;
    json_object_put(r);
    size_t l = strlen(html);
    snprintf(html + l, cap - l, "<img src=\"%s\">", nombre);
    return 0;
}

int anki_subir_archivo(const char *ruta, const char *nombre, char *err, size_t caperr)
{
    FILE *f = fopen(ruta, "rb");
    if (!f) {
        snprintf(err, caperr, "no pude abrir %s", ruta);
        return -1;
    }
    unsigned char *d = NULL;
    size_t n = 0, cap = 0, r;
    const size_t max = 16u << 20;
    do { /* las imágenes de diccionario son chicas: entera a memoria */
        if (n == cap) {
            if (cap >= max) {
                if (fgetc(f) == EOF) break; /* justo en el tope (o error, chequeado abajo) */
                free(d);
                fclose(f);
                snprintf(err, caperr, "%s es demasiado grande", ruta);
                return -1;
            }
            size_t ncap = cap ? cap * 2 : 65536;
            if (ncap > max) ncap = max;
            unsigned char *x = realloc(d, ncap);
            if (!x) {
                free(d);
                fclose(f);
                snprintf(err, caperr, "sin memoria para leer %s", ruta);
                return -1;
            }
            d = x;
            cap = ncap;
        }
        r = fread(d + n, 1, cap - n, f);
        n += r;
    } while (r > 0);
    int err_lect = ferror(f);
    fclose(f);
    if (err_lect) {
        free(d);
        snprintf(err, caperr, "error leyendo %s", ruta);
        return -1;
    }
    char *b64 = base64(d, n);
    free(d);
    if (!b64) {
        snprintf(err, caperr, "sin memoria para codificar la imagen");
        return -1;
    }
    json_object *p = json_object_new_object();
    json_object_object_add(p, "filename", json_object_new_string(nombre));
    json_object_object_add(p, "data", json_object_new_string(b64));
    free(b64);
    json_object *res = invocar("storeMediaFile", p, err, caperr);
    if (!res) return -1;
    json_object_put(res);
    return 0;
}

static void poner(json_object *campos_nota, json_object *campos, const char *configurado, const char *valor,
                  char *faltan, size_t cap)
{
    if (!configurado[0] || !valor) return;
    const char *real = resolver(campos, configurado);
    if (!real) {
        size_t l = strlen(faltan);
        snprintf(faltan + l, cap - l, "%s%s", l ? ", " : "", configurado);
        return;
    }
    json_object *ya;
    if (json_object_object_get_ex(campos_nota, real, &ya)) { /* dos valores en el mismo campo: se juntan */
        char *junto;
        if (asprintf(&junto, "%s<br>%s", json_object_get_string(ya), valor) < 0) return;
        json_object_object_add(campos_nota, real, json_object_new_string(junto));
        free(junto);
    } else {
        json_object_object_add(campos_nota, real, json_object_new_string(valor));
    }
}

/* {term} y {reading} de una URL de audio de Yomitan, con el texto en UTF-8 escapado (%XX) */
static void armar_url(const char *plantilla, const char *termino, const char *lectura, char *o, size_t cap)
{
    size_t j = 0;
    for (const char *p = plantilla; *p && j + 4 < cap;) {
        const char *v = !strncmp(p, "{term}", 6) ? termino : !strncmp(p, "{reading}", 9) ? lectura : NULL;
        if (!v) { o[j++] = *p++; continue; }
        p += v == termino ? 6 : 9;
        for (const unsigned char *c = (const unsigned char *)v; *c && j + 4 < cap; c++) {
            if (isalnum(*c) || strchr("-._~", *c)) o[j++] = (char)*c;
            else j += (size_t)snprintf(o + j, cap - j, "%%%02X", *c);
        }
    }
    o[j] = 0;
}

/* El audio de la palabra sola, como el botón de Yomitan: AnkiConnect lo baja de aj.url_audio y lo
 * guarda entre los medios. JapanesePod101 devuelve, si no tiene la palabra, siempre el mismo MP3 de «no
 * disponible» (52288 bytes): con skipHash AnkiConnect no lo guarda. 1 y "[sound:…]" en son si hay. */
static int audio_palabra(const char *termino, const char *lectura, char *son, size_t cap)
{
    char url[1024], err[300] = "";
    armar_url(aj.url_audio, termino, lectura, url, sizeof url);
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    char nombre[96];
    snprintf(nombre, sizeof nombre, "yomipop_w_%lld.mp3", (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
    json_object *p = json_object_new_object();
    json_object_object_add(p, "filename", json_object_new_string(nombre));
    json_object_object_add(p, "url", json_object_new_string(url));
    json_object_object_add(p, "skipHash", json_object_new_string("7e2c2f954ef6051373ba916f000168dc"));
    json_object *r = invocar("storeMediaFile", p, err, sizeof err);
    int hay = r && json_object_is_type(r, json_type_string);
    if (hay) snprintf(son, cap, "[sound:%s]", json_object_get_string(r));
    else fprintf(stderr, "Anki: sin audio de la palabra %s%s%s\n", termino, err[0] ? ": " : "", err);
    json_object_put(r);
    return hay;
}

long long anki_agregar(const NotaAnki *n, char *err, size_t cap)
{
    json_object *campos = campos_modelo(err, cap);
    if (!campos) return -1;
    json_object *fields = json_object_new_object();
    char faltan[256] = "";
    poner(fields, campos, aj.c_palabra, n->termino, faltan, sizeof faltan);
    poner(fields, campos, aj.c_lectura, n->lectura && n->lectura[0] ? n->lectura : n->termino, faltan, sizeof faltan);
    poner(fields, campos, aj.c_significado, n->significado_html, faltan, sizeof faltan);
    if (n->oracion_html && n->oracion_html[0]) poner(fields, campos, aj.c_oracion, n->oracion_html, faltan, sizeof faltan);
    /* Validar el campo de imagen antes de subir medios, para no dejar .jpg huérfanos en Anki. */
    const char *medios[] = {aj.c_imagen, n->audio && n->audio[0] ? aj.c_audio : "", aj.url_audio[0] ? aj.c_audio_palabra : ""};
    for (int i = 0; i < 3; i++)
        if (medios[i][0] && !resolver(campos, medios[i])) {
            size_t l = strlen(faltan);
            snprintf(faltan + l, sizeof faltan - l, "%s%s", l ? ", " : "", medios[i]);
        }
    if (faltan[0]) {
        snprintf(err, cap, "el tipo de nota '%s' no tiene los campos: %s", aj.modelo, faltan);
        goto mal;
    }
    if (aj.c_imagen[0]) {
        char html[512] = "";
        int par = !strcmp(aj.modo_imagen, "paragraph") || !strcmp(aj.modo_imagen, "both");
        int comp = !strcmp(aj.modo_imagen, "fullscreen") || !strcmp(aj.modo_imagen, "both");
        if (par && n->parrafo && guardar_imagen(n->parrafo, 'p', 1280, html, sizeof html, err, cap)) goto mal;
        if (comp && n->captura && guardar_imagen(n->captura, 's', 1920, html, sizeof html, err, cap)) goto mal;
        if (html[0]) poner(fields, campos, aj.c_imagen, html, faltan, sizeof faltan);
    }
    if (aj.c_audio[0] && n->audio && n->audio[0]) {
        const char *ext = strrchr(n->audio, '.');
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        char nombre[96], son[128];
        snprintf(nombre, sizeof nombre, "yomipop_v_%lld%.8s", (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000,
                 ext ? ext : ".wav");
        if (anki_subir_archivo(n->audio, nombre, err, cap)) goto mal;
        snprintf(son, sizeof son, "[sound:%s]", nombre);
        poner(fields, campos, aj.c_audio, son, faltan, sizeof faltan);
    }
    if (aj.c_audio_palabra[0] && aj.url_audio[0]) { /* si no hay o falla, la nota va igual, sin él */
        char son[128];
        if (audio_palabra(n->termino, n->lectura && n->lectura[0] ? n->lectura : n->termino, son, sizeof son))
            poner(fields, campos, aj.c_audio_palabra, son, faltan, sizeof faltan);
    }
    /* como meikipop: Anki rechaza la nota "vacía" si el primer campo no tiene nada */
    json_object *primero;
    const char *nombre0 = json_object_get_string(json_object_array_get_idx(campos, 0));
    if (!nombre0 || !json_object_object_get_ex(fields, nombre0, &primero) || !json_object_get_string_len(primero)) {
        snprintf(err, cap, "el primer campo de '%s' es '%s' y tiene que estar lleno", aj.modelo, nombre0 ? nombre0 : "?");
        goto mal;
    }
    json_object *nota = json_object_new_object(), *opciones = json_object_new_object(), *tags = json_object_new_array();
    json_object_object_add(nota, "deckName", json_object_new_string(aj.mazo));
    json_object_object_add(nota, "modelName", json_object_new_string(aj.modelo));
    json_object_object_add(nota, "fields", fields);
    char etq[256];
    snprintf(etq, sizeof etq, "%s", aj.etiquetas);
    for (char *t = strtok(etq, " ,"); t; t = strtok(NULL, " ,")) json_object_array_add(tags, json_object_new_string(t));
    json_object_object_add(nota, "tags", tags);
    json_object_object_add(opciones, "allowDuplicate", json_object_new_boolean(aj.duplicados));
    json_object_object_add(nota, "options", opciones);
    json_object *p = json_object_new_object();
    json_object_object_add(p, "note", nota);
    json_object *r = invocar("addNote", p, err, cap);
    if (!r) return -1;
    long long id = json_object_get_int64(r);
    json_object_put(r);
    return id;
mal:
    json_object_put(fields);
    return -1;
}
