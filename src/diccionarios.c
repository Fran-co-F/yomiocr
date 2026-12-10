// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "diccionarios.h"

#include <dirent.h>
#include <ftw.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void xdg(const char *var, const char *defecto, const char *sub, char *o, size_t cap)
{
    const char *x = getenv(var), *home = getenv("HOME");
    if (x && x[0]) snprintf(o, cap, "%s/yomiocr%s", x, sub);
    else snprintf(o, cap, "%s/%s/yomiocr%s", home ? home : ".", defecto, sub);
}

/* mkdir -p */
static int crear_carpetas(const char *ruta)
{
    char t[PATH_MAX];
    snprintf(t, sizeof t, "%s", ruta);
    for (char *p = t + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            mkdir(t, 0755); /* si ya existe, da igual */
            *p = '/';
        }
    return mkdir(t, 0755) && access(t, W_OK) ? -1 : 0;
}

static int buscar_datos(const char *nombre, char *o, size_t cap, int avisar)
{
    char exe[PATH_MAX];
    ssize_t l = readlink("/proc/self/exe", exe, sizeof exe - 1);
    exe[l > 0 ? l : 0] = 0;
    char c[3][PATH_MAX], base[PATH_MAX];
    xdg("XDG_DATA_HOME", ".local/share", "", base, sizeof base);
    snprintf(c[0], sizeof c[0], "%.3900s/%.150s", base, nombre);
    snprintf(c[1], sizeof c[1], "%s/data/%s", dirname(exe), nombre);
    snprintf(c[2], sizeof c[2], "/usr/share/yomiocr/%s", nombre);
    for (int i = 0; i < 3; i++)
        if (!access(c[i], R_OK) && strlen(c[i]) < cap) {
            memcpy(o, c[i], strlen(c[i]) + 1);
            return 0;
        }
    if (avisar) fprintf(stderr, "no encuentro %s (buscado en %s, %s y %s)\n", nombre, c[0], c[1], c[2]);
    return -1;
}

int datos_ruta(const char *nombre, char *o, size_t cap) { return buscar_datos(nombre, o, cap, 1); }

void dics_nombre_corto(const char *nombre, char *o, size_t cap)
{
    snprintf(o, cap, "%.*s", (int)strcspn(nombre, "[("), nombre);
    size_t k = strlen(o);
    while (k && o[k - 1] == ' ') o[--k] = 0;
    if (!k) snprintf(o, cap, "%s", nombre); /* todo era "[...]": mejor entero que vacío */
}

static void ruta_lista(char *o, size_t cap) { xdg("XDG_CONFIG_HOME", ".config", "/diccionarios.ini", o, cap); }

void dics_carpeta_img(const char *ydx, char *o, size_t cap)
{
    size_t l = strlen(ydx);
    if (l > 4 && !strcmp(ydx + l - 4, ".ydx")) l -= 4;
    snprintf(o, cap, "%.*s.img", (int)l, ydx);
}

static int borrar_uno(const char *ruta, const struct stat *st, int tipo, struct FTW *f)
{
    (void)st;
    (void)tipo;
    (void)f;
    return remove(ruta);
}

int dics_borrar_img(const char *ydx)
{
    char c[PATH_MAX];
    struct stat st;
    dics_carpeta_img(ydx, c, sizeof c);
    if (lstat(c, &st) || !S_ISDIR(st.st_mode)) return 0;
    /* de adentro hacia afuera, sin seguir enlaces */
    return nftw(c, borrar_uno, 16, FTW_DEPTH | FTW_PHYS);
}

const char *dics_carpeta(void)
{
    static char c[PATH_MAX];
    char base[PATH_MAX];
    xdg("XDG_DATA_HOME", ".local/share", "", base, sizeof base);
    snprintf(c, sizeof c, "%.4000s/diccionarios", base);
    return crear_carpetas(c) ? NULL : c;
}

long long dics_version(void)
{
    char r[PATH_MAX];
    struct stat st;
    ruta_lista(r, sizeof r);
    if (stat(r, &st)) return 0;
    return (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
}

static int ya_esta(const DicInfo *d, int n, const char *ruta)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(d[i].ruta, ruta)) return 1;
    return 0;
}

static void agregar(DicInfo *d, int *n, int max, const char *nombre, const char *ruta, int activo)
{
    if (*n >= max || ya_esta(d, *n, ruta) || access(ruta, R_OK)) return;
    snprintf(d[*n].nombre, sizeof d[*n].nombre, "%s", nombre);
    snprintf(d[*n].ruta, sizeof d[*n].ruta, "%s", ruta);
    d[*n].activo = activo;
    (*n)++;
}

int dics_leer(DicInfo *d, int max)
{
    int n = 0;
    char r[PATH_MAX], linea[PATH_MAX + 256];
    ruta_lista(r, sizeof r);
    FILE *f = fopen(r, "r");
    if (f) {
        /* activo <TAB> ruta <TAB> nombre */
        while (fgets(linea, sizeof linea, f)) {
            linea[strcspn(linea, "\r\n")] = 0;
            if (linea[0] == '#' || !linea[0]) continue;
            char *t1 = strchr(linea, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
            if (!t2) continue;
            *t1 = *t2 = 0;
            agregar(d, &n, max, t2 + 1, t1 + 1, atoi(linea) != 0);
        }
        fclose(f);
    } else { /* primera vez: el diccionario que instaló «make install» */
        char j[PATH_MAX];
        if (!buscar_datos("jitendex.ydx", j, sizeof j, 0)) agregar(d, &n, max, "Jitendex", j, 1);
    }
    /* .ydx que están en la carpeta pero no en la lista (copiados a mano): al final, activos */
    const char *c = dics_carpeta();
    DIR *dir = c ? opendir(c) : NULL;
    for (struct dirent *e; dir && (e = readdir(dir));) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || strcmp(e->d_name + l - 4, ".ydx")) continue;
        char ruta[PATH_MAX], nombre[128];
        snprintf(ruta, sizeof ruta, "%.3800s/%.255s", c, e->d_name);
        snprintf(nombre, sizeof nombre, "%.*s", (int)(l - 4), e->d_name);
        agregar(d, &n, max, nombre, ruta, 1);
    }
    if (dir) closedir(dir);
    return n;
}

int dics_guardar(const DicInfo *d, int n)
{
    char r[PATH_MAX], tmp[PATH_MAX + 8];
    ruta_lista(r, sizeof r);
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", r);
    crear_carpetas(dirname(dir));
    snprintf(tmp, sizeof tmp, "%s.tmp", r);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "# yomiocr: diccionarios en orden de prioridad (activo, índice, nombre). Lo escribe yomiocr -c.\n");
    for (int i = 0; i < n; i++) {
        char nom[128];
        snprintf(nom, sizeof nom, "%s", d[i].nombre);
        for (char *p = nom; *p; p++)
            if (*p == '\t' || *p == '\n' || *p == '\r') *p = ' '; /* el formato es por tabs y líneas */
        fprintf(f, "%d\t%s\t%s\n", d[i].activo ? 1 : 0, d[i].ruta, nom);
    }
    if (fclose(f)) {
        unlink(tmp);
        return -1;
    }
    return rename(tmp, r);
}
