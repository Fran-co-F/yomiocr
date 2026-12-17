// SPDX-License-Identifier: GPL-3.0-or-later
/* plat.h en Linux: rutas XDG, instancia única (flock), archivos mapeados. POSIX, sin ventanas: lo
 * usan también las pruebas y yomipop. También los sockets para AnkiConnect. */
#define _GNU_SOURCE
#include "plat.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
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
static int instancia_fd = -1; /* el lock de "yomiocr" */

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
    if (!strcmp(nombre, "yomiocr")) instancia_fd = fd;
    return 0; /* el fd queda abierto: el lock dura mientras viva el proceso */
}

void plat_soltar_instancia(void)
{
    if (instancia_fd >= 0) close(instancia_fd);
    instancia_fd = -1;
}

const char *plat_dir_temp(void)
{
    const char *rt = getenv("XDG_RUNTIME_DIR");
    return rt && rt[0] ? rt : "/tmp";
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

int plat_renombrar(const char *de, const char *a) { return rename(de, a); }

/* ---------- red ---------- */

long long plat_tcp_conectar(const char *ip, int puerto, int tope_ms)
{
    struct sockaddr_in dir = {.sin_family = AF_INET, .sin_port = htons((uint16_t)puerto)};
    if (inet_pton(AF_INET, ip, &dir.sin_addr) != 1) return -2;
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct timeval to = {tope_ms / 1000, (tope_ms % 1000) * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof to); /* acota también el connect() */
    if (connect(fd, (struct sockaddr *)&dir, sizeof dir) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

int plat_tcp_enviar(long long s, const void *datos, size_t n)
{
    const char *b = datos;
    for (size_t enviado = 0; enviado < n;) {
        ssize_t w = write((int)s, b + enviado, n - enviado);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        enviado += (size_t)w;
    }
    return 0;
}

long plat_tcp_recibir(long long s, void *buf, size_t cap)
{
    for (;;) {
        ssize_t k = read((int)s, buf, cap);
        if (k >= 0) return (long)k;
        if (errno == EINTR) continue;
        return errno == EAGAIN || errno == EWOULDBLOCK ? -2 : -1;
    }
}

void plat_tcp_cerrar(long long s)
{
    if (s >= 0) close((int)s);
}
