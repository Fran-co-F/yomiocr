// SPDX-License-Identifier: GPL-3.0-or-later
#include "dic.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

int dic_abrir(Dic *d, const char *ruta)
{
    int fd = open(ruta, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) < 0) {
        perror(ruta);
        if (fd >= 0) close(fd);
        return -1;
    }
    void *m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (m == MAP_FAILED || st.st_size < 28 || (memcmp(m, "YDX1", 4) && memcmp(m, "YDF1", 4))) {
        fprintf(stderr, "%s: no es un índice YDX1\n", ruta);
        if (m != MAP_FAILED) munmap(m, (size_t)st.st_size);
        return -1;
    }
    const uint32_t *h = (const uint32_t *)((const uint8_t *)m + 4);
    /* Que las tablas entren en el archivo (un .ydx cortado no debe hacer leer fuera del mapa). */
    uint64_t tam = (uint64_t)st.st_size;
    if ((uint64_t)h[2] + 12ull * h[0] > tam || h[3] > tam || (uint64_t)h[4] + 24ull * h[1] > tam || h[5] >= tam ||
        ((const char *)m)[tam - 1] != '\0') {
        fprintf(stderr, "%s: índice dañado (¿importación cortada?)\n", ruta);
        munmap(m, (size_t)st.st_size);
        return -1;
    }
    d->base = m;
    d->tam = (size_t)st.st_size;
    d->nclaves = h[0];
    d->nentradas = h[1];
    d->claves = (const uint32_t *)(d->base + h[2]);
    d->refs = (const uint32_t *)(d->base + h[3]);
    d->entradas = (const uint32_t *)(d->base + h[4]);
    d->strings = (const char *)(d->base + h[5]);
    d->frecuencias = !memcmp(m, "YDF1", 4);
    return 0;
}

void dic_cerrar(Dic *d)
{
    if (d->base) munmap((void *)d->base, d->tam);
    memset(d, 0, sizeof *d);
}

uint32_t dic_buscar(const Dic *d, const char *clave, const uint32_t **refs)
{
    uint32_t lo = 0, hi = d->nclaves;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        const uint32_t *k = d->claves + 3 * mid;
        int c = strcmp(d->strings + k[0], clave); /* strcmp compara como unsigned char: igual que Python */
        if (c == 0) {
            *refs = d->refs + k[1];
            return k[2];
        }
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

Entrada dic_entrada(const Dic *d, uint32_t i)
{
    const uint32_t *e = d->entradas + 6 * i;
    Entrada r = {d->strings + e[0], d->strings + e[1], d->strings + e[2], d->strings + e[3], (int32_t)e[4], e[5]};
    return r;
}
