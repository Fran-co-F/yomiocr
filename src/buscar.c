// SPDX-License-Identifier: GPL-3.0-or-later
#include "buscar.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "utf8.h"

#define MAX_CHARS 16
#define MAX_FORMAS 1024

/* ¿La entrada acepta la clase gramatical que pide la deconjugación?
 * Jitendex trae "v5" en las reglas y "v5k" en los códigos: se aceptan ambas formas. */
static int regla_ok(const char *reglas, const char *tag)
{
    const char *p = reglas;
    size_t lt = strlen(tag);
    while (*p) {
        while (*p == ' ') p++;
        const char *q = p;
        while (*q && *q != ' ') q++;
        size_t l = (size_t)(q - p);
        if (l) {
            if (l == lt && !memcmp(p, tag, l)) return 1;
            /* familia: "v5" cubre v5k, v5u-s...; "vs" cubre vs-i, vs-s; "v1" cubre v1-s */
            if (l == 2 && lt > 2 && !memcmp(p, tag, 2) && (!memcmp(p, "v5", 2) || !memcmp(p, "vs", 2) ||
                                                          !memcmp(p, "v1", 2)))
                return 1;
        }
        p = q;
    }
    return 0;
}

static int cmp(const void *a, const void *b)
{
    const Resultado *x = a, *y = b;
    if (x->largo != y->largo) return y->largo - x->largo;
    int px = x->proceso[0] != 0, py = y->proceso[0] != 0;
    if (px != py) return px - py;
    if (x->dic != y->dic) return x->dic - y->dic;
    return (y->puntaje > x->puntaje) - (y->puntaje < x->puntaje);
}

#define MAX_CAND 512

int buscar(const Dic *ds, int nd, const Deconj *dc, const char *texto, Resultado *res, int max)
{
    static Forma formas[MAX_FORMAS];
    /* Primero todos los candidatos de todos los diccionarios y recién después se ordena y recorta:
     * si se cortara en max sobre la marcha, un diccionario con muchas acepciones (かける, こと...)
     * llenaría todo y los siguientes ni se consultarían. */
    static Resultado out[MAX_CAND];
    const int tope = MAX_CAND;
    int fin[MAX_CHARS + 1], nch = 0, b = 0;
    /* Cortes en límites de carácter; se corta en saltos de línea y signos que no forman palabra. */
    while (texto[b] && nch < MAX_CHARS) {
        int n;
        uint32_t c = utf8_dec(texto + b, &n);
        if (c == '\n' || c == 0x3002 || c == 0x3001 || c == 0x300C || c == 0x300D || c == 0xFF01 || c == 0xFF1F)
            break;
        b += n;
        fin[++nch] = b;
    }
    int total = 0;
    char sub[DC_TEXTO], hira[DC_TEXTO * 2];
    for (int k = nch; k >= 1 && total < tope; k--) {
        if (fin[k] >= DC_TEXTO) continue;
        memcpy(sub, texto, (size_t)fin[k]);
        sub[fin[k]] = 0;
        int nf = deconjugar(dc, sub, formas, MAX_FORMAS);
        for (int i = 0; i < nf && total < tope; i++) {
            const Forma *f = &formas[i];
            for (int var = 0; var < 2 && total < tope; var++) {
                const char *clave = f->texto;
                if (var == 1) {
                    if (!kata_a_hira(f->texto, hira, sizeof hira)) break;
                    clave = hira;
                }
                for (int di = 0; di < nd && total < tope; di++) {
                    const Dic *d = &ds[di];
                    const uint32_t *refs;
                    uint32_t nr = dic_buscar(d, clave, &refs);
                    for (uint32_t j = 0; j < nr && total < tope; j++) {
                        Entrada e = dic_entrada(d, refs[j]);
                        if (f->ntags && !regla_ok(e.reglas, f->tags[f->ntags - 1]))
                            continue;
                        int ya = 0;
                        for (int t = 0; t < total; t++)
                            if (out[t].entrada == refs[j] && out[t].dic == di) { ya = 1; break; }
                        if (ya) continue;
                        Resultado *r = &out[total++];
                        r->entrada = refs[j];
                        r->dic = di;
                        r->largo = fin[k];
                        r->puntaje = e.puntaje;
                        snprintf(r->proceso, sizeof r->proceso, "%s", f->proceso);
                    }
                }
            }
        }
    }
    qsort(out, (size_t)total, sizeof *out, cmp);
    if (total > max) total = max;
    memcpy(res, out, sizeof *out * (size_t)(total > 0 ? total : 0));
    return total;
}
