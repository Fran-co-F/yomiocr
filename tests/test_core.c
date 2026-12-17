// SPDX-License-Identifier: GPL-3.0-or-later
/* Pruebas unitarias de los módulos puros (sin Wayland ni ONNX), pensadas para ASan/UBSan. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "actualizar.h"
#include "ajustes.h"
#include "anki.h"
#include "buscar.h"
#include "deconj.h"
#include "dic.h"
#include "diccionarios.h"
#include "plat.h"
#include "sha256.h"
#include "tema.h"
#include "utf8.h"

/* Stub mínimo para no enlazar ajustes.c (que arrastra Wayland/EGL). */
Ajustes aj = {.opacidad = 96, .actualizar = "instalar"};

/* Lo de la plataforma que usa actualizar.c: plat_https contesta con lo que diga la prueba. */
static const char *respuesta;
static char etiqueta[96], ultimo_url[512];
int plat_https(const char *url, const char *archivo, void (*listo)(int, const char *, size_t))
{
    (void)archivo;
    snprintf(ultimo_url, sizeof ultimo_url, "%s", url);
    listo(respuesta ? 200 : -1, respuesta, respuesta ? strlen(respuesta) : 0);
    return 0;
}
void tray_actualizacion(const char *e) { snprintf(etiqueta, sizeof etiqueta, "%s", e ? e : ""); }
void tray_aviso(const char *t, const char *x) { (void)t, (void)x; }
void tray_ayuda(const char *t) { (void)t; }
void plat_lanzar(const char *const argv[]) { (void)argv; }
void plat_abrir_url(const char *u) { (void)u; }

static void test_sha256(void)
{
    static const struct { const char *in, *hex; } v[] = {
        {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
        {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
        {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
         "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
    };
    for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) {
        Sha256 c;
        uint8_t h[32];
        char hex[65];
        sha256_inicio(&c);
        for (const char *p = v[i].in; *p; p++) sha256_sumar(&c, p, 1); /* de a un byte: cruza bloques */
        sha256_fin(&c, h);
        for (int k = 0; k < 32; k++) snprintf(hex + k * 2, 3, "%02x", h[k]);
        assert(!strcmp(hex, v[i].hex));
    }
    /* un millón de 'a', de a pedazos de 1000 */
    Sha256 c;
    uint8_t h[32], mil[1000];
    memset(mil, 'a', sizeof mil);
    sha256_inicio(&c);
    for (int i = 0; i < 1000; i++) sha256_sumar(&c, mil, sizeof mil);
    sha256_fin(&c, h);
    assert(h[0] == 0xcd && h[1] == 0xc7 && h[31] == 0xd0); /* cdc76e5c...04f6cc0 → ...c7112cd0 */
}

static void test_actualizar(void)
{
    assert(act_comparar("v0.3.0", "0.2.0") == 1);
    assert(act_comparar("0.2.0", "v0.10.0") == -1);
    assert(act_comparar("v1.0", "1.0.0") == 0);
    assert(act_comparar("0.3.0-rc1", "0.3.0") == 0);
    assert(act_comparar("1.0.0", "0.99.99") == 1);

    /* la más nueva que no sea borrador; con el setup y las sumas encontrados */
    respuesta = "[{\"tag_name\":\"v9.0.0\",\"draft\":true,\"prerelease\":false,\"assets\":[]},"
                "{\"tag_name\":\"v0.2.0\",\"draft\":false,\"prerelease\":true,\"assets\":[]},"
                "{\"tag_name\":\"v0.4.1\",\"draft\":false,\"prerelease\":true,\"html_url\":\"https://x/r\","
                "\"assets\":[{\"name\":\"yomiocr-0.4.1-setup.exe\",\"browser_download_url\":\"https://x/s.exe\"},"
                "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"https://x/sums\"}]},"
                "{\"tag_name\":\"v0.3.0\",\"draft\":false,\"prerelease\":true,\"assets\":[]}]";
    act_iniciar(0, NULL, NULL);
    act_buscar(0);
    assert(strstr(ultimo_url, "api.github.com/repos/Fran-co-F/yomiocr/releases"));
    assert(!strcmp(etiqueta, "Versión 0.4.1 disponible…")); /* no está instalada: solo avisa */
    /* nada más nuevo, sin red o un JSON roto: no cambia nada ni rompe */
    etiqueta[0] = 0;
    respuesta = "[{\"tag_name\":\"v0.2.0\",\"draft\":false,\"prerelease\":true}]";
    act_buscar(0);
    respuesta = NULL;
    act_buscar(0);
    respuesta = "{roto";
    act_buscar(0);
    respuesta = "{\"message\":\"API rate limit exceeded\"}";
    act_buscar(0);
    assert(!etiqueta[0]);
    /* «no buscar»: ni pregunta */
    snprintf(aj.actualizar, sizeof aj.actualizar, "no");
    ultimo_url[0] = 0;
    act_buscar(0);
    assert(!ultimo_url[0]);
}

static void test_utf8(void)
{
    int n = 0;
    assert(utf8_dec("A", &n) == 'A' && n == 1);
    assert(utf8_dec("猫", &n) == 0x732B && n == 3);
    assert(utf8_dec("\xff", &n) == 0xFFFD && n == 1);

    char out[32];
    int l = utf8_enc(0x732B, out);
    out[l] = 0;
    assert(l == 3 && !strcmp(out, "猫"));

    assert(kata_a_hira("カタカナ猫", out, sizeof out) == 1);
    assert(!strcmp(out, "かたかな猫"));
    assert(kata_a_hira("ひらがな", out, sizeof out) == 0);
    assert(es_japones(0x3042) && es_japones(0x732B) && !es_japones('a'));
}

static void test_tema_color(void)
{
    uint32_t c = 0;
    assert(tema_color("#1c1c25", &c) == 0 && c == 0x1c1c25ffu);
    assert(tema_color("  #AABBCC \r\n", &c) == 0 && c == 0xaabbccffu);
    assert(tema_color("00ff88", &c) == 0 && c == 0x00ff88ffu);

    /* Inválidos que antes pasaban por strtoul / sin chequeo de cola */
    assert(tema_color(NULL, &c) == -1);
    assert(tema_color("", &c) == -1);
    assert(tema_color("#12345", &c) == -1);
    assert(tema_color("#1234567", &c) == -1);
    assert(tema_color("#123456hola", &c) == -1);
    assert(tema_color("#-00001", &c) == -1);
    assert(tema_color("#+00001", &c) == -1);
    assert(tema_color("#0x1234", &c) == -1);
    assert(tema_color("#  1234", &c) == -1);
    assert(tema_color("#zzzzzz", &c) == -1);
}

static void test_anki_normalizar(void)
{
    char out[256];
    anki_normalizar("  容易 (たやす) い&nbsp; ", out, sizeof out);
    assert(!strcmp(out, "容易い"));

    anki_normalizar("食[た]べる", out, sizeof out);
    assert(!strcmp(out, "食べる"));

    anki_normalizar("猫[ねこ]舌[じた]", out, sizeof out);
    assert(!strcmp(out, "猫舌"));

    anki_normalizar("<ruby>猫<rt>ねこ</rt></ruby><ruby>舌<rt>じた</rt></ruby>", out, sizeof out);
    assert(!strcmp(out, "猫舌"));

    anki_normalizar("<ruby>食<rp>(</rp><rt>た</rt><rp>)</rp></ruby>べる", out, sizeof out);
    assert(!strcmp(out, "食べる"));

    anki_normalizar("　<b>ネコ</b>　", out, sizeof out);
    assert(!strcmp(out, "ねこ"));

    anki_normalizar("容易（たやす）い", out, sizeof out);
    assert(!strcmp(out, "容易い"));

    /* Truncado seguro en buffer chico */
    char chico[8];
    anki_normalizar("日本語のテスト文字列", chico, sizeof chico);
    assert(strlen(chico) < sizeof chico);
}

static void test_deconj(void)
{
    Deconj *dc = deconj_cargar("data/deconjugator.json");
    assert(dc != NULL);

    Forma formas[512];
    int n = deconjugar(dc, "食べられなかった", formas, 512);
    assert(n > 1);
    int encontro = 0;
    for (int i = 0; i < n; i++)
        if (!strcmp(formas[i].texto, "食べる")) encontro = 1;
    assert(encontro);
    deconj_liberar(dc);
}

static const char *magia = "YDX1"; /* "YDF1": de frecuencias */

/* Escribe un .ydx mínimo (formato de tools/importar.py): cada término es su propia clave. */
static void ydx_escribir(const char *ruta, int n, const char *const *term, const char *const *glosa, const int32_t *punt)
{
    char str[1024] = "";
    uint32_t ls = 1, ost[16][2]; /* offsets de término y glosa (el 0 es "") */
    for (int i = 0; i < n; i++) {
        ost[i][0] = ls;
        strcpy(str + ls, term[i]);
        ls += (uint32_t)strlen(term[i]) + 1;
        ost[i][1] = ls;
        strcpy(str + ls, glosa[i]);
        ls += (uint32_t)strlen(glosa[i]) + 1;
    }
    /* claves ordenadas por bytes: los tests las pasan ya ordenadas */
    uint32_t cab[6] = {(uint32_t)n, (uint32_t)n, 28, 28 + 12u * (uint32_t)n, 28 + 16u * (uint32_t)n,
                       28 + 16u * (uint32_t)n + 24u * (uint32_t)n};
    FILE *f = fopen(ruta, "wb");
    assert(f);
    fwrite(magia, 1, 4, f);
    fwrite(cab, 4, 6, f);
    for (int i = 0; i < n; i++) {
        uint32_t k[3] = {ost[i][0], (uint32_t)i, 1};
        fwrite(k, 4, 3, f);
    }
    for (int i = 0; i < n; i++) {
        uint32_t r = (uint32_t)i;
        fwrite(&r, 4, 1, f);
    }
    for (int i = 0; i < n; i++) {
        uint32_t e[6] = {ost[i][0], 0, 0, ost[i][1], (uint32_t)punt[i], 0};
        fwrite(e, 4, 6, f);
    }
    fwrite(str, 1, ls, f);
    fclose(f);
}

/* Varios diccionarios: el más largo gana; a igual largo, el de más prioridad aunque puntúe menos. */
static void test_varios_dics(const char *dir)
{
    char ra[600], rb[600];
    snprintf(ra, sizeof ra, "%s/a.ydx", dir);
    snprintf(rb, sizeof rb, "%s/b.ydx", dir);
    const char *ta[] = {"猫"}, *ga[] = {"cat A"};
    const char *tb[] = {"猫", "猫舌"}, *gb[] = {"cat B", "cat tongue B"};
    int32_t pa[] = {1}, pb[] = {100, 5};
    ydx_escribir(ra, 1, ta, ga, pa);
    ydx_escribir(rb, 2, tb, gb, pb);
    Deconj *dc = deconj_cargar("data/deconjugator.json");
    assert(dc);
    Dic ds[2];
    assert(!dic_abrir(&ds[0], ra) && !dic_abrir(&ds[1], rb));
    Resultado r[16];
    int n = buscar(ds, 2, dc, "猫舌が好き", r, 16);
    assert(n == 3);
    assert(r[0].dic == 1 && !strcmp(dic_entrada(&ds[1], r[0].entrada).termino, "猫舌"));
    assert(r[1].dic == 0 && !strcmp(dic_entrada(&ds[0], r[1].entrada).glosa, "cat A"));
    assert(r[2].dic == 1 && !strcmp(dic_entrada(&ds[1], r[2].entrada).glosa, "cat B"));
    /* al revés de prioridad: el 猫 de B primero */
    Dic inv[2] = {ds[1], ds[0]};
    n = buscar(inv, 2, dc, "猫", r, 16);
    assert(n == 2 && r[0].dic == 0 && !strcmp(dic_entrada(&inv[0], r[0].entrada).glosa, "cat B"));
    assert(!ds[0].frecuencias);
    /* uno de frecuencias: mismo formato, otra marca */
    char rf[600];
    snprintf(rf, sizeof rf, "%s/f.ydx", dir);
    const char *tf[] = {"猫"}, *gf[] = {"1834"};
    int32_t pf[] = {1834};
    magia = "YDF1";
    ydx_escribir(rf, 1, tf, gf, pf);
    magia = "YDX1";
    Dic fq;
    assert(!dic_abrir(&fq, rf) && fq.frecuencias);
    const uint32_t *refs;
    assert(dic_buscar(&fq, "猫", &refs) == 1 && !strcmp(dic_entrada(&fq, refs[0]).glosa, "1834"));
    dic_cerrar(&fq);
    /* sin diccionarios: nada, sin romperse */
    assert(buscar(ds, 0, dc, "猫", r, 16) == 0);
    dic_cerrar(&ds[0]);
    dic_cerrar(&ds[1]);
    deconj_liberar(dc);
}

/* La lista: ida y vuelta, nombres raros, archivos que faltan y .ydx sueltos en la carpeta. */
static void test_lista_dics(const char *dir)
{
    char cfg[600], dat[600], suelto[700], falta[700];
    snprintf(cfg, sizeof cfg, "%s/cfg", dir);
    snprintf(dat, sizeof dat, "%s/dat", dir);
    setenv("XDG_CONFIG_HOME", cfg, 1);
    setenv("XDG_DATA_HOME", dat, 1);
    const char *carpeta = dics_carpeta();
    assert(carpeta);
    DicInfo d[MAX_DICS];
    assert(dics_leer(d, MAX_DICS) == 0); /* nada todavía (y no hay jitendex instalado en dat/) */
    /* carpeta de imágenes: x.ydx -> x.img, se borra entera (con subcarpetas) */
    char img[700], sub[760], arch[800], ydx[700];
    snprintf(ydx, sizeof ydx, "%s/con_img.ydx", carpeta);
    dics_carpeta_img(ydx, img, sizeof img);
    assert(!strcmp(img + strlen(img) - 12, "/con_img.img"));
    snprintf(sub, sizeof sub, "%s/zuhan", img);
    snprintf(arch, sizeof arch, "%s/001.png", sub);
    assert(!mkdir(img, 0755) && !mkdir(sub, 0755));
    fclose(fopen(arch, "w"));
    assert(!dics_borrar_img(ydx) && access(img, F_OK));
    assert(!dics_borrar_img(ydx)); /* ya no está: no es error */
    const char *t[] = {"猫"}, *g[] = {"cat"};
    int32_t p[] = {1};
    snprintf(d[0].ruta, sizeof d[0].ruta, "%s/uno.ydx", carpeta);
    snprintf(d[0].nombre, sizeof d[0].nombre, "Uno\tcon tab [2024]");
    d[0].activo = 0;
    ydx_escribir(d[0].ruta, 1, t, g, p);
    snprintf(falta, sizeof falta, "%s/no-existe.ydx", carpeta);
    snprintf(d[1].ruta, sizeof d[1].ruta, "%s", falta);
    snprintf(d[1].nombre, sizeof d[1].nombre, "Fantasma");
    d[1].activo = 1;
    long long v0 = dics_version();
    assert(dics_guardar(d, 2) == 0);
    assert(dics_version() != v0);
    snprintf(suelto, sizeof suelto, "%s/suelto.ydx", carpeta);
    ydx_escribir(suelto, 1, t, g, p);
    DicInfo l[MAX_DICS];
    int n = dics_leer(l, MAX_DICS);
    assert(n == 2); /* el que falta no aparece; el suelto se agrega al final, activo */
    assert(!strcmp(l[0].nombre, "Uno con tab [2024]") && !l[0].activo);
    assert(!strcmp(l[1].nombre, "suelto") && l[1].activo);
    char corto[64];
    dics_nombre_corto(l[0].nombre, corto, sizeof corto);
    assert(!strcmp(corto, "Uno con tab"));
    dics_nombre_corto("[solo corchetes]", corto, sizeof corto);
    assert(!strcmp(corto, "[solo corchetes]"));
    unlink(d[0].ruta);
    unlink(suelto);
}

int main(void)
{
    test_utf8();
    test_sha256();
    test_actualizar();
    test_tema_color();
    test_anki_normalizar();
    test_deconj();
    char dir[] = "/tmp/yomiocr-test-XXXXXX";
    assert(mkdtemp(dir));
    test_varios_dics(dir);
    test_lista_dics(dir);
    char rm[64];
    snprintf(rm, sizeof rm, "rm -rf %s", dir);
    if (system(rm)) fprintf(stderr, "no pude borrar %s\n", dir);
    printf("ok: todas las pruebas pasaron\n");
    return 0;
}
