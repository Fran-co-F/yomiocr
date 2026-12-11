// SPDX-License-Identifier: GPL-3.0-or-later
#include "plat.h"

#include <json-c/json.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* Manda un comando ("j/cursorpos", "j/monitors", ...) y devuelve la respuesta (malloc). Hyprland
 * contesta y cierra la conexión, así que se lee hasta EOF. */
static char *pedir(const char *cmd)
{
    const char *rt = getenv("XDG_RUNTIME_DIR"), *sig = getenv("HYPRLAND_INSTANCE_SIGNATURE");
    if (!rt || !sig) return NULL;
    struct sockaddr_un dir = {.sun_family = AF_UNIX};
    snprintf(dir.sun_path, sizeof dir.sun_path, "%s/hypr/%s/.socket.sock", rt, sig);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return NULL;
    if (connect(fd, (struct sockaddr *)&dir, sizeof dir) < 0 || write(fd, cmd, strlen(cmd)) < 0) {
        close(fd);
        return NULL;
    }
    size_t cap = 4096, n = 0;
    char *buf = malloc(cap);
    if (!buf) {
        close(fd);
        return NULL;
    }
    ssize_t r;
    while ((r = read(fd, buf + n, cap - n - 1)) > 0) {
        n += (size_t)r;
        if (n + 1 == cap) {
            char *nb = realloc(buf, cap * 2);
            if (!nb) {
                free(buf);
                close(fd);
                return NULL;
            }
            buf = nb;
            cap *= 2;
        }
    }
    close(fd);
    buf[n] = 0;
    return buf;
}

static int entero(json_object *o, const char *k)
{
    json_object *v;
    return json_object_object_get_ex(o, k, &v) ? json_object_get_int(v) : 0;
}

int plat_cursor(int *x, int *y)
{
    char *r = pedir("j/cursorpos");
    json_object *o = r ? json_tokener_parse(r) : NULL;
    free(r);
    if (!o) return -1;
    *x = entero(o, "x");
    *y = entero(o, "y");
    json_object_put(o);
    return 0;
}

int plat_monitor_en(int x, int y, Monitor *m)
{
    char *r = pedir("j/monitors");
    json_object *arr = r ? json_tokener_parse(r) : NULL;
    free(r);
    if (!arr || !json_object_is_type(arr, json_type_array)) {
        if (arr) json_object_put(arr);
        return -1;
    }
    int ok = -1;
    for (size_t i = 0; i < json_object_array_length(arr) && ok; i++) {
        json_object *o = json_object_array_get_idx(arr, i), *v;
        Monitor c = {0};
        c.x = entero(o, "x");
        c.y = entero(o, "y");
        c.w = entero(o, "width");
        c.h = entero(o, "height");
        c.transform = entero(o, "transform");
        if (c.transform & 1) { /* monitor rotado 90°/270° */
            int t = c.w;
            c.w = c.h;
            c.h = t;
        }
        c.escala = json_object_object_get_ex(o, "scale", &v) ? json_object_get_double(v) : 1.0;
        if (c.escala <= 0) c.escala = 1.0;
        if (json_object_object_get_ex(o, "name", &v)) snprintf(c.nombre, sizeof c.nombre, "%s", json_object_get_string(v));
        int lw = (int)(c.w / c.escala + .5), lh = (int)(c.h / c.escala + .5); /* tamaño lógico */
        if (x >= c.x && x < c.x + lw && y >= c.y && y < c.y + lh) {
            *m = c;
            ok = 0;
        }
    }
    json_object_put(arr);
    return ok;
}
