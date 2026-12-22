// SPDX-License-Identifier: GPL-3.0-or-later
#include "ws.h"

#include "plat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int llenar(Ws *w)
{
    if (w->n >= sizeof w->buf) return -1;
    long r = plat_tcp_recibir(w->s, w->buf + w->n, sizeof w->buf - w->n);
    if (r == -2) return -2;
    if (r <= 0) return -1;
    w->n += (size_t)r;
    return 0;
}

static void consumir(Ws *w, size_t k)
{
    memmove(w->buf, w->buf + k, w->n - k);
    w->n -= k;
}

int ws_abrir(Ws *w, const char *ip, int puerto, const char *ruta, int tope_ms)
{
    w->n = 0;
    w->s = plat_tcp_conectar(ip, puerto, tope_ms);
    if (w->s < 0) return -1;
    char req[512];
    /* La clave solo tiene que ser 16 bytes en base64; el servidor es local, no hace falta verificar
     * Sec-WebSocket-Accept: alcanza con el 101. */
    int n = snprintf(req, sizeof req,
                     "GET %s HTTP/1.1\r\nHost: %s:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Key: eW9taW9jci1mdWVudGUhIQ==\r\nSec-WebSocket-Version: 13\r\n\r\n",
                     ruta, ip, puerto);
    if (n < 0 || (size_t)n >= sizeof req || plat_tcp_enviar(w->s, req, (size_t)n)) goto mal;
    for (;;) {
        unsigned char *fin = NULL;
        for (size_t i = 0; i + 3 < w->n; i++)
            if (!memcmp(w->buf + i, "\r\n\r\n", 4)) { fin = w->buf + i + 4; break; }
        if (fin) {
            int ok = w->n > 12 && !memcmp(w->buf, "HTTP/1.1 101", 12);
            consumir(w, (size_t)(fin - w->buf));
            if (!ok) goto mal;
            return 0;
        }
        if (llenar(w)) goto mal;
    }
mal:
    ws_cerrar(w);
    return -1;
}

/* Cuadro del cliente: siempre enmascarado (RFC 6455 §5.3) */
static int cuadro(Ws *w, int op, const void *datos, size_t n)
{
    unsigned char h[14];
    size_t hn = 0;
    h[hn++] = (unsigned char)(0x80 | op);
    if (n < 126) h[hn++] = (unsigned char)(0x80 | n);
    else if (n < 65536) { h[hn++] = 0x80 | 126; h[hn++] = (unsigned char)(n >> 8); h[hn++] = (unsigned char)n; }
    else return -1;
    unsigned char m[4];
    for (int i = 0; i < 4; i++) m[i] = (unsigned char)rand();
    memcpy(h + hn, m, 4);
    hn += 4;
    unsigned char *c = malloc(hn + n);
    if (!c) return -1;
    memcpy(c, h, hn);
    for (size_t i = 0; i < n; i++) c[hn + i] = ((const unsigned char *)datos)[i] ^ m[i & 3];
    int r = plat_tcp_enviar(w->s, c, hn + n);
    free(c);
    return r ? -1 : 0;
}

int ws_enviar(Ws *w, const char *texto) { return cuadro(w, 1, texto, strlen(texto)); }

long ws_recibir(Ws *w, char *out, size_t cap)
{
    for (;;) {
        while (w->n < 2) { int r = llenar(w); if (r) return r; }
        int op = w->buf[0] & 0x0f, enm = w->buf[1] & 0x80;
        size_t len = w->buf[1] & 0x7f, o = 2;
        if (len == 126) {
            while (w->n < 4) { int r = llenar(w); if (r) return r; }
            len = (size_t)w->buf[2] << 8 | w->buf[3];
            o = 4;
        } else if (len == 127) return -1;   /* nada de lo que esperamos es tan largo */
        size_t total = o + (enm ? 4 : 0) + len;
        if (total > sizeof w->buf) return -1;
        while (w->n < total) { int r = llenar(w); if (r) return r; }
        unsigned char *d = w->buf + o + (enm ? 4 : 0);
        if (enm)
            for (size_t i = 0; i < len; i++) d[i] ^= w->buf[o + (i & 3)];
        if (op == 0x8) return -1;
        if (op == 0x9) cuadro(w, 0xa, d, len);   /* ping -> pong */
        long res = -3;
        if (op == 0x1) {
            size_t k = len < cap - 1 ? len : cap - 1;
            memcpy(out, d, k);
            out[k] = 0;
            res = (long)k;
        }
        consumir(w, total);
        if (res >= 0) return res;
    }
}

void ws_cerrar(Ws *w)
{
    if (w->s >= 0) {
        cuadro(w, 0x8, "", 0);
        plat_tcp_cerrar(w->s);
    }
    w->s = -1;
    w->n = 0;
}
