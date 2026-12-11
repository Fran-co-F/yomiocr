// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Selector de archivos del sistema por xdg-desktop-portal (org.freedesktop.portal.FileChooser),
 * sin toolkit: el diálogo lo dibuja el portal (GTK, KDE...) y la respuesta llega por D-Bus.
 */
#ifndef PORTAL_H
#define PORTAL_H
#include <stddef.h>

/* Pide un archivo. Cuando el usuario elige, llama a listo(ruta, NULL); si cancela, listo(NULL, NULL);
 * si el portal falla, listo(NULL, motivo). -1 (y motivo en err) si ni siquiera se pudo pedir. */
int portal_abrir(const char *titulo, const char *filtro, const char *patron,
                 void (*listo)(const char *ruta, const char *err), char *err, size_t cap);
/* Para el bucle de eventos: fd y eventos a esperar (-1 si no hay conexión), y procesar.
 * Llamar a portal_procesar() antes de cada espera: puede haber mensajes ya leídos. */
int portal_fd(void);
short portal_eventos(void);
void portal_procesar(void);
void portal_cerrar(void);
#endif
