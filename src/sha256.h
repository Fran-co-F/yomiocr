// SPDX-License-Identifier: GPL-3.0-or-later
/* SHA-256 (FIPS 180-4), para verificar lo que baja el actualizador. */
#ifndef SHA256_H
#define SHA256_H
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t h[8];
    uint64_t n;       /* bytes procesados */
    uint8_t buf[64];
    size_t nbuf;
} Sha256;

void sha256_inicio(Sha256 *c);
void sha256_sumar(Sha256 *c, const void *datos, size_t n);
void sha256_fin(Sha256 *c, uint8_t out[32]);
/* El hash de un archivo en hexadecimal (64 caracteres + 0). 0 si se pudo leer. */
int sha256_archivo(const char *ruta, char hex[65]);
#endif
