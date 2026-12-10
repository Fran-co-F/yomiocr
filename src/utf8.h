// SPDX-License-Identifier: GPL-3.0-or-later
/* Helpers mínimos de UTF-8. */
#ifndef UTF8_H
#define UTF8_H
#include <stddef.h>
#include <stdint.h>

/* Decodifica un code point en s; guarda en *n los bytes consumidos (1 si es inválido). */
static inline uint32_t utf8_dec(const char *s, int *n)
{
    const unsigned char *u = (const unsigned char *)s;
    if (u[0] < 0x80) { *n = 1; return u[0]; }
    if ((u[0] & 0xE0) == 0xC0 && (u[1] & 0xC0) == 0x80) {
        *n = 2; return ((uint32_t)(u[0] & 0x1F) << 6) | (u[1] & 0x3F);
    }
    if ((u[0] & 0xF0) == 0xE0 && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80) {
        *n = 3; return ((uint32_t)(u[0] & 0x0F) << 12) | ((uint32_t)(u[1] & 0x3F) << 6) | (u[2] & 0x3F);
    }
    if ((u[0] & 0xF8) == 0xF0 && (u[1] & 0xC0) == 0x80 && (u[2] & 0xC0) == 0x80 && (u[3] & 0xC0) == 0x80) {
        *n = 4;
        return ((uint32_t)(u[0] & 0x07) << 18) | ((uint32_t)(u[1] & 0x3F) << 12) |
               ((uint32_t)(u[2] & 0x3F) << 6) | (u[3] & 0x3F);
    }
    *n = 1;
    return 0xFFFD;
}

static inline int utf8_enc(uint32_t c, char *o)
{
    if (c < 0x80) { o[0] = (char)c; return 1; }
    if (c < 0x800) { o[0] = (char)(0xC0 | c >> 6); o[1] = (char)(0x80 | (c & 0x3F)); return 2; }
    if (c < 0x10000) {
        o[0] = (char)(0xE0 | c >> 12); o[1] = (char)(0x80 | ((c >> 6) & 0x3F)); o[2] = (char)(0x80 | (c & 0x3F));
        return 3;
    }
    o[0] = (char)(0xF0 | c >> 18); o[1] = (char)(0x80 | ((c >> 12) & 0x3F));
    o[2] = (char)(0x80 | ((c >> 6) & 0x3F)); o[3] = (char)(0x80 | (c & 0x3F));
    return 4;
}

/* Copia s a o (capacidad cap) pasando katakana a hiragana. Devuelve 1 si cambió algo. */
static inline int kata_a_hira(const char *s, char *o, size_t cap)
{
    int cambio = 0;
    size_t k = 0;
    while (*s && k + 4 < cap) {
        int n;
        uint32_t c = utf8_dec(s, &n);
        if (c >= 0x30A1 && c <= 0x30F6) { c -= 0x60; cambio = 1; }
        k += (size_t)utf8_enc(c, o + k);
        s += n;
    }
    o[k] = 0;
    return cambio;
}

/* ¿Es un carácter que vale la pena buscar (kana, kanji, letras de ancho completo)? */
static inline int es_japones(uint32_t c)
{
    return (c >= 0x3040 && c <= 0x30FF) || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFF10 && c <= 0xFF5A) || (c >= 0xFF66 && c <= 0xFF9F) || c == 0x3005 || c == 0x30FC;
}
#endif
