// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Rutas, archivos mapeados y red (AnkiConnect) para la app Android.
 * En Android no hay HOME ni XDG_*: las rutas vienen de Context.getFilesDir() y getCacheDir().
 */
#define _GNU_SOURCE
#include "android_interno.h"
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
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

static char dir_files[PATH_MAX] = ".";
static char dir_cache[PATH_MAX] = "/data/local/tmp";
static int instancia_fd = -1;

void android_rutas_iniciar(const char *files_dir, const char *cache_dir)
{
    if (files_dir && files_dir[0]) snprintf(dir_files, sizeof dir_files, "%s", files_dir);
    if (cache_dir && cache_dir[0]) snprintf(dir_cache, sizeof dir_cache, "%s", cache_dir);
}

const char *plat_ejecutable(void) { return dir_files; }
const char *plat_home(void) { return dir_files; }
const char *plat_dir_config(void) { return dir_files; }
const char *plat_dir_datos(void) { return dir_files; }
const char *plat_dir_temp(void) { return dir_cache; }

int plat_una_instancia(const char *nombre)
{
    char r[PATH_MAX];
    snprintf(r, sizeof r, "%s/%s.lock", dir_cache, nombre);
    int fd = open(r, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0) return 0; /* en Android el proceso ya es único por app */
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        close(fd);
        return -1;
    }
    if (!strcmp(nombre, "yomiocr")) {
        if (instancia_fd >= 0) close(instancia_fd);
        instancia_fd = fd;
    } else {
        close(fd);
    }
    return 0;
}

void plat_soltar_instancia(void)
{
    if (instancia_fd >= 0) close(instancia_fd);
    instancia_fd = -1;
}

const void *plat_mapear(const char *ruta, size_t *tam)
{
    int fd = open(ruta, O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (fd < 0 || fstat(fd, &st) < 0) {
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

/* ---------- red (AnkiConnect Android en localhost:8765) ---------- */

long long plat_tcp_conectar(const char *ip, int puerto, int tope_ms)
{
    struct sockaddr_in dir = {.sin_family = AF_INET, .sin_port = htons((uint16_t)puerto)};
    if (inet_pton(AF_INET, ip, &dir.sin_addr) != 1) return -2;
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct timeval to = {tope_ms / 1000, (tope_ms % 1000) * 1000};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof to);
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
