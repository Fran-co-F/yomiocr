// SPDX-License-Identifier: GPL-3.0-or-later
#include "actualizar.h"
#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "ajustes.h"
#include "plat.h"
#include "sha256.h"

#define RELEASES "https://api.github.com/repos/Fran-co-F/yomiocr/releases?per_page=20"

static int verbose;
static void (*al_salir)(void);
static int (*esta_libre)(void);

/* La versión nueva que se encontró (si hay). */
static struct {
    char version[32], pagina[512], setup[512], nombre_setup[128], sumas[512];
} nueva;
static enum { QUIETO, BUSCANDO, BAJANDO_SUMAS, BAJANDO_SETUP, PARA_INSTALAR } paso;
static int instalar_sola; /* esta búsqueda puede instalar sin preguntar */
static char esperado[65]; /* hash del setup según SHA256SUMS.txt */
static char ruta_setup[1024];
static char avisada[32]; /* el aviso sale una vez por versión, no en cada búsqueda */

static void leer_version(const char *s, int v[3])
{
    v[0] = v[1] = v[2] = 0;
    if (*s == 'v' || *s == 'V') s++;
    for (int i = 0; i < 3 && *s >= '0' && *s <= '9'; i++) {
        v[i] = (int)strtol(s, (char **)&s, 10);
        if (*s != '.') break;
        s++;
    }
}

int act_comparar(const char *a, const char *b)
{
    int x[3], y[3];
    leer_version(a, x);
    leer_version(b, y);
    for (int i = 0; i < 3; i++)
        if (x[i] != y[i]) return x[i] > y[i] ? 1 : -1;
    return 0;
}

/* Instalada con el instalador (no el .zip): el desinstalador de Inno Setup está al lado del .exe. */
static int instalada(void)
{
#ifdef _WIN32
    char r[1024];
    snprintf(r, sizeof r, "%s", plat_ejecutable());
    char *barra = strrchr(r, '\\');
    if (!barra) return 0;
    snprintf(barra + 1, sizeof r - (size_t)(barra + 1 - r), "unins000.exe");
    struct stat st;
    return stat(r, &st) == 0;
#else
    return 0;
#endif
}

static void fallo(const char *que)
{
    fprintf(stderr, "actualización: %s\n", que);
    tray_aviso("yomiocr: no se pudo actualizar", que);
    paso = QUIETO;
}

static void instalar_ya(void)
{
    const char *argv[] = {ruta_setup, "/SILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SP-", NULL};
    fprintf(stderr, "actualización: instalando %s\n", nueva.version);
    plat_soltar_instancia(); /* si no, el instalador ve el mutex y cree que yomiocr sigue abierto */
    plat_lanzar(argv);
    paso = QUIETO;
    if (al_salir) al_salir();
}

static void setup_bajado(int estado, const char *datos, size_t n)
{
    (void)datos, (void)n;
    if (estado != 200) {
        fallo(estado < 0 ? "sin conexión al bajar el instalador" : "GitHub no dio el instalador");
        return;
    }
    char hash[65];
    if (sha256_archivo(ruta_setup, hash) || strcmp(hash, esperado)) {
        remove(ruta_setup);
        fallo("el instalador bajado no coincide con SHA256SUMS.txt");
        return;
    }
    if (verbose) fprintf(stderr, "actualización: instalador verificado (%s)\n", hash);
    paso = PARA_INSTALAR;
    if (!esta_libre || esta_libre()) instalar_ya();
}

static void sumas_bajadas(int estado, const char *datos, size_t n)
{
    (void)n;
    esperado[0] = 0;
    if (estado == 200 && datos) /* líneas «hash  nombre» (sha256sum; con «*» delante si es binario) */
        for (const char *l = datos; *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : l + strlen(l)) {
            char h[65], nom[256];
            if (sscanf(l, "%64s %255s", h, nom) == 2 && strlen(h) == 64 &&
                !strcmp(nom[0] == '*' ? nom + 1 : nom, nueva.nombre_setup)) {
                for (int i = 0; i < 64; i++) h[i] = (char)(h[i] >= 'A' && h[i] <= 'F' ? h[i] + 32 : h[i]);
                memcpy(esperado, h, 65);
            }
        }
    if (!esperado[0]) {
        fallo(estado < 0 ? "sin conexión" : "el release no trae el hash del instalador");
        return;
    }
    snprintf(ruta_setup, sizeof ruta_setup, "%s%s%s", plat_dir_temp(),
#ifdef _WIN32
             "\\",
#else
             "/",
#endif
             nueva.nombre_setup);
    paso = BAJANDO_SETUP;
    tray_ayuda("bajando la actualización…");
    if (plat_https(nueva.setup, ruta_setup, setup_bajado)) fallo("no se pudo empezar a bajar el instalador");
}

static void bajar(void)
{
    if (paso != QUIETO) return;
    paso = BAJANDO_SUMAS;
    if (plat_https(nueva.sumas, NULL, sumas_bajadas)) fallo("no se pudo empezar a bajar");
}

static const char *cadena(json_object *o, const char *k)
{
    json_object *v;
    return json_object_object_get_ex(o, k, &v) && json_object_is_type(v, json_type_string) ? json_object_get_string(v) : "";
}

static int booleano(json_object *o, const char *k)
{
    json_object *v;
    return json_object_object_get_ex(o, k, &v) && json_object_get_boolean(v);
}

static void releases_leidos(int estado, const char *datos, size_t n)
{
    (void)n;
    paso = QUIETO;
    if (estado != 200 || !datos) {
        if (verbose) fprintf(stderr, "actualización: no pude consultar GitHub (%d)\n", estado);
        return;
    }
    json_object *lista = json_tokener_parse(datos);
    if (!lista || !json_object_is_type(lista, json_type_array)) {
        json_object_put(lista);
        return;
    }
    int act[3];
    leer_version(YOMI_VERSION, act);
    const char *mejor = YOMI_VERSION;
    json_object *elegido = NULL;
    for (size_t i = 0; i < json_object_array_length(lista); i++) {
        json_object *r = json_object_array_get_idx(lista, i);
        /* las prerelease, mientras esta sea 0.x (hoy todas lo son) */
        if (booleano(r, "draft") || (booleano(r, "prerelease") && act[0] > 0)) continue;
        const char *tag = cadena(r, "tag_name");
        if (act_comparar(tag, mejor) > 0) mejor = tag, elegido = r;
    }
    if (!elegido) {
        if (verbose) fprintf(stderr, "actualización: %s es la última\n", YOMI_VERSION);
        json_object_put(lista);
        return;
    }
    memset(&nueva, 0, sizeof nueva);
    const char *tag = cadena(elegido, "tag_name");
    snprintf(nueva.version, sizeof nueva.version, "%s", tag[0] == 'v' ? tag + 1 : tag);
    snprintf(nueva.pagina, sizeof nueva.pagina, "%s", cadena(elegido, "html_url"));
    json_object *assets;
    if (json_object_object_get_ex(elegido, "assets", &assets))
        for (size_t i = 0; i < json_object_array_length(assets); i++) {
            json_object *a = json_object_array_get_idx(assets, i);
            const char *nom = cadena(a, "name"), *url = cadena(a, "browser_download_url");
            size_t ln = strlen(nom);
            if (ln > 10 && !strcmp(nom + ln - 10, "-setup.exe")) {
                snprintf(nueva.setup, sizeof nueva.setup, "%s", url);
                snprintf(nueva.nombre_setup, sizeof nueva.nombre_setup, "%s", nom);
            } else if (!strcmp(nom, "SHA256SUMS.txt")) {
                snprintf(nueva.sumas, sizeof nueva.sumas, "%s", url);
            }
        }
    json_object_put(lista);

    int puede_instalar = instalada() && nueva.setup[0] && nueva.sumas[0];
    fprintf(stderr, "actualización: hay una versión nueva, %s (esta es %s)%s\n", nueva.version, YOMI_VERSION,
            puede_instalar ? "" : "; bajala de la página del release");
    char et[96];
    snprintf(et, sizeof et, puede_instalar ? "Actualizar a %s" : "Versión %s disponible…", nueva.version);
    tray_actualizacion(et);
    if (puede_instalar && instalar_sola && !strcmp(aj.actualizar, "instalar")) {
        bajar();
    } else if (strcmp(avisada, nueva.version)) {
        snprintf(avisada, sizeof avisada, "%s", nueva.version);
        char t[160];
        snprintf(t, sizeof t, puede_instalar ? "Está la %s: clic acá o en «Actualizar» del menú de la bandeja."
                                             : "Está la %s: clic acá para ver el release.",
                 nueva.version);
        tray_aviso("yomiocr: hay una versión nueva", t);
    }
}

void act_iniciar(int v, void (*salir)(void), int (*libre)(void))
{
    verbose = v;
    al_salir = salir;
    esta_libre = libre;
}

void act_buscar(int instalar)
{
    if (paso != QUIETO || !strcmp(aj.actualizar, "no")) return;
    const char *url = getenv("YOMIOCR_ACTUALIZAR_URL"); /* para probar con un servidor local */
    instalar_sola = instalar;
    paso = BUSCANDO;
    if (plat_https(url && url[0] ? url : RELEASES, NULL, releases_leidos)) paso = QUIETO;
}

void act_click(void)
{
    if (!nueva.version[0]) return;
    if (instalada() && nueva.setup[0] && nueva.sumas[0]) {
        if (paso == PARA_INSTALAR) instalar_ya();
        else bajar();
        return;
    }
    if (nueva.pagina[0]) plat_abrir_url(nueva.pagina);
}

void act_pendiente(void)
{
    if (paso == PARA_INSTALAR && (!esta_libre || esta_libre())) instalar_ya();
}
