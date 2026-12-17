// SPDX-License-Identifier: GPL-3.0-or-later
#include "tray.h"

#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <systemd/sd-bus.h>
#include <unistd.h>

#define WATCHER "org.kde.StatusNotifierWatcher"
#define LADO 64

static sd_bus *bus;
static char nombre[64];
static void (*accion)(int);
static int pausado;
static char ayuda[128] = "Mantené Shift sobre texto japonés";
static uint32_t revision = 1;
static uint8_t icono[2][LADO * LADO * 4]; /* normal y en pausa */

/* ---------- org.kde.StatusNotifierItem ---------- */

static int pixmap(sd_bus_message *m, int cual)
{
    int r = sd_bus_message_open_container(m, 'a', "(iiay)");
    if (r >= 0 && cual >= 0) {
        r = sd_bus_message_open_container(m, 'r', "iiay");
        if (r >= 0) r = sd_bus_message_append(m, "ii", LADO, LADO);
        if (r >= 0) r = sd_bus_message_append_array(m, 'y', icono[cual], sizeof icono[cual]);
        if (r >= 0) r = sd_bus_message_close_container(m);
    }
    if (r >= 0) r = sd_bus_message_close_container(m);
    return r;
}

static int prop_sni(sd_bus *b, const char *path, const char *iface, const char *prop, sd_bus_message *m, void *u,
                    sd_bus_error *e)
{
    (void)b; (void)path; (void)iface; (void)u; (void)e;
    if (!strcmp(prop, "Category")) return sd_bus_message_append(m, "s", "ApplicationStatus");
    if (!strcmp(prop, "Id")) return sd_bus_message_append(m, "s", "yomiocr");
    if (!strcmp(prop, "Title")) return sd_bus_message_append(m, "s", "yomiocr");
    if (!strcmp(prop, "Status")) return sd_bus_message_append(m, "s", "Active");
    if (!strcmp(prop, "WindowId")) return sd_bus_message_append(m, "i", 0);
    if (!strcmp(prop, "ItemIsMenu")) return sd_bus_message_append(m, "b", 0);
    if (!strcmp(prop, "Menu")) return sd_bus_message_append(m, "o", "/MenuBar");
    if (!strcmp(prop, "IconPixmap")) return pixmap(m, pausado);
    if (!strcmp(prop, "OverlayIconPixmap") || !strcmp(prop, "AttentionIconPixmap")) return pixmap(m, -1);
    if (!strcmp(prop, "ToolTip")) {
        int r = sd_bus_message_open_container(m, 'r', "sa(iiay)ss");
        if (r >= 0) r = sd_bus_message_append(m, "s", "");
        if (r >= 0) r = pixmap(m, -1);
        if (r >= 0)
            r = sd_bus_message_append(m, "ss", "yomiocr",
                                      pausado ? "En pausa" : ayuda);
        if (r >= 0) r = sd_bus_message_close_container(m);
        return r;
    }
    return sd_bus_message_append(m, "s", ""); /* IconName, OverlayIconName, AttentionIconName... */
}

static int m_activar(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    accion(TRAY_CONFIG); /* clic izquierdo: configuración */
    return sd_bus_reply_method_return(m, NULL);
}
static int m_pausar(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    accion(TRAY_PAUSA); /* clic del medio */
    return sd_bus_reply_method_return(m, NULL);
}
static int m_nada(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    return sd_bus_reply_method_return(m, NULL);
}

static const sd_bus_vtable vt_sni[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Category", "s", prop_sni, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Id", "s", prop_sni, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Title", "s", prop_sni, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Status", "s", prop_sni, 0, 0),
    SD_BUS_PROPERTY("WindowId", "i", prop_sni, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("IconName", "s", prop_sni, 0, 0),
    SD_BUS_PROPERTY("IconPixmap", "a(iiay)", prop_sni, 0, 0),
    SD_BUS_PROPERTY("OverlayIconName", "s", prop_sni, 0, 0),
    SD_BUS_PROPERTY("OverlayIconPixmap", "a(iiay)", prop_sni, 0, 0),
    SD_BUS_PROPERTY("AttentionIconName", "s", prop_sni, 0, 0),
    SD_BUS_PROPERTY("AttentionIconPixmap", "a(iiay)", prop_sni, 0, 0),
    SD_BUS_PROPERTY("AttentionMovieName", "s", prop_sni, 0, 0),
    SD_BUS_PROPERTY("IconThemePath", "s", prop_sni, 0, 0),
    SD_BUS_PROPERTY("ToolTip", "(sa(iiay)ss)", prop_sni, 0, 0),
    SD_BUS_PROPERTY("ItemIsMenu", "b", prop_sni, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Menu", "o", prop_sni, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_METHOD("Activate", "ii", "", m_activar, 0),
    SD_BUS_METHOD("SecondaryActivate", "ii", "", m_pausar, 0),
    SD_BUS_METHOD("ContextMenu", "ii", "", m_nada, 0),
    SD_BUS_METHOD("Scroll", "is", "", m_nada, 0),
    SD_BUS_METHOD("ProvideXdgActivationToken", "s", "", m_nada, 0),
    SD_BUS_SIGNAL("NewIcon", "", 0),
    SD_BUS_SIGNAL("NewToolTip", "", 0),
    SD_BUS_SIGNAL("NewStatus", "s", 0),
    SD_BUS_SIGNAL("NewTitle", "", 0),
    SD_BUS_VTABLE_END,
};

/* ---------- com.canonical.dbusmenu: la barra pide el árbol y avisa los clics ---------- */

typedef struct {
    int id;
    const char *etiqueta; /* NULL = separador */
} Item;

static char actualizacion[96]; /* el ítem de actualizar ("" = no está) */

static Item items(int i)
{
    if (actualizacion[0] && i == 0) return (Item){TRAY_ACTUALIZAR, actualizacion};
    if (actualizacion[0]) i--;
    switch (i) {
    case 0: return (Item){TRAY_CONFIG, "Configuración…"};
    case 1: return (Item){TRAY_PAUSA, pausado ? "Reanudar" : "Pausar"};
    case 2: return (Item){3, NULL};
    default: return (Item){TRAY_SALIR, "Salir"};
    }
}
#define NITEMS (actualizacion[0] ? 5 : 4)

static int prop_sv(sd_bus_message *m, const char *k, const char *tipo, ...)
{
    va_list ap;
    va_start(ap, tipo);
    int r = sd_bus_message_open_container(m, 'e', "sv");
    if (r >= 0) r = sd_bus_message_append(m, "s", k);
    if (r >= 0) r = sd_bus_message_open_container(m, 'v', tipo);
    if (r >= 0) r = sd_bus_message_appendv(m, tipo, ap);
    if (r >= 0) r = sd_bus_message_close_container(m);
    if (r >= 0) r = sd_bus_message_close_container(m);
    va_end(ap);
    return r;
}

static int props_item(sd_bus_message *m, int id)
{
    int r = sd_bus_message_open_container(m, 'a', "{sv}");
    if (id == 0) {
        if (r >= 0) r = prop_sv(m, "children-display", "s", "submenu");
    } else {
        for (int i = 0; i < NITEMS; i++) {
            Item it = items(i);
            if (it.id != id) continue;
            if (!it.etiqueta) {
                if (r >= 0) r = prop_sv(m, "type", "s", "separator");
            } else {
                if (r >= 0) r = prop_sv(m, "label", "s", it.etiqueta);
                if (r >= 0) r = prop_sv(m, "enabled", "b", 1);
            }
        }
    }
    if (r >= 0) r = sd_bus_message_close_container(m);
    return r;
}

/* (ia{sv}av): id, propiedades e hijos (cada hijo, otra vez lo mismo dentro de una variante) */
static int nodo(sd_bus_message *m, int id, int con_hijos)
{
    int r = sd_bus_message_open_container(m, 'r', "ia{sv}av");
    if (r >= 0) r = sd_bus_message_append(m, "i", id);
    if (r >= 0) r = props_item(m, id);
    if (r >= 0) r = sd_bus_message_open_container(m, 'a', "v");
    for (int i = 0; con_hijos && i < NITEMS && r >= 0; i++) {
        r = sd_bus_message_open_container(m, 'v', "(ia{sv}av)");
        if (r >= 0) r = nodo(m, items(i).id, 0);
        if (r >= 0) r = sd_bus_message_close_container(m);
    }
    if (r >= 0) r = sd_bus_message_close_container(m);
    if (r >= 0) r = sd_bus_message_close_container(m);
    return r;
}

static int m_layout(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    int32_t padre, prof;
    int r = sd_bus_message_read(m, "ii", &padre, &prof);
    if (r < 0) return r;
    sd_bus_message *rep = NULL;
    r = sd_bus_message_new_method_return(m, &rep);
    if (r >= 0) r = sd_bus_message_append(rep, "u", revision);
    if (r >= 0) r = nodo(rep, padre, padre == 0);
    if (r >= 0) r = sd_bus_send(NULL, rep, NULL);
    sd_bus_message_unref(rep);
    return r;
}

static int m_grupo(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    int32_t *ids;
    size_t tam;
    int r = sd_bus_message_read_array(m, 'i', (const void **)&ids, &tam);
    if (r < 0) return r;
    sd_bus_message *rep = NULL;
    r = sd_bus_message_new_method_return(m, &rep);
    if (r >= 0) r = sd_bus_message_open_container(rep, 'a', "(ia{sv})");
    for (size_t i = 0; i < tam / sizeof *ids && r >= 0; i++) {
        r = sd_bus_message_open_container(rep, 'r', "ia{sv}");
        if (r >= 0) r = sd_bus_message_append(rep, "i", ids[i]);
        if (r >= 0) r = props_item(rep, ids[i]);
        if (r >= 0) r = sd_bus_message_close_container(rep);
    }
    if (r >= 0) r = sd_bus_message_close_container(rep);
    if (r >= 0) r = sd_bus_send(NULL, rep, NULL);
    sd_bus_message_unref(rep);
    return r;
}

static int m_prop(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    int32_t id;
    const char *nombre_p;
    int r = sd_bus_message_read(m, "is", &id, &nombre_p);
    if (r < 0) return r;
    for (int i = 0; i < NITEMS; i++) {
        Item it = items(i);
        if (it.id != id) continue;
        if (!it.etiqueta && !strcmp(nombre_p, "type"))
            return sd_bus_reply_method_return(m, "v", "s", "separator");
        if (it.etiqueta && !strcmp(nombre_p, "label"))
            return sd_bus_reply_method_return(m, "v", "s", it.etiqueta);
        if (it.etiqueta && !strcmp(nombre_p, "enabled"))
            return sd_bus_reply_method_return(m, "v", "b", 1);
    }
    return sd_bus_reply_method_return(m, "v", "s", "");
}

static int m_evento(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    int32_t id;
    const char *ev;
    int r = sd_bus_message_read(m, "is", &id, &ev);
    if (r < 0) return r;
    r = sd_bus_reply_method_return(m, NULL); /* contestar primero: la acción puede tardar */
    if (!strcmp(ev, "clicked")) accion(id);
    return r;
}

static int m_evento_grupo(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    int r = sd_bus_message_enter_container(m, 'a', "(isvu)");
    int ids[8], n = 0;
    while (r > 0 && (r = sd_bus_message_enter_container(m, 'r', "isvu")) > 0) {
        int32_t id;
        const char *ev;
        if ((r = sd_bus_message_read(m, "is", &id, &ev)) < 0) break;
        if (!strcmp(ev, "clicked") && n < 8) ids[n++] = id;
        sd_bus_message_skip(m, "vu");
        sd_bus_message_exit_container(m);
    }
    r = sd_bus_reply_method_return(m, "ai", 0);
    for (int i = 0; i < n; i++) accion(ids[i]);
    return r;
}

static int m_antes(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    return sd_bus_reply_method_return(m, "b", 0);
}
static int m_antes_grupo(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    return sd_bus_reply_method_return(m, "aiai", 0, 0);
}

static int prop_menu(sd_bus *b, const char *path, const char *iface, const char *prop, sd_bus_message *m, void *u,
                     sd_bus_error *e)
{
    (void)b; (void)path; (void)iface; (void)u; (void)e;
    if (!strcmp(prop, "Version")) return sd_bus_message_append(m, "u", 3);
    if (!strcmp(prop, "IconThemePath")) return sd_bus_message_append(m, "as", 0);
    if (!strcmp(prop, "TextDirection")) return sd_bus_message_append(m, "s", "ltr");
    return sd_bus_message_append(m, "s", "normal"); /* Status */
}

static const sd_bus_vtable vt_menu[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Version", "u", prop_menu, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("TextDirection", "s", prop_menu, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Status", "s", prop_menu, 0, 0),
    SD_BUS_PROPERTY("IconThemePath", "as", prop_menu, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_METHOD("GetLayout", "iias", "u(ia{sv}av)", m_layout, 0),
    SD_BUS_METHOD("GetGroupProperties", "aias", "a(ia{sv})", m_grupo, 0),
    SD_BUS_METHOD("GetProperty", "is", "v", m_prop, 0),
    SD_BUS_METHOD("Event", "isvu", "", m_evento, 0),
    SD_BUS_METHOD("EventGroup", "a(isvu)", "ai", m_evento_grupo, 0),
    SD_BUS_METHOD("AboutToShow", "i", "b", m_antes, 0),
    SD_BUS_METHOD("AboutToShowGroup", "ai", "aiai", m_antes_grupo, 0),
    SD_BUS_SIGNAL("ItemsPropertiesUpdated", "a(ia{sv})a(ias)", 0),
    SD_BUS_SIGNAL("LayoutUpdated", "ui", 0),
    SD_BUS_SIGNAL("ItemActivationRequested", "iu", 0),
    SD_BUS_VTABLE_END,
};

/* ---------- registro (y re-registro si la barra se reinicia) ---------- */

static void registrar(void)
{
    sd_bus_call_method_async(bus, NULL, WATCHER, "/StatusNotifierWatcher", WATCHER, "RegisterStatusNotifierItem", NULL,
                             NULL, "s", nombre);
}

static int cambio_dueno(sd_bus_message *m, void *u, sd_bus_error *e)
{
    (void)u; (void)e;
    const char *n, *viejo, *nuevo;
    if (sd_bus_message_read(m, "sss", &n, &viejo, &nuevo) >= 0 && !strcmp(n, WATCHER) && nuevo[0]) registrar();
    return 0;
}

int tray_iniciar(struct Fuente *f, void (*fn)(int))
{
    accion = fn;
    fuente_icono(f, 0x8AAD /* 読 */, LADO, 0x3b4a8cffu, icono[0]);
    fuente_icono(f, 0x8AAD, LADO, 0x55555fffu, icono[1]);
    if (sd_bus_open_user(&bus) < 0) {
        fprintf(stderr, "bandeja: no hay bus de sesión D-Bus\n");
        return -1;
    }
    snprintf(nombre, sizeof nombre, "org.kde.StatusNotifierItem-%d-1", (int)getpid());
    if (sd_bus_add_object_vtable(bus, NULL, "/StatusNotifierItem", "org.kde.StatusNotifierItem", vt_sni, NULL) < 0 ||
        sd_bus_add_object_vtable(bus, NULL, "/MenuBar", "com.canonical.dbusmenu", vt_menu, NULL) < 0 ||
        sd_bus_request_name(bus, nombre, 0) < 0) {
        fprintf(stderr, "bandeja: no pude publicar el ícono en D-Bus\n");
        sd_bus_flush_close_unref(bus);
        bus = NULL;
        return -1;
    }
    sd_bus_match_signal(bus, NULL, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                        "NameOwnerChanged", cambio_dueno, NULL);
    registrar();
    tray_procesar();
    return 0;
}

int tray_fd(void) { return bus ? sd_bus_get_fd(bus) : -1; }
short tray_eventos(void) { return bus ? (short)sd_bus_get_events(bus) : 0; }

void tray_procesar(void)
{
    if (!bus) return;
    while (sd_bus_process(bus, NULL) > 0) {
    }
}

void tray_pausado(int si)
{
    pausado = si;
    if (!bus) return;
    revision++;
    sd_bus_emit_signal(bus, "/MenuBar", "com.canonical.dbusmenu", "LayoutUpdated", "ui", revision, 0);
    sd_bus_emit_signal(bus, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "NewIcon", NULL);
    sd_bus_emit_signal(bus, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "NewToolTip", NULL);
    tray_procesar();
}

void tray_ayuda(const char *texto)
{
    if (!strcmp(texto, ayuda)) return;
    snprintf(ayuda, sizeof ayuda, "%s", texto);
    if (!bus) return;
    sd_bus_emit_signal(bus, "/StatusNotifierItem", "org.kde.StatusNotifierItem", "NewToolTip", NULL);
    tray_procesar();
}

static void menu_cambio(void)
{
    if (!bus) return;
    revision++;
    sd_bus_emit_signal(bus, "/MenuBar", "com.canonical.dbusmenu", "LayoutUpdated", "ui", revision, 0);
    tray_procesar();
}

void tray_actualizacion(const char *etiqueta)
{
    snprintf(actualizacion, sizeof actualizacion, "%s", etiqueta ? etiqueta : "");
    menu_cambio();
}

/* La bandeja SNI no tiene globos: notify-send (libnotify), si está. */
void tray_aviso(const char *titulo, const char *texto)
{
    const char *argv[] = {"notify-send", "-a", "yomiocr", "-i", "yomiocr", "--", titulo, texto, NULL};
    plat_lanzar(argv);
}

void tray_cerrar(void)
{
    if (!bus) return;
    sd_bus_flush_close_unref(bus);
    bus = NULL;
}
