/*
 * grim habla wlr-screencopy por nosotros y escribe un PPM (cabecera de texto + RGB crudo) en stdout.
 * Lo leemos por un pipe: es el formato más simple que existe, no hay nada que decodificar.
 */
#define _GNU_SOURCE
#include "captura.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

int capturar(const char *salida, Imagen *im)
{
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(p[1], 1);
        execlp("grim", "grim", "-o", salida, "-t", "ppm", "-", (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    FILE *f = fdopen(p[0], "rb");
    int w, h, max, ok = -1;
    if (f && fscanf(f, "P6 %d %d %d", &w, &h, &max) == 3 && max == 255 && w > 0 && h > 0) {
        fgetc(f);
        size_t n = (size_t)w * (size_t)h * 3;
        if (im->w != w || im->h != h || !im->rgb) { /* reutiliza el buffer entre capturas */
            uint8_t *buf = malloc(n);
            if (buf) {
                free(im->rgb);
                im->rgb = buf;
                im->w = w;
                im->h = h;
            }
        }
        if (im->rgb && im->w == w && im->h == h && fread(im->rgb, 1, n, f) == n) ok = 0;
    }
    if (f) fclose(f);
    else close(p[0]);
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    return ok == 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0 ? 0 : -1;
}
