// SPDX-License-Identifier: GPL-3.0-or-later
/* plat.h en Linux: rutas XDG, instancia única (flock), archivos mapeados. POSIX, sin ventanas: lo
 * usan también las pruebas y yomipop. */
#define _GNU_SOURCE
#include "plat.h"

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

const char *plat_ejecutable(void)
{
    static char r[PATH_MAX];
    if (!r[0]) {
        ssize_t l = readlink("/proc/self/exe", r, sizeof r - 1);
        r[l > 0 ? l : 0] = 0;
    }
    return r;
}

/* ---------- archivos ---------- */

const char *plat_home(void)
{
    const char *h = getenv("HOME");
    return h && h[0] ? h : ".";
}

static const char *xdg(const char *var, const char *defecto, char *o, size_t cap)
{
    const char *x = getenv(var);
    if (x && x[0]) snprintf(o, cap, "%s", x);
    else snprintf(o, cap, "%s/%s", plat_home(), defecto);
    return o;
}

const char *plat_dir_config(void)
{
    static char r[PATH_MAX];
    return xdg("XDG_CONFIG_HOME", ".config", r, sizeof r);
}

const char *plat_dir_datos(void)
{
    static char r[PATH_MAX];
    return xdg("XDG_DATA_HOME", ".local/share", r, sizeof r);
}

/* Una sola instancia: dos registrarían el mismo atajo y Hyprland cerraría la segunda. */
int plat_una_instancia(const char *nombre)
{
    char r[PATH_MAX];
    const char *rt = getenv("XDG_RUNTIME_DIR");
    snprintf(r, sizeof r, "%s/%s.lock", rt && rt[0] ? rt : "/tmp", nombre);
    int fd = open(r, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return -1;
    }
    return 0; /* el fd queda abierto: el lock dura mientras viva el proceso */
}

const void *plat_mapear(const char *ruta, size_t *tam)
{
    int fd = open(ruta, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) < 0) {
        perror(ruta);
        if (fd >= 0) close(fd);
        return NULL;
    }
    void *m = st.st_size > 0 ? mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
    close(fd);
    if (m == MAP_FAILED) return NULL;
    *tam = (size_t)st.st_size;
    return m;
}

void plat_desmapear(const void *p, size_t tam)
{
    if (p) munmap((void *)p, tam);
}

int plat_mkdir(const char *ruta) { return mkdir(ruta, 0755); }

long long plat_mtime_ns(const char *ruta)
{
    struct stat st;
    if (stat(ruta, &st)) return 0;
    return (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
}
