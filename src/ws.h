// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Cliente WebSocket mínimo (RFC 6455) y sincrónico, sobre plat_tcp_*: lo justo para hablar con un juego
 * que corre en esta máquina (ver juego.h). Solo mensajes de texto, sin fragmentar, sin TLS.
 */
#ifndef WS_H
#define WS_H
#include <stddef.h>

typedef struct {
    long long s;
    unsigned char buf[65536]; /* lo recibido que todavía no se usó */
    size_t n;
} Ws;

/* Conecta a ws://ip:puerto/ruta. tope_ms vale para conectar y para cada lectura. 0 o -1. */
int ws_abrir(Ws *w, const char *ip, int puerto, const char *ruta, int tope_ms);
int ws_enviar(Ws *w, const char *texto); /* 0 si salió */
/* El próximo mensaje de texto, terminado en 0: su largo, -1 si se cerró o hubo error, -2 si venció
 * el tope. Contesta los ping solo. */
long ws_recibir(Ws *w, char *out, size_t cap);
void ws_cerrar(Ws *w);
#endif
