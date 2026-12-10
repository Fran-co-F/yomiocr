// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include <stddef.h>

#include "portal.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

static sd_bus *bus;
static sd_bus_slot *espera; /* la señal Response del pedido en curso */
static void (*avisar)(const char *ruta, const char *err);

/* "file:///home/x/Mis%20cosas/a.zip" -> "/home/x/Mis cosas/a.zip" */
static int uri_a_ruta(const char *uri, char *o, size_t cap)
{
    if (strncmp(uri, "file://", 7)) return -1;
    const char *p = uri + 7;
    size_t k = 0;
    while (*p && k + 1 < cap) {
        if (p[0] == '%' && p[1] && p[2]) {
            char h[3] = {p[1], p[2], 0};
            char *fin;
            long v = strtol(h, &fin, 16);
            if (*fin || v <= 0) return -1;
            o[k++] = (char)v;
            p += 3;
        } else {
            o[k++] = *p++;
        }
    }
    o[k] = 0;
    return *p ? -1 : 0;
}

/* Response(u respuesta, a{sv} resultados): 0 = eligió, 1 = canceló, 2 = otro error. */
static int al_responder(sd_bus_message *m, void *d, sd_bus_error *e)
{
    (void)d;
    (void)e;
    void (*cb)(const char *, const char *) = avisar;
    espera = sd_bus_slot_unref(espera);
    avisar = NULL;
    uint32_t resp = 2;
    char ruta[4096] = "";
    if (sd_bus_message_read(m, "u", &resp) >= 0 && resp == 0 && sd_bus_message_enter_container(m, 'a', "{sv}") >= 0) {
        while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
            const char *clave;
            if (sd_bus_message_read(m, "s", &clave) < 0) break;
            if (!strcmp(clave, "uris") && sd_bus_message_enter_container(m, 'v', "as") >= 0) {
                const char *uri;
                if (sd_bus_message_enter_container(m, 'a', "s") >= 0) {
                    if (sd_bus_message_read(m, "s", &uri) > 0 && uri_a_ruta(uri, ruta, sizeof ruta)) ruta[0] = 0;
                    sd_bus_message_exit_container(m);
                }
                sd_bus_message_exit_container(m);
            } else {
                sd_bus_message_skip(m, "v");
            }
            sd_bus_message_exit_container(m);
        }
    }
    if (!cb) return 0;
    if (resp == 0 && ruta[0]) cb(ruta, NULL);
    else if (resp == 0) cb(NULL, "el portal devolvió un archivo que no es local");
    else if (resp == 1) cb(NULL, NULL);
    else cb(NULL, "el selector de archivos falló");
    return 0;
}

/* Respuesta a OpenFile: si dio error (no hay portal o no implementa FileChooser), avisar ya. */
static int al_pedir(sd_bus_message *m, void *d, sd_bus_error *e)
{
    (void)d;
    (void)e;
    const sd_bus_error *err = sd_bus_message_get_error(m);
    if (err && avisar) {
        void (*cb)(const char *, const char *) = avisar;
        char t[300];
        snprintf(t, sizeof t, "no hay selector de archivos (xdg-desktop-portal): %s", err->message ? err->message : err->name);
        espera = sd_bus_slot_unref(espera);
        avisar = NULL;
        cb(NULL, t);
    }
    return 0;
}

int portal_abrir(const char *titulo, const char *filtro, const char *patron,
                 void (*listo)(const char *ruta, const char *err), char *err, size_t cap)
{
    if (avisar) {
        snprintf(err, cap, "el selector de archivos ya está abierto");
        return -1;
    }
    if (!bus && sd_bus_open_user(&bus) < 0) {
        bus = NULL;
        snprintf(err, cap, "no pude conectarme al bus de la sesión");
        return -1;
    }
    /* El portal responde en /org/freedesktop/portal/desktop/request/<remitente>/<token>: se escucha
     * esa ruta ANTES de pedir, así la respuesta no se puede perder. */
    const char *unico;
    if (sd_bus_get_unique_name(bus, &unico) < 0) {
        snprintf(err, cap, "el bus no me dio nombre");
        return -1;
    }
    static unsigned cuenta;
    char token[32], remitente[64], ruta[160];
    snprintf(token, sizeof token, "yomiocr%d_%u", (int)getpid(), ++cuenta);
    snprintf(remitente, sizeof remitente, "%s", unico + (unico[0] == ':'));
    for (char *p = remitente; *p; p++)
        if (*p == '.') *p = '_';
    snprintf(ruta, sizeof ruta, "/org/freedesktop/portal/desktop/request/%s/%s", remitente, token);
    int r = sd_bus_match_signal(bus, &espera, "org.freedesktop.portal.Desktop", ruta, "org.freedesktop.portal.Request",
                                "Response", al_responder, NULL);
    sd_bus_message *m = NULL;
    if (r >= 0)
        r = sd_bus_message_new_method_call(bus, &m, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                           "org.freedesktop.portal.FileChooser", "OpenFile");
    if (r >= 0) r = sd_bus_message_append(m, "ss", "", titulo);
    if (r >= 0) r = sd_bus_message_open_container(m, 'a', "{sv}");
    if (r >= 0) r = sd_bus_message_append(m, "{sv}", "handle_token", "s", token);
    if (r >= 0) r = sd_bus_message_append(m, "{sv}", "modal", "b", 1);
    /* filters: a(sa(us)) = [(filtro, [(0, patron)])] (0 = patrón glob) */
    if (r >= 0) r = sd_bus_message_open_container(m, 'e', "sv");
    if (r >= 0) r = sd_bus_message_append(m, "s", "filters");
    if (r >= 0) r = sd_bus_message_open_container(m, 'v', "a(sa(us))");
    if (r >= 0) r = sd_bus_message_append(m, "a(sa(us))", 1, filtro, 1, 0, patron);
    if (r >= 0) r = sd_bus_message_close_container(m);
    if (r >= 0) r = sd_bus_message_close_container(m);
    if (r >= 0) r = sd_bus_message_close_container(m);
    if (r >= 0) r = sd_bus_call_async(bus, NULL, m, al_pedir, NULL, 0);
    sd_bus_message_unref(m);
    if (r < 0) {
        espera = sd_bus_slot_unref(espera);
        snprintf(err, cap, "no pude pedir el selector de archivos: %s", strerror(-r));
        return -1;
    }
    avisar = listo;
    sd_bus_flush(bus);
    return 0;
}

int portal_fd(void) { return bus ? sd_bus_get_fd(bus) : -1; }

short portal_eventos(void)
{
    int e = bus ? sd_bus_get_events(bus) : 0;
    return (short)(e < 0 ? POLLIN : e);
}

void portal_procesar(void)
{
    while (bus && sd_bus_process(bus, NULL) > 0) {
    }
}

void portal_cerrar(void)
{
    espera = sd_bus_slot_unref(espera);
    avisar = NULL;
    bus = sd_bus_flush_close_unref(bus);
}
