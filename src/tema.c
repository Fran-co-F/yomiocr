// SPDX-License-Identifier: GPL-3.0-or-later
#define _GNU_SOURCE
#include "tema.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "ajustes.h"

Tema tema;
static char problema[300];

/* La paleta con roles: de acá salen todos los colores. */
typedef struct {
    uint32_t primary, secondary, tertiary, error;
    uint32_t surface, on_surface, surface_variant, on_surface_variant, outline;
    uint32_t container_alto; /* surface_container_high: lo que Material usa para botones sobre surface */
} Paleta;

int tema_color(const char *s, uint32_t *c)
{
    if (!s) return -1;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '#') s++;
    uint32_t v = 0;
    for (int i = 0; i < 6; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (!isxdigit(ch)) return -1;
        uint32_t d = ch <= '9' ? (uint32_t)(ch - '0') : (uint32_t)((ch | 0x20) - 'a' + 10);
        v = (v << 4) | d;
    }
    const char *r = s + 6;
    while (*r == ' ' || *r == '\t' || *r == '\r' || *r == '\n') r++;
    if (*r) return -1;
    *c = (v << 8) | 0xffu;
    return 0;
}

/* Mezcla a con b (t = 0 -> a, t = 1 -> b); el alfa queda opaco. */
static uint32_t mezcla(uint32_t a, uint32_t b, float t)
{
    uint32_t r = 0;
    for (int sh = 8; sh <= 24; sh += 8) {
        float x = (float)((a >> sh) & 0xff), y = (float)((b >> sh) & 0xff);
        r |= (uint32_t)(x + (y - x) * t + 0.5f) << sh;
    }
    return r | 0xffu;
}

static uint32_t alfa(uint32_t c, int pct) { return (c & 0xffffff00u) | (uint32_t)(pct * 255 / 100); }

/* Los colores de siempre de yomiocr (los que estaban fijos en el código). */
static const Tema propio_yomiocr = {
    .fondo = 0x1c1c25f5u, .borde = 0x5b5b78ffu, .borde_fijo = 0x8a8ab8ffu, .separador = 0x3a3a4cffu,
    .titulo = 0xffffffffu, .lectura = 0xa9b8d6ffu, .proceso = 0xd6b56cffu, .glosa = 0xe3e3e8ffu, .nota = 0x9a9aa8ffu,
    .boton = 0x2f3550ffu, .boton_encima = 0x434b72ffu, .boton_ok = 0x2c4a33ffu, .boton_ok_encima = 0x3a6344ffu,
    .boton_mal = 0x5a2c33ffu, .boton_txt = 0xdfe6ffffu, .aviso = 0xe58a8affu, .info = 0x8fd19effu,
    .campo = 0x14141bffu,
};

static void desde_paleta(const Paleta *p)
{
    tema.fondo = p->surface;
    tema.borde = p->outline;
    tema.borde_fijo = p->primary;
    tema.separador = mezcla(p->surface, p->outline, 0.7f);
    tema.titulo = p->on_surface;
    tema.lectura = p->secondary;
    tema.proceso = p->tertiary;
    tema.glosa = mezcla(p->on_surface, p->surface, 0.08f);
    tema.nota = p->on_surface_variant;
    uint32_t base = p->container_alto;
    tema.boton = base;
    tema.boton_encima = mezcla(base, p->primary, 0.30f);
    tema.boton_ok = mezcla(base, p->tertiary, 0.35f);
    tema.boton_ok_encima = mezcla(base, p->tertiary, 0.50f);
    tema.boton_mal = mezcla(base, p->error, 0.35f);
    tema.boton_txt = p->on_surface;
    tema.aviso = p->error;
    tema.info = p->tertiary;
    tema.campo = mezcla(p->surface, 0x000000ffu, 0.25f);
}

/* noctalia 5 escribe este archivo con la plantilla de usuario que instala «make install»
 * (~/.config/noctalia/yomiocr.toml): una línea «rol = #rrggbb» por color. */
static const char *ruta_noctalia(void)
{
    static char r[512];
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && x[0]) snprintf(r, sizeof r, "%s/yomiocr/noctalia.ini", x);
    else snprintf(r, sizeof r, "%s/.config/yomiocr/noctalia.ini", h ? h : ".");
    return r;
}

static int leer_noctalia(Paleta *p)
{
    FILE *f = fopen(ruta_noctalia(), "r");
    if (!f) {
        snprintf(problema, sizeof problema, "no pude leer %s", ruta_noctalia());
        return -1;
    }
    struct { const char *clave; uint32_t *c; int visto; } m[] = {
        {"primary", &p->primary},           {"secondary", &p->secondary},
        {"tertiary", &p->tertiary},         {"error", &p->error},
        {"surface", &p->surface},           {"on_surface", &p->on_surface},
        {"surface_variant", &p->surface_variant}, {"on_surface_variant", &p->on_surface_variant},
        {"outline", &p->outline},           {"surface_container_high", &p->container_alto},
    };
    char linea[256];
    while (fgets(linea, sizeof linea, f)) {
        char *eq = strchr(linea, '=');
        if (linea[0] == '#' || !eq) continue;
        *eq = 0;
        char *k = linea, *fin = eq;
        while (fin > k && (fin[-1] == ' ' || fin[-1] == '\t')) *--fin = 0;
        for (size_t i = 0; i < sizeof m / sizeof m[0]; i++)
            if (!strcmp(k, m[i].clave) && !tema_color(eq + 1, m[i].c)) m[i].visto = 1;
    }
    fclose(f);
    for (size_t i = 0; i < sizeof m / sizeof m[0]; i++)
        if (!m[i].visto) {
            snprintf(problema, sizeof problema, "a %s le falta %s", ruta_noctalia(), m[i].clave);
            return -1;
        }
    return 0;
}

int tema_cargar(void)
{
    static Tema antes;
    static struct timespec visto;
    static Paleta noct;
    static int noct_ok;
    problema[0] = 0;

    if (!strcmp(aj.tema, "sistema")) {
        struct stat st;
        if (stat(ruta_noctalia(), &st)) {
            snprintf(problema, sizeof problema, "noctalia todavía no escribió %s: cambiá el tema o el fondo una vez",
                     ruta_noctalia());
            noct_ok = 0;
        } else if (st.st_mtim.tv_sec != visto.tv_sec || st.st_mtim.tv_nsec != visto.tv_nsec || !noct_ok) {
            noct_ok = leer_noctalia(&noct) == 0;
            visto = st.st_mtim;
        }
    }

    if (!strcmp(aj.tema, "sistema") && noct_ok) {
        desde_paleta(&noct);
    } else if (!strcmp(aj.tema, "propio")) {
        Paleta p;
        uint32_t f = 0x1c1c25ffu, t = 0xe3e3e8ffu, a = 0x8a8ab8ffu;
        tema_color(aj.color_fondo, &f);
        tema_color(aj.color_texto, &t);
        tema_color(aj.color_acento, &a);
        p.surface = f;
        p.on_surface = t;
        p.primary = a;
        p.secondary = mezcla(t, a, 0.55f);
        p.tertiary = mezcla(a, 0x8fd19effu, 0.5f);
        p.error = 0xe58a8affu;
        p.surface_variant = mezcla(f, t, 0.10f);
        p.on_surface_variant = mezcla(t, f, 0.35f);
        p.outline = mezcla(f, t, 0.30f);
        p.container_alto = mezcla(p.surface_variant, p.outline, 0.45f);
        desde_paleta(&p);
    } else {
        tema = propio_yomiocr;
    }
    tema.fondo = alfa(tema.fondo, aj.opacidad);

    int cambio = memcmp(&tema, &antes, sizeof tema) != 0;
    antes = tema;
    return cambio;
}

const char *tema_problema(void) { return problema; }
