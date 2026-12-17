// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * La lista de diccionarios: cuáles hay, en qué orden (el primero tiene prioridad en el popup) y
 * cuáles están activos. Vive en ~/.config/yomiocr/diccionarios.ini; los índices importados, en
 * ~/.local/share/yomiocr/diccionarios/. La comparten el popup y la ventana de configuración.
 */
#ifndef DICCIONARIOS_H
#define DICCIONARIOS_H
#include <limits.h>
#include <stddef.h>

#define MAX_DICS 12

typedef struct {
    char nombre[128];
    char ruta[PATH_MAX]; /* el .ydx */
    int activo;
} DicInfo;

/* Lee la lista. Sin archivo todavía: el jitendex.ydx instalado (si está) más los .ydx de la
 * carpeta. Los que ya no existen en disco se omiten. Devuelve cuántos dejó en d. */
int dics_leer(DicInfo *d, int max);
/* Escribe la lista (reemplazo atómico). 0 si salió bien. */
int dics_guardar(const DicInfo *d, int n);
/* Carpeta de los índices importados (la crea si falta). NULL si no se pudo. */
const char *dics_carpeta(void);
/* Cambia cada vez que se guarda la lista: para que el popup sepa cuándo recargar. */
long long dics_version(void);

/* Las imágenes de un diccionario las deja el importador en una carpeta al lado: x.ydx -> x.img. */
void dics_carpeta_img(const char *ydx, char *o, size_t cap);
int dics_borrar_img(const char *ydx); /* la borra entera; 0 si no existe */

/* Nombre para el popup, sin la fecha o versión que suelen traer: "Jitendex [2023-12-12]" -> "Jitendex". */
void dics_nombre_corto(const char *nombre, char *o, size_t cap);

/* Busca un archivo de datos instalado (deconjugator.json, importar.py...): en
 * ~/.local/share/yomiocr, junto al binario (data/) y en /usr/share/yomiocr. */
int datos_ruta(const char *nombre, char *o, size_t cap);
int datos_hay(const char *nombre, char *o, size_t cap); /* igual, sin avisar si no está */
#endif
