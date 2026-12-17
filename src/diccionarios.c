// SPDX-License-Identifier: GPL-3.0-or-later
#include "diccionarios.h"

#include <dirent.h>
#include <libgen.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "plat.h"

/* mkdir -p */
static int crear_carpetas(const char *ruta)
{
    char t[PATH_MAX];
    snprintf(t, sizeof t, "%s", ruta);
    for (char *p = t + 1; *p; p++)
        if (*p == '/') {
            *p = 0;
            plat_mkdir(t); /* si ya existe, da igual */
            *p = '/';
        }
    return plat_mkdir(t) && access(t, W_OK) ? -1 : 0;
}

static int buscar_datos(const char *nombre, char *o, size_t cap, int avisar)
{
    char exe[PATH_MAX];
    snprintf(exe, sizeof exe, "%s", plat_ejecutable());
    char c[3][PATH_MAX];
    snprintf(c[0], sizeof c[0], "%.3900s/yomiocr/%.150s", plat_dir_datos(), nombre);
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
int datos_hay(const char *nombre, char *o, size_t cap) { return buscar_datos(nombre, o, cap, 0); }

void dics_nombre_corto(const char *nombre, char *o, size_t cap)
{
    snprintf(o, cap, "%.*s", (int)strcspn(nombre, "[("), nombre);
    size_t k = strlen(o);
    while (k && o[k - 1] == ' ') o[--k] = 0;
    if (!k) snprintf(o, cap, "%s", nombre); /* todo era "[...]": mejor entero que vacío */
}

static void ruta_lista(char *o, size_t cap) { snprintf(o, cap, "%s/yomiocr/diccionarios.ini", plat_dir_config()); }

void dics_carpeta_img(const char *ydx, char *o, size_t cap)
{
    size_t l = strlen(ydx);
    if (l > 4 && !strcmp(ydx + l - 4, ".ydx")) l -= 4;
    snprintf(o, cap, "%.*s.img", (int)l, ydx);
}

/* rm -r: de adentro hacia afuera. Los enlaces simbólicos se borran, no se siguen (S_ISDIR de lstat). */
static int borrar_arbol(const char *ruta, int prof)
{
    struct stat st;
#ifdef _WIN32
    if (stat(ruta, &st)) return 0;
#else
    if (lstat(ruta, &st)) return 0;
#endif
    if (!S_ISDIR(st.st_mode)) return remove(ruta);
    if (prof > 16) return -1;
    DIR *d = opendir(ruta);
    int r = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            char sub[PATH_MAX];
            snprintf(sub, sizeof sub, "%s/%s", ruta, e->d_name);
            r |= borrar_arbol(sub, prof + 1);
        }
        closedir(d);
    }
    return rmdir(ruta) ? -1 : r;
}

int dics_borrar_img(const char *ydx)
{
    char c[PATH_MAX];
    struct stat st;
    dics_carpeta_img(ydx, c, sizeof c);
    if (stat(c, &st) || !S_ISDIR(st.st_mode)) return 0;
    return borrar_arbol(c, 0);
}

const char *dics_carpeta(void)
{
    static char c[PATH_MAX];
    snprintf(c, sizeof c, "%.4000s/yomiocr/diccionarios", plat_dir_datos());
    return crear_carpetas(c) ? NULL : c;
}

long long dics_version(void)
{
    char r[PATH_MAX];
    ruta_lista(r, sizeof r);
    return plat_mtime_ns(r);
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
    return plat_renombrar(tmp, r);
}
