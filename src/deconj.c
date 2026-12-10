// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Puerto a C de meikipop/dictionary/deconjugator.py (https://github.com/rtr46/meikipop, GPL-3.0):
 * búsqueda en anchura aplicando reglas de sufijo hasta 10 pasos. Mismas reglas
 * (data/deconjugator.json, copiado de meikipop), mismo resultado.
 */
#include "deconj.h"

#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { R_STD, R_REWRITE, R_ONLYFINAL, R_NEVERFINAL, R_CONTEXT };

typedef struct {
    char **v;
    int n;
    int lista; /* venía como array en el JSON */
} Campo;

typedef struct {
    int tipo;
    Campo dec_end, con_end, dec_tag, con_tag;
    char *detalle;
} Regla;

struct Deconj {
    Regla *r;
    int n;
};

static Campo campo(json_object *o, const char *k)
{
    Campo c = {0};
    json_object *v;
    if (!json_object_object_get_ex(o, k, &v) || json_object_is_type(v, json_type_null))
        return c;
    if (json_object_is_type(v, json_type_array)) {
        c.lista = 1;
        c.n = (int)json_object_array_length(v);
        c.v = calloc((size_t)c.n, sizeof *c.v);
        for (int i = 0; i < c.n; i++)
            c.v[i] = strdup(json_object_get_string(json_object_array_get_idx(v, (size_t)i)));
    } else {
        c.n = 1;
        c.v = malloc(sizeof *c.v);
        c.v[0] = strdup(json_object_get_string(v));
    }
    return c;
}

Deconj *deconj_cargar(const char *ruta)
{
    json_object *raiz = json_object_from_file(ruta);
    if (!raiz || !json_object_is_type(raiz, json_type_array)) {
        fprintf(stderr, "%s: no se pudo leer el JSON de reglas\n", ruta);
        return NULL;
    }
    Deconj *dc = calloc(1, sizeof *dc);
    size_t n = json_object_array_length(raiz);
    dc->r = calloc(n, sizeof *dc->r);
    for (size_t i = 0; i < n; i++) {
        json_object *o = json_object_array_get_idx(raiz, i), *t;
        if (!json_object_is_type(o, json_type_object) || !json_object_object_get_ex(o, "type", &t))
            continue; /* comentarios sueltos del archivo */
        const char *ts = json_object_get_string(t);
        Regla *r = &dc->r[dc->n];
        if (!strcmp(ts, "stdrule")) r->tipo = R_STD;
        else if (!strcmp(ts, "rewriterule")) r->tipo = R_REWRITE;
        else if (!strcmp(ts, "onlyfinalrule")) r->tipo = R_ONLYFINAL;
        else if (!strcmp(ts, "neverfinalrule")) r->tipo = R_NEVERFINAL;
        else if (!strcmp(ts, "contextrule")) r->tipo = R_CONTEXT;
        else continue; /* "substitution" no se usa */
        r->dec_end = campo(o, "dec_end");
        r->con_end = campo(o, "con_end");
        r->dec_tag = campo(o, "dec_tag");
        r->con_tag = campo(o, "con_tag");
        if (!r->dec_end.n || !r->con_end.n)
            continue;
        json_object *d;
        r->detalle = strdup(json_object_object_get_ex(o, "detail", &d) ? json_object_get_string(d) : "");
        dc->n++;
    }
    json_object_put(raiz);
    return dc;
}

static void liberar_campo(Campo *c)
{
    for (int i = 0; i < c->n; i++) free(c->v[i]);
    free(c->v);
    c->v = NULL;
    c->n = 0;
}

void deconj_liberar(Deconj *dc)
{
    if (!dc) return;
    for (int i = 0; i < dc->n; i++) {
        liberar_campo(&dc->r[i].dec_end);
        liberar_campo(&dc->r[i].con_end);
        liberar_campo(&dc->r[i].dec_tag);
        liberar_campo(&dc->r[i].con_tag);
        free(dc->r[i].detalle);
    }
    free(dc->r);
    free(dc);
}

static const char *idx(const Campo *c, int i) { return c->n ? c->v[i % c->n] : NULL; }

static int termina_en(const char *s, const char *suf, size_t *ls)
{
    size_t a = strlen(s), b = strlen(suf);
    *ls = a;
    return b <= a && !memcmp(s + a - b, suf, b);
}

static int igual(const Forma *a, const Forma *b)
{
    if (a->ntags != b->ntags || strcmp(a->texto, b->texto) || strcmp(a->proceso, b->proceso))
        return 0;
    for (int i = 0; i < a->ntags; i++)
        if (strcmp(a->tags[i], b->tags[i]))
            return 0;
    return 1;
}

static int contiene(const Forma *v, int n, const Forma *f)
{
    for (int i = 0; i < n; i++)
        if (igual(&v[i], f))
            return 1;
    return 0;
}

int deconjugar(const Deconj *dc, const char *texto, Forma *out, int max)
{
    if (max < 1)
        return 0;
    /* out[0..hechas) ya procesadas; [hechas..n) la frontera actual ("novel"). */
    int n = 0;
    memset(&out[0], 0, sizeof out[0]);
    snprintf(out[0].texto, DC_TEXTO, "%s", texto);
    n = 1;
    int ini = 0;
    for (int iter = 0; iter < 10 && ini < n; iter++) {
        int fin = n;
        for (int k = ini; k < fin; k++) {
            for (int ri = 0; ri < dc->n; ri++) {
                const Regla *r = &dc->r[ri];
                const Forma *f = &out[k];
                if (r->tipo == R_ONLYFINAL && f->ntags) continue;
                if (r->tipo == R_NEVERFINAL && !f->ntags) continue;
                /* Largo de la iteración: el primer campo que sea lista (orden de Python). */
                int largo = 1;
                const Campo *orden[4] = {&r->dec_end, &r->con_end, &r->dec_tag, &r->con_tag};
                for (int j = 0; j < 4; j++)
                    if (orden[j]->lista) { largo = orden[j]->n; break; }
                for (int i = 0; i < largo; i++) {
                    const char *ce = idx(&r->con_end, i), *de = idx(&r->dec_end, i);
                    const char *ct = idx(&r->con_tag, i), *dt = idx(&r->dec_tag, i);
                    size_t lt;
                    if (!termina_en(f->texto, ce, &lt)) continue;
                    int tag_ok = f->ntags ? (ct && !strcmp(f->tags[f->ntags - 1], ct))
                                          : (r->tipo != R_NEVERFINAL);
                    if (!tag_ok) continue;
                    if (r->tipo == R_REWRITE && strcmp(f->texto, ce)) continue;
                    size_t lce = strlen(ce), lde = strlen(de);
                    if (lt - lce + lde >= DC_TEXTO) continue;
                    Forma g = *f;
                    memcpy(g.texto + lt - lce, de, lde + 1);
                    if (r->detalle[0]) {
                        size_t lp = strlen(g.proceso);
                        snprintf(g.proceso + lp, sizeof g.proceso - lp, "%s%s", lp ? " ‹ " : "", r->detalle);
                    }
                    if (f->ntags) g.ntags--;
                    if (dt && g.ntags < DC_MAX_TAGS)
                        snprintf(g.tags[g.ntags++], sizeof g.tags[0], "%s", dt);
                    if (n < max && !contiene(out, n, &g))
                        out[n++] = g;
                }
            }
        }
        ini = fin;
    }
    return n;
}
