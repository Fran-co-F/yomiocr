// SPDX-License-Identifier: GPL-3.0-or-later
#include "imagen.h"

#include <stdio.h>
#include <stdlib.h>

int imagen_leer_ppm(const char *ruta, Imagen *im)
{
    FILE *f = fopen(ruta, "rb");
    int max;
    if (!f || fscanf(f, "P6 %d %d %d", &im->w, &im->h, &max) != 3 || max != 255) {
        if (f) fclose(f);
        return -1;
    }
    fgetc(f); /* el blanco que separa la cabecera de los datos */
    size_t n = (size_t)im->w * (size_t)im->h * 3;
    im->rgb = malloc(n);
    int ok = fread(im->rgb, 1, n, f) == n;
    fclose(f);
    return ok ? 0 : -1;
}

void imagen_liberar(Imagen *im)
{
    free(im->rgb);
    im->rgb = NULL;
}
