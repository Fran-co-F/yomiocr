// SPDX-License-Identifier: GPL-3.0-or-later
/* Pruebas unitarias de los módulos puros (sin Wayland ni ONNX), pensadas para ASan/UBSan. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "ajustes.h"
#include "anki.h"
#include "buscar.h"
#include "deconj.h"
#include "dic.h"
#include "tema.h"
#include "utf8.h"

/* Stub mínimo para no enlazar ajustes.c (que arrastra Wayland/EGL). */
Ajustes aj = {.opacidad = 96};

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

int main(void)
{
    test_utf8();
    test_tema_color();
    test_anki_normalizar();
    test_deconj();
    printf("ok: todas las pruebas pasaron\n");
    return 0;
}
