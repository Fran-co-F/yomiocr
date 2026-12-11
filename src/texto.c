// SPDX-License-Identifier: GPL-3.0-or-later
#include "texto.h"

#include <GLES2/gl2.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <harfbuzz/hb.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "plat.h"
#include "utf8.h"

/* ---------- fuente ---------- */

#define MAX_TAMANOS 16

struct Fuente {
    FT_Library ft;
    FT_Face cara;
    int px_actual;
    hb_face_t *hb_cara;
    struct { int px; hb_font_t *f; } hb[MAX_TAMANOS];
    int nhb;
};

Fuente *fuente_abrir(const char *patron)
{
    char archivo[1024];
    int indice = 0;
    if (plat_fuente(patron, archivo, sizeof archivo, &indice)) {
        fprintf(stderr, "no encuentro una fuente para '%s'\n", patron);
        return NULL;
    }
    fprintf(stderr, "fuente: %s (índice %d)\n", archivo, indice);

    Fuente *f = calloc(1, sizeof *f);
    if (!f || FT_Init_FreeType(&f->ft) || FT_New_Face(f->ft, (const char *)archivo, indice, &f->cara)) {
        fprintf(stderr, "freetype: no pude abrir %s\n", archivo);
        if (f && f->ft) FT_Done_FreeType(f->ft);
        free(f);
        return NULL;
    }
    hb_blob_t *blob = hb_blob_create_from_file(archivo);
    f->hb_cara = hb_face_create(blob, (unsigned)indice);
    hb_blob_destroy(blob);
    return f;
}

static hb_font_t *hb_fuente(Fuente *f, int px)
{
    for (int i = 0; i < f->nhb; i++)
        if (f->hb[i].px == px)
            return f->hb[i].f;
    hb_font_t *hf = hb_font_create(f->hb_cara);
    hb_font_set_scale(hf, px * 64, px * 64);
    if (f->nhb == MAX_TAMANOS) { /* tabla llena: reemplazo el más viejo */
        hb_font_destroy(f->hb[0].f);
        memmove(f->hb, f->hb + 1, sizeof f->hb[0] * (MAX_TAMANOS - 1));
        f->nhb--;
    }
    f->hb[f->nhb].px = px;
    f->hb[f->nhb].f = hf;
    f->nhb++;
    return hf;
}

void fuente_icono(Fuente *f, uint32_t cp, int lado, uint32_t fondo, uint8_t *argb)
{
    float r = (float)lado * 0.22f, h = (float)lado / 2;
    uint8_t fr = (uint8_t)(fondo >> 24), fg = (uint8_t)(fondo >> 16), fb = (uint8_t)(fondo >> 8);
    for (int y = 0; y < lado; y++) /* fondo: rectángulo redondeado con borde suave */
        for (int x = 0; x < lado; x++) {
            float qx = fabsf((float)x + 0.5f - h) - h + r, qy = fabsf((float)y + 0.5f - h) - h + r;
            float d = sqrtf(fmaxf(qx, 0) * fmaxf(qx, 0) + fmaxf(qy, 0) * fmaxf(qy, 0)) + fminf(fmaxf(qx, qy), 0) - r;
            float a = fminf(fmaxf(0.5f - d, 0), 1);
            uint8_t *p = argb + 4 * ((size_t)y * (size_t)lado + (size_t)x);
            p[0] = (uint8_t)(a * 255);
            p[1] = fr;
            p[2] = fg;
            p[3] = fb;
        }
    hb_codepoint_t gid;
    int px = (int)((float)lado * 0.70f);
    if (!hb_font_get_nominal_glyph(hb_fuente(f, px), cp, &gid)) return;
    FT_Set_Pixel_Sizes(f->cara, 0, (FT_UInt)px);
    f->px_actual = px;
    if (FT_Load_Glyph(f->cara, gid, FT_LOAD_DEFAULT) || FT_Render_Glyph(f->cara->glyph, FT_RENDER_MODE_NORMAL)) return;
    FT_Bitmap *bm = &f->cara->glyph->bitmap;
    int ox = (lado - (int)bm->width) / 2, oy = (lado - (int)bm->rows) / 2;
    for (int y = 0; y < (int)bm->rows; y++)
        for (int x = 0; x < (int)bm->width; x++) {
            int X = ox + x, Y = oy + y;
            if (X < 0 || Y < 0 || X >= lado || Y >= lado) continue;
            float a = bm->buffer[y * bm->pitch + x] / 255.f;
            uint8_t *p = argb + 4 * ((size_t)Y * (size_t)lado + (size_t)X);
            for (int c = 1; c < 4; c++) p[c] = (uint8_t)(255 * a + p[c] * (1 - a)); /* glifo blanco encima */
        }
}

float alto_linea(int px) { return (float)px * 1.45f; }

/* ¿Se puede cortar la línea justo antes del carácter c? (kinsoku muy simplificado) */
static int corte_antes(uint32_t c)
{
    static const uint32_t no[] = {0x3001, 0x3002, 0xFF0C, 0xFF0E, 0x300D, 0x300F, 0xFF09, 0x3011, 0xFF01, 0xFF1F,
                                  0x30FC, 0x2026, 0x2025, 0x3063, 0x30C3, 0x3083, 0x3085, 0x3087, 0x30E3, 0x30E5,
                                  0x30E7, 0x3041, 0x3043, 0x3045, 0x3047, 0x3049, 0x309D, 0x309E, 0x3005};
    for (size_t i = 0; i < sizeof no / sizeof no[0]; i++)
        if (c == no[i]) return 0;
    return c >= 0x2E80;
}

static void agregar(Glifos *gs, Glifo g)
{
    if (gs->n == gs->cap) {
        gs->cap = gs->cap ? gs->cap * 2 : 256;
        gs->g = realloc(gs->g, sizeof *gs->g * (size_t)gs->cap);
    }
    gs->g[gs->n++] = g;
}

float componer(Fuente *f, Glifos *gs, const char *s, int len, int px, uint32_t color, float x, float y_arriba,
               float max_ancho, int cluster_base, float *ancho_out)
{
    return componer_obj(f, gs, s, len, px, color, x, y_arriba, max_ancho, cluster_base, ancho_out, NULL, 0);
}

float componer_obj(Fuente *f, Glifos *gs, const char *s, int len, int px, uint32_t color, float x, float y_arriba,
                   float max_ancho, int cluster_base, float *ancho_out, const float *obj_ancho, int nobj)
{
    hb_buffer_t *b = hb_buffer_create();
    hb_buffer_add_utf8(b, s, len, 0, len);
    hb_buffer_guess_segment_properties(b);
    hb_shape(hb_fuente(f, px), b, NULL, 0);
    unsigned n;
    hb_glyph_info_t *info = hb_buffer_get_glyph_infos(b, &n);
    hb_glyph_position_t *pos = hb_buffer_get_glyph_positions(b, &n);
    /* avance de cada glifo; los U+FFFC (objetos: imágenes en la línea) ocupan lo que pidió el llamador */
    float *avance = malloc(sizeof *avance * (n ? n : 1));
    int *objeto = malloc(sizeof *objeto * (n ? n : 1));
    if (!avance || !objeto) {
        free(avance);
        free(objeto);
        hb_buffer_destroy(b);
        if (ancho_out) *ancho_out = 0;
        return 0;
    }
    for (unsigned i = 0, k = 0; i < n; i++) {
        int nb;
        objeto[i] = -1;
        avance[i] = (float)pos[i].x_advance / 64.f;
        if (utf8_dec(s + info[i].cluster, &nb) == 0xFFFC && (int)k < nobj) {
            objeto[i] = (int)k;
            avance[i] = obj_ancho[k++];
        }
    }

    float lh = alto_linea(px), base = y_arriba + (float)px * 1.12f, ancho_max = 0;
    int lineas = n ? 1 : 0;
    unsigned ini = 0;
    while (ini < n) {
        /* Avanza hasta llenar la línea, recordando el último punto de corte válido. */
        float pen = 0;
        unsigned fin = ini, corte = 0;
        for (; fin < n; fin++) {
            int nb;
            uint32_t c = utf8_dec(s + info[fin].cluster, &nb);
            if (fin > ini && (c == ' ' || corte_antes(c)))
                corte = fin;
            float adv = avance[fin];
            if (max_ancho > 0 && fin > ini && pen + adv > max_ancho) {
                if (corte > ini) fin = corte;
                break;
            }
            pen += adv;
        }
        /* Emite los glifos [ini, fin) en esta línea. */
        float px_x = 0;
        for (unsigned i = ini; i < fin; i++) {
            Glifo g = {info[i].codepoint, x + px_x + (float)pos[i].x_offset / 64.f,
                       base - (float)pos[i].y_offset / 64.f, avance[i], px, color,
                       cluster_base + (int)info[i].cluster};
            if (objeto[i] >= 0) { /* lugar para el objeto: el llamador lo dibuja en (x, base) */
                g.gid = GLIFO_OBJETO | (uint32_t)objeto[i];
                g.x = x + px_x;
                g.y = base;
            }
            agregar(gs, g);
            px_x += g.avance;
        }
        if (px_x > ancho_max) ancho_max = px_x;
        ini = fin;
        while (ini < n && s[info[ini].cluster] == ' ') ini++; /* sin espacios al principio de línea */
        if (ini < n) {
            base += lh;
            lineas++;
        }
    }
    hb_buffer_destroy(b);
    free(avance);
    free(objeto);
    if (ancho_out) *ancho_out = ancho_max;
    return (float)lineas * lh;
}

/* ---------- atlas de glifos ---------- */

#define ATLAS 2048
#define SLOTS 16384

typedef struct {
    uint32_t clave; /* 0 = libre */
    float u0, v0, u1, v1;
    int w, h, izq, arr;
} Celda;

static GLuint tex_atlas;
static Celda celdas[SLOTS];
static int estante_x, estante_y, estante_h;

static void vaciar_texto(void);

/* Antes de reusar el atlas hay que dibujar lo encolado: esos vértices apuntan a celdas viejas. */
static void atlas_vaciar(void)
{
    vaciar_texto();
    memset(celdas, 0, sizeof celdas);
    estante_x = estante_y = estante_h = 0;
}

static const Celda *glifo(Fuente *f, uint32_t gid, int px)
{
    uint32_t clave = (gid << 8 | (uint32_t)(px & 0xFF)) + 1;
    uint32_t h = (clave * 2654435761u) % SLOTS;
    for (int intento = 0; intento < SLOTS; intento++, h = (h + 1) % SLOTS) {
        if (celdas[h].clave == clave) return &celdas[h];
        if (!celdas[h].clave) break;
    }
    if (celdas[h].clave) { /* tabla llena */
        atlas_vaciar();
        h = (clave * 2654435761u) % SLOTS;
    }
    if (f->px_actual != px) {
        FT_Set_Pixel_Sizes(f->cara, 0, (FT_UInt)px);
        f->px_actual = px;
    }
    Celda *c = &celdas[h];
    c->clave = clave;
    if (FT_Load_Glyph(f->cara, gid, FT_LOAD_DEFAULT) || FT_Render_Glyph(f->cara->glyph, FT_RENDER_MODE_NORMAL)) {
        c->w = c->h = 0;
        return c;
    }
    FT_Bitmap *bm = &f->cara->glyph->bitmap;
    int gw = (int)bm->width, gh = (int)bm->rows;
    int gizq = f->cara->glyph->bitmap_left, garr = f->cara->glyph->bitmap_top;
    if (!gw || !gh) {
        c->w = c->h = 0;
        return c;
    }
    if (estante_x + gw + 1 > ATLAS) {
        estante_x = 0;
        estante_y += estante_h + 1;
        estante_h = 0;
    }
    if (estante_y + gh + 1 > ATLAS) { /* atlas lleno: se descarta todo y se vuelve a llenar */
        atlas_vaciar();
        h = (clave * 2654435761u) % SLOTS;
        c = &celdas[h];
        c->clave = clave;
    }
    c->w = gw;
    c->h = gh;
    c->izq = gizq;
    c->arr = garr;
    glBindTexture(GL_TEXTURE_2D, tex_atlas);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (bm->pitch == (int)bm->width) {
        glTexSubImage2D(GL_TEXTURE_2D, 0, estante_x, estante_y, c->w, c->h, GL_ALPHA, GL_UNSIGNED_BYTE, bm->buffer);
    } else {
        for (int r = 0; r < c->h; r++)
            glTexSubImage2D(GL_TEXTURE_2D, 0, estante_x, estante_y + r, c->w, 1, GL_ALPHA, GL_UNSIGNED_BYTE,
                            bm->buffer + r * bm->pitch);
    }
    c->u0 = (float)estante_x / ATLAS;
    c->v0 = (float)estante_y / ATLAS;
    c->u1 = (float)(estante_x + c->w) / ATLAS;
    c->v1 = (float)(estante_y + c->h) / ATLAS;
    estante_x += c->w + 1;
    if (c->h > estante_h) estante_h = c->h;
    return c;
}

/* ---------- shaders y lotes ---------- */

static const char *vs_texto =
    "attribute vec2 p; attribute vec2 uv; attribute vec4 c; uniform vec2 pant;"
    "varying vec2 v_uv; varying vec4 v_c;"
    "void main(){ v_uv=uv; v_c=c; gl_Position=vec4(p.x/pant.x*2.0-1.0, 1.0-p.y/pant.y*2.0, 0.0, 1.0); }";
static const char *fs_texto =
    "precision mediump float; uniform sampler2D t; varying vec2 v_uv; varying vec4 v_c;"
    "void main(){ gl_FragColor = v_c * texture2D(t, v_uv).a; }";
/* Rectángulo redondeado por distancia con signo: un quad por rectángulo, borde suave. */
/* imágenes RGBA sin premultiplicar (PNG/JPEG): se premultiplican acá, como espera Wayland */
static const char *fs_imagen =
    "precision mediump float; uniform sampler2D t; varying vec2 v_uv; varying vec4 v_c;"
    "void main(){ vec4 x = texture2D(t, v_uv); gl_FragColor = vec4(x.rgb * x.a, x.a) * v_c.a; }";
static const char *vs_rect =
    "attribute vec2 p; attribute vec2 loc; attribute vec4 forma; attribute vec4 c; uniform vec2 pant;"
    "varying vec2 v_loc; varying vec4 v_forma; varying vec4 v_c;"
    "void main(){ v_loc=loc; v_forma=forma; v_c=c;"
    " gl_Position=vec4(p.x/pant.x*2.0-1.0, 1.0-p.y/pant.y*2.0, 0.0, 1.0); }";
static const char *fs_rect =
    "precision mediump float; varying vec2 v_loc; varying vec4 v_forma; varying vec4 v_c;"
    "void main(){ vec2 q = abs(v_loc) - v_forma.xy + v_forma.z;"
    " float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - v_forma.z;"
    " float a = clamp(0.5 - d, 0.0, 1.0);"
    /* forma.w = grosor del marco: se resta el interior y queda solo el anillo (0 = relleno) */
    " if (v_forma.w > 0.0) a -= clamp(0.5 - d - v_forma.w, 0.0, 1.0);"
    " gl_FragColor = v_c * a; }";

/* Fondo difuminado: la textura opaca, recortada a un rectángulo redondeado (forma: medio ancho,
 * medio alto, radio). highp si hay: en mediump las coordenadas de un popup grande pierden el medio píxel. */
static const char *fs_fondo =
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
    "uniform sampler2D t; uniform vec3 forma; varying vec2 v_uv; varying vec4 v_c;"
    "void main(){ vec2 q = abs((v_uv - 0.5) * forma.xy * 2.0) - forma.xy + forma.z;"
    " float d = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - forma.z;"
    " gl_FragColor = vec4(texture2D(t, v_uv).rgb, 1.0) * clamp(0.5 - d, 0.0, 1.0); }";

static GLuint prog_texto, prog_rect, prog_imagen, prog_fondo;
static GLint u_pant_t, u_pant_r, u_pant_i, u_pant_f, u_forma_f;
static int listo, pant_w, pant_h;

#define MAXV 6 * 8192
static float vt[MAXV * 8]; /* texto: p(2) uv(2) c(4) */
static int nvt;
static float vr[MAXV * 12]; /* rect: p(2) loc(2) forma(4: medio ancho, medio alto, radio, grosor) c(4) */
static int nvr;

static GLuint compilar(const char *vs, const char *fs, const char **attrs, int nattrs)
{
    GLuint p = glCreateProgram();
    const char *src[2] = {vs, fs};
    GLenum tipo[2] = {GL_VERTEX_SHADER, GL_FRAGMENT_SHADER};
    for (int i = 0; i < 2; i++) {
        GLuint s = glCreateShader(tipo[i]);
        glShaderSource(s, 1, &src[i], NULL);
        glCompileShader(s);
        GLint ok;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024];
            glGetShaderInfoLog(s, sizeof log, NULL, log);
            fprintf(stderr, "shader: %s\n", log);
        }
        glAttachShader(p, s);
        glDeleteShader(s);
    }
    for (int i = 0; i < nattrs; i++)
        glBindAttribLocation(p, (GLuint)i, attrs[i]);
    glLinkProgram(p);
    GLint ok;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "link: %s\n", log);
    }
    return p;
}

static void iniciar_gl(void)
{
    const char *at[] = {"p", "uv", "c"};
    const char *ar[] = {"p", "loc", "forma", "c"};
    prog_texto = compilar(vs_texto, fs_texto, at, 3);
    prog_rect = compilar(vs_rect, fs_rect, ar, 4);
    prog_imagen = compilar(vs_texto, fs_imagen, at, 3);
    prog_fondo = compilar(vs_texto, fs_fondo, at, 3);
    u_pant_f = glGetUniformLocation(prog_fondo, "pant");
    u_forma_f = glGetUniformLocation(prog_fondo, "forma");
    u_pant_i = glGetUniformLocation(prog_imagen, "pant");
    u_pant_t = glGetUniformLocation(prog_texto, "pant");
    u_pant_r = glGetUniformLocation(prog_rect, "pant");
    glGenTextures(1, &tex_atlas);
    glBindTexture(GL_TEXTURE_2D, tex_atlas);
    void *ceros = calloc(ATLAS, ATLAS);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, ATLAS, ATLAS, 0, GL_ALPHA, GL_UNSIGNED_BYTE, ceros);
    free(ceros);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    atlas_vaciar();
    listo = 1;
}

static void color4(uint32_t c, float *o)
{
    float a = (float)(c & 0xFF) / 255.f; /* premultiplicado, como espera Wayland */
    o[0] = (float)(c >> 24) / 255.f * a;
    o[1] = (float)((c >> 16) & 0xFF) / 255.f * a;
    o[2] = (float)((c >> 8) & 0xFF) / 255.f * a;
    o[3] = a;
}

static void vaciar_rects(void)
{
    if (!nvr) return;
    glUseProgram(prog_rect);
    glUniform2f(u_pant_r, (float)pant_w, (float)pant_h);
    for (int i = 0; i < 4; i++) glEnableVertexAttribArray((GLuint)i);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 12 * 4, vr);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 12 * 4, vr + 2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 12 * 4, vr + 4);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, 12 * 4, vr + 8);
    glDrawArrays(GL_TRIANGLES, 0, nvr);
    nvr = 0;
}

static void vaciar_texto(void)
{
    if (!nvt) return;
    glUseProgram(prog_texto);
    glUniform2f(u_pant_t, (float)pant_w, (float)pant_h);
    glBindTexture(GL_TEXTURE_2D, tex_atlas);
    glDisableVertexAttribArray(3);
    for (int i = 0; i < 3; i++) glEnableVertexAttribArray((GLuint)i);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8 * 4, vt);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 8 * 4, vt + 2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 8 * 4, vt + 4);
    glDrawArrays(GL_TRIANGLES, 0, nvt);
    nvt = 0;
}

void dibujo_inicio(int ancho, int alto)
{
    if (!listo) iniciar_gl();
    pant_w = ancho;
    pant_h = alto;
    glViewport(0, 0, ancho, alto);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

static void rect(float x, float y, float w, float h, float radio, float grosor, uint32_t color)
{
    if (nvt) vaciar_texto(); /* respetar el orden de dibujo */
    if (nvr + 6 > MAXV) vaciar_rects();
    float c[4];
    color4(color, c);
    float hx = w / 2, hy = h / 2, cx = x + hx, cy = y + hy;
    float esq[6][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}};
    for (int i = 0; i < 6; i++) {
        float *v = vr + 12 * nvr++;
        /* medio píxel extra para que el borde suave no quede recortado */
        float lx = esq[i][0] * (hx + 1), ly = esq[i][1] * (hy + 1);
        v[0] = cx + lx; v[1] = cy + ly; v[2] = lx; v[3] = ly;
        v[4] = hx; v[5] = hy; v[6] = radio; v[7] = grosor;
        memcpy(v + 8, c, sizeof c);
    }
}

void dibujo_rect(float x, float y, float w, float h, float radio, uint32_t color) { rect(x, y, w, h, radio, 0, color); }
void dibujo_marco(float x, float y, float w, float h, float radio, float grosor, uint32_t color)
{
    rect(x, y, w, h, radio, grosor, color);
}

void dibujo_glifos(Fuente *f, const Glifos *gs, int desde, int hasta)
{
    if (nvr) vaciar_rects();
    if (hasta > gs->n) hasta = gs->n;
    for (int i = desde; i < hasta; i++) {
        const Glifo *g = &gs->g[i];
        if (g->gid & GLIFO_OBJETO) continue; /* imagen: la dibuja el llamador */
        const Celda *c = glifo(f, g->gid, g->px);
        if (!c->w) continue;
        if (nvt + 6 > MAXV) vaciar_texto();
        float x0 = (float)(int)(g->x + (float)c->izq + 0.5f), y0 = (float)(int)(g->y - (float)c->arr + 0.5f);
        float x1 = x0 + (float)c->w, y1 = y0 + (float)c->h;
        float col[4];
        color4(g->color, col);
        float q[6][4] = {{x0, y0, c->u0, c->v0}, {x1, y0, c->u1, c->v0}, {x1, y1, c->u1, c->v1},
                         {x0, y0, c->u0, c->v0}, {x1, y1, c->u1, c->v1}, {x0, y1, c->u0, c->v1}};
        for (int k = 0; k < 6; k++) {
            float *v = vt + 8 * nvt++;
            memcpy(v, q[k], sizeof q[k]);
            memcpy(v + 4, col, sizeof col);
        }
    }
}

unsigned dibujo_textura_crear(const uint8_t *rgba, int w, int h)
{
    if (!listo) iniciar_gl();
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

void dibujo_textura_borrar(unsigned t)
{
    GLuint x = t;
    if (x) glDeleteTextures(1, &x);
}

static void textura(GLuint prog, unsigned tex, float x, float y, float w, float h)
{
    vaciar_rects(); /* respetar el orden de dibujo */
    vaciar_texto();
    float v[6][8] = {{x, y, 0, 0, 1, 1, 1, 1},         {x + w, y, 1, 0, 1, 1, 1, 1}, {x + w, y + h, 1, 1, 1, 1, 1, 1},
                     {x, y, 0, 0, 1, 1, 1, 1},         {x + w, y + h, 1, 1, 1, 1, 1, 1}, {x, y + h, 0, 1, 1, 1, 1, 1}};
    glUseProgram(prog);
    glUniform2f(prog == prog_fondo ? u_pant_f : u_pant_i, (float)pant_w, (float)pant_h);
    glBindTexture(GL_TEXTURE_2D, tex);
    glDisableVertexAttribArray(3);
    for (int i = 0; i < 3; i++) glEnableVertexAttribArray((GLuint)i);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8 * 4, &v[0][0]);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 8 * 4, &v[0][2]);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 8 * 4, &v[0][4]);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void dibujo_textura(unsigned tex, float x, float y, float w, float h) { textura(prog_imagen, tex, x, y, w, h); }

void dibujo_textura_redondeada(unsigned tex, float x, float y, float w, float h, float radio)
{
    if (!listo) iniciar_gl();
    glUseProgram(prog_fondo);
    glUniform3f(u_forma_f, w / 2, h / 2, radio);
    textura(prog_fondo, tex, x, y, w, h);
}

void dibujo_recorte(float x, float y, float w, float h)
{
    vaciar_rects(); /* lo pendiente va con el recorte anterior */
    vaciar_texto();
    if (w <= 0 || h <= 0) {
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    glEnable(GL_SCISSOR_TEST);
    glScissor((GLint)x, (GLint)((float)pant_h - (y + h)), (GLsizei)w, (GLsizei)h); /* GL cuenta desde abajo */
}

void dibujo_fin(void)
{
    vaciar_rects();
    vaciar_texto();
}
