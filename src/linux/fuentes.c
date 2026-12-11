// SPDX-License-Identifier: GPL-3.0-or-later
/* plat_fuente en Linux: fontconfig. */
#include <fontconfig/fontconfig.h>
#include <stdio.h>
#include <unistd.h>

#include "plat.h"

int plat_fuente(const char *patron, char *ruta, size_t cap, int *indice)
{
    *indice = 0;
    if (!access(patron, R_OK)) { /* ya es un archivo */
        snprintf(ruta, cap, "%s", patron);
        return 0;
    }
    FcInit();
    FcPattern *p = FcNameParse((const FcChar8 *)patron);
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult res;
    FcPattern *m = FcFontMatch(NULL, p, &res);
    FcChar8 *archivo = NULL;
    int ok = m && FcPatternGetString(m, FC_FILE, 0, &archivo) == FcResultMatch;
    if (ok) {
        snprintf(ruta, cap, "%s", (const char *)archivo);
        FcPatternGetInteger(m, FC_INDEX, 0, indice);
    }
    if (m) FcPatternDestroy(m);
    FcPatternDestroy(p);
    return ok ? 0 : -1;
}
