/* Mismo comportamiento que meikipop/anki/client.py. */
#define _GNU_SOURCE
#include "anki.h"

#include "ajustes.h"
#include "utf8.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h> /* antes de jpeglib.h, que usa FILE */
#include <jpeglib.h>
#include <json-c/json.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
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

/* ---------- HTTP + JSON ---------- */

static int escribir_todo(int fd, const char *buf, size_t len)
{
    for (size_t enviado = 0; enviado < len;) {
        ssize_t w = write(fd, buf + enviado, len - enviado);
        if (w < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (w == 0) {
            errno = EPIPE;
            return -1;
        }
        enviado += (size_t)w;
    }
    return 0;
}

/* POST de {"action":..., "version":6, "params":...}. Devuelve "result" (hay que liberar con
 * json_object_put) o NULL dejando el error en err. Se queda con `params`. */
static json_object *invocar(const char *accion, json_object *params, char *err, size_t cap)
{
    json_object *req = json_object_new_object();
    json_object_object_add(req, "action", json_object_new_string(accion));
    json_object_object_add(req, "version", json_object_new_int(6));
    json_object_object_add(req, "params", params ? params : json_object_new_object());
    const char *cuerpo = json_object_to_json_string_ext(req, JSON_C_TO_STRING_PLAIN);

    json_object *res = NULL;
    char host[128];
    int puerto;
    destino(host, sizeof host, &puerto);
    struct sockaddr_in dir = {.sin_family = AF_INET, .sin_port = htons((uint16_t)puerto)};
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (inet_pton(AF_INET, host, &dir.sin_addr) != 1) {
        snprintf(err, cap, "dirección de AnkiConnect inválida: %s (usá una IP o localhost)", host);
        goto fin;
    }
    if (fd < 0 || connect(fd, (struct sockaddr *)&dir, sizeof dir) < 0) {
        snprintf(err, cap, "Anki no está abierto (nadie escucha en %s:%d)", host, puerto);
        goto fin;
    }
    struct timeval to = {4, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof to);
    size_t largo = strlen(cuerpo);
    char cab[512];
    int nc = snprintf(cab, sizeof cab,
                      "POST / HTTP/1.1\r\nHost: %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n"
                      "Connection: close\r\n\r\n",
                      host, largo);
    if (nc < 0 || (size_t)nc >= sizeof cab || escribir_todo(fd, cab, (size_t)nc) < 0 ||
        escribir_todo(fd, cuerpo, largo) < 0) {
        snprintf(err, cap, "AnkiConnect cortó la conexión: %s", strerror(errno));
        goto fin;
    }
    size_t capr = 65536, n = 0;
    char *r = malloc(capr);
    if (!r) {
        snprintf(err, cap, "sin memoria para respuesta de AnkiConnect");
        goto fin;
    }
    ssize_t k;
    int err_lectura = 0;
    for (;;) {
        k = read(fd, r + n, capr - n - 1);
        if (k < 0) {
            if (errno == EINTR) continue;
            err_lectura = errno;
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
        if (err_lectura == EAGAIN || err_lectura == EWOULDBLOCK)
            snprintf(err, cap, "Anki no contestó en 4 s (¿hay un diálogo abierto en Anki?)");
        else if (!n)
            snprintf(err, cap, "AnkiConnect cerró sin contestar%s%s", err_lectura ? ": " : "",
                     err_lectura ? strerror(err_lectura) : "");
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
    if (fd >= 0) close(fd);
    json_object_put(req);
    return res;
}

/* Nombres reales de los campos del tipo de nota (la config puede venir en otra capitalización). */
static json_object *campos_modelo(char *err, size_t cap)
{
    static json_object *cache;
    static time_t cuando;
    static char de[128], de_url[128]; /* el tipo de nota y URL de la caché */
    if (cache && time(NULL) - cuando < 20 && !strcmp(de, aj.modelo) && !strcmp(de_url, aj.anki_url)) return cache;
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

/*
 * Texto "limpio" de un campo o término, para comparar: sin etiquetas HTML, &nbsp; como espacio y
 * sin espacios (ASCII ni el japonés 　) a los costados.
 */
static void limpiar(const char *s, char *o, size_t cap)
{
    size_t k = 0;
    while (*s && k + 1 < cap) {
        if (*s == '<') { /* etiqueta: se saltea entera */
            const char *f = strchr(s, '>');
            if (f) {
                s = f + 1;
                continue;
            }
        }
        if (*s == '[') { /* furigana de Anki: 猫[ねこ] */
            const char *f = strchr(s, ']');
            if (f) {
                s = f + 1;
                continue;
            }
        }
        if (!strncmp(s, "&nbsp;", 6)) {
            o[k++] = ' ';
            s += 6;
            continue;
        }
        o[k++] = *s++;
    }
    o[k] = 0;
    char *a = o;
    for (;;) { /* puntas: espacio ASCII o U+3000 (E3 80 80) */
        if (*a == ' ' || *a == '\t' || *a == '\n' || *a == '\r') a++;
        else if (!strncmp(a, "\xE3\x80\x80", 3)) a += 3;
        else break;
    }
    size_t n = strlen(a);
    for (;;) {
        if (n && (a[n - 1] == ' ' || a[n - 1] == '\t' || a[n - 1] == '\n' || a[n - 1] == '\r')) n--;
        else if (n >= 3 && !strncmp(a + n - 3, "\xE3\x80\x80", 3)) n -= 3;
        else break;
    }
    memmove(o, a, n);
    o[n] = 0;
}

/* Para comparar: limpio y con katakana pasado a hiragana (カワイイ = かわいい). */
static void normalizar(const char *s, char *o, size_t cap)
{
    char l[1024];
    limpiar(s, l, sizeof l);
    size_t k = 0;
    for (const char *p = l; *p && k + 5 < cap;) {
        int n;
        uint32_t c = utf8_dec(p, &n);
        if (n < 1) break;
        p += n;
        if (c >= 0x30A1 && c <= 0x30F6) c -= 0x60;
        k += (size_t)utf8_enc(c, o + k);
    }
    o[k] = 0;
}

/* Lo mismo pero al revés, para pedirle a Anki la forma en katakana. */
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

/* findNotes con (campo:v1 OR campo:v2 ...), cada valor envuelto en `envoltura` ("" o "*"). */
static json_object *consulta(const char *campo_e, char (*vals)[1100], int nv, const char *env, char *err, size_t cap)
{
    char mazo_e[512], q[6000];
    size_t k = 0;
    if (aj.alcance_mazo) {
        escapar(aj.mazo, mazo_e, sizeof mazo_e);
        k += (size_t)snprintf(q, sizeof q, "\"deck:%s\" ", mazo_e);
    }
    k += (size_t)snprintf(q + k, sizeof q - k, "(");
    for (int i = 0; i < nv && k < sizeof q; i++)
        k += (size_t)snprintf(q + k, sizeof q - k, "%s\"%s:%s%s%s\"", i ? " OR " : "", campo_e, env, vals[i], env);
    if (k < sizeof q) snprintf(q + k, sizeof q - k, ")");
    json_object *p = json_object_new_object();
    json_object_object_add(p, "query", json_object_new_string(q));
    return invocar("findNotes", p, err, cap);
}

/*
 * Notas cuyo campo de palabra es el término o su lectura (en hiragana o katakana), ignorando
 * espacios, HTML y furigana alrededor.
 */
static json_object *buscar_notas(const char *termino, const char *lectura, char *err, size_t cap)
{
    char campo_e[128], n_term[1024], n_lect[1024], tmp[1024];
    char vals[3][1100];
    int nv = 0;
    json_object *campos = campos_modelo(err, cap);
    if (!campos) return NULL;
    const char *campo = resolver(campos, aj.c_palabra);
    if (!campo) {
        snprintf(err, cap, "el tipo de nota '%s' no tiene el campo '%s'", aj.modelo, aj.c_palabra);
        return NULL;
    }
    escapar(campo, campo_e, sizeof campo_e);
    normalizar(termino, n_term, sizeof n_term);
    normalizar(lectura ? lectura : "", n_lect, sizeof n_lect);
    limpiar(termino, tmp, sizeof tmp);
    escapar(tmp, vals[nv++], sizeof vals[0]);
    if (n_lect[0] && strcmp(n_lect, n_term)) {
        escapar(n_lect, vals[nv++], sizeof vals[0]); /* lectura en hiragana */
        a_katakana(n_lect, tmp, sizeof tmp);
        escapar(tmp, vals[nv++], sizeof vals[0]); /* y en katakana */
    } else if (strcmp(tmp, n_term)) {
        escapar(n_term, vals[nv++], sizeof vals[0]); /* término en katakana: también en hiragana */
    }

    /* 1) exacta: el caso normal, una sola consulta */
    json_object *ids = consulta(campo_e, vals, nv, "", err, cap);
    if (!ids || (json_object_is_type(ids, json_type_array) && json_object_array_length(ids) > 0)) return ids;
    json_object_put(ids);

    /* 2) el campo contiene alguna forma: traer esas notas y comparar el campo normalizado */
    json_object *cand = consulta(campo_e, vals, nv, "*", err, cap);
    if (!cand || !json_object_is_type(cand, json_type_array) || !json_object_array_length(cand)) return cand;
    if (json_object_array_length(cand) > 300) json_object_array_del_idx(cand, 300, json_object_array_length(cand) - 300);
    json_object *p = json_object_new_object();
    json_object_object_add(p, "notes", cand); /* p se queda con cand */
    json_object *info = invocar("notesInfo", p, err, cap);
    if (!info) return NULL;
    json_object *out = json_object_new_array();
    for (size_t i = 0; json_object_is_type(info, json_type_array) && i < json_object_array_length(info); i++) {
        json_object *n = json_object_array_get_idx(info, i), *fs, *f, *v, *id;
        if (!json_object_object_get_ex(n, "fields", &fs) || !json_object_object_get_ex(fs, campo, &f) ||
            !json_object_object_get_ex(f, "value", &v) || !json_object_object_get_ex(n, "noteId", &id))
            continue;
        char val[1024];
        normalizar(json_object_get_string(v), val, sizeof val);
        if (!strcmp(val, n_term) || (n_lect[0] && !strcmp(val, n_lect)))
            json_object_array_add(out, json_object_get(id));
    }
    json_object_put(info);
    return out;
}

int anki_existe(const char *termino, const char *lectura, char *err, size_t cap)
{
    json_object *ids = buscar_notas(termino, lectura, err, cap);
    if (!ids) return -1;
    int r = json_object_is_type(ids, json_type_array) && json_object_array_length(ids) > 0;
    json_object_put(ids);
    return r;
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
    const char *conf[] = {aj.c_palabra, aj.c_lectura, aj.c_significado, aj.c_oracion, aj.c_imagen};
    for (int i = 0; i < 5; i++)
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
    if (aj.c_imagen[0] && !resolver(campos, aj.c_imagen)) {
        size_t l = strlen(faltan);
        snprintf(faltan + l, sizeof faltan - l, "%s%s", l ? ", " : "", aj.c_imagen);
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
