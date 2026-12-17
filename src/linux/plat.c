// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * plat.h en Linux (Hyprland): el bucle de eventos (poll sobre Wayland, timerfd, evdev, sd-bus y el
 * proceso hijo), procesos con fork/exec, portapapeles con wl-copy/wl-paste, rutas XDG, flock y
 * mmap. Las superficies están en wl.c, la captura en captura.c y el cursor en hypr.c.
 */
#define _GNU_SOURCE
#include "plat.h"
#include "actualizar.h" /* YOMI_VERSION */

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "portal.h"
#include "tecla.h"
#include "tray.h"
#include "wl.h"

static volatile sig_atomic_t salir;
static void senal(int s) { (void)s; salir = 1; }

int plat_iniciar(const PlatEntrada *e)
{
    struct sigaction sa = {.sa_handler = senal};
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN); /* AnkiConnect puede cortar a mitad de un envío: que write() falle, no morir */
    return wl_iniciar(e);
}

double plat_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

void plat_vaciar(void) { wl_display_flush(wl_dpy()); }
void plat_sincronizar(void) { wl_display_roundtrip(wl_dpy()); }

/* ---------- timers ---------- */

#define MAX_TIMERS 16
static int timers[MAX_TIMERS]; /* timerfd + 1 (0 = sin crear) */

void plat_timer(int id, int primera_ms, int periodo_ms)
{
    if (id < 0 || id >= MAX_TIMERS) return;
    if (!timers[id]) {
        int fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (fd < 0) {
            perror("timerfd_create");
            return;
        }
        timers[id] = fd + 1;
    }
    struct itimerspec it = {{periodo_ms / 1000, (long)(periodo_ms % 1000) * 1000000L},
                            {primera_ms / 1000, (long)(primera_ms % 1000) * 1000000L}};
    timerfd_settime(timers[id] - 1, 0, &it, NULL);
}

/* ---------- la tecla para buscar: atajo global de Hyprland y/o evdev ---------- */

static int teclados[16], nteclados, tecla_cual, tecla_iniciada;
static int vigia = -1; /* inotify sobre /dev/input: teclados y mouse que se conectan después */
static int shift_atajo; /* estado que manda Hyprland por el atajo global */
static void atajo(int apretado) { shift_atajo = apretado; }

static void abrir_teclados(void)
{
    for (int i = 0; i < nteclados; i++)
        if (teclados[i] >= 0) close(teclados[i]);
    nteclados = tecla_abrir(teclados, 16, tecla_cual);
}

void plat_tecla_buscar(int cual)
{
    if (cual == tecla_cual) return;
    tecla_cual = cual;
    if (tecla_iniciada) abrir_teclados();
}

int plat_shift_iniciar(int verbose)
{
    /* Atajo propio: en keybinds.lua,
     *   hl.bind("Shift_L", hl.dsp.global("yomiocr:buscar"), { non_consuming = true, ignore_mods = true })
     * evdev queda de respaldo, si algún teclado se puede leer. */
    int hay_atajo = wl_atajo("yomiocr", "buscar", "yomiocr: mantener para buscar", atajo) == 0;
    abrir_teclados();
    tecla_iniciada = 1;
    /* Un mouse inalámbrico que se reconecta o un teclado bluetooth aparecen como un event* nuevo; udev
     * le pone los permisos un momento después (IN_ATTRIB), y ahí se puede abrir. */
    if ((vigia = inotify_init1(IN_NONBLOCK | IN_CLOEXEC)) >= 0 && inotify_add_watch(vigia, "/dev/input", IN_CREATE | IN_ATTRIB) < 0) {
        close(vigia);
        vigia = -1;
    }
    if (!hay_atajo && !nteclados) {
        fprintf(stderr, "no tengo cómo leer la tecla: ni atajo global de Hyprland ni evdev\n");
        return -1;
    }
    if (verbose) fprintf(stderr, "tecla por: %s%s\n", hay_atajo ? "atajo global " : "", nteclados ? "evdev" : "");
    return 0;
}

/* El atajo de Hyprland es la tecla que se haya puesto en el bind (Shift): si se eligió otra y evdev
 * la puede leer, manda evdev; sin evdev, el atajo es lo único que hay (y se cambia en el bind). */
int plat_shift(void) { return tecla_shift() || (shift_atajo && (tecla_cual == BUSCAR_SHIFT || !nteclados)); }

/* ---------- procesos ---------- */

static pid_t hijo = -1;
static int hijo_fd = -1;
static void (*hijo_salida)(const char *, size_t);
static void (*hijo_fin)(int);

int plat_proceso(const char *const argv[], void (*salida)(const char *, size_t), void (*fin)(int))
{
    if (hijo > 0) return -1;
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
        dup2(p[1], 2);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(p[1]);
    hijo = pid;
    hijo_fd = p[0];
    hijo_salida = salida;
    hijo_fin = fin;
    return 0;
}

static int esperar_hijo(void)
{
    int st = 0;
    while (waitpid(hijo, &st, 0) < 0 && errno == EINTR) {
    }
    hijo = -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
}

static void leer_hijo(void)
{
    char buf[4096];
    ssize_t r = read(hijo_fd, buf, sizeof buf);
    if (r > 0) {
        if (hijo_salida) hijo_salida(buf, (size_t)r);
        return;
    }
    if (r < 0 && errno == EINTR) return;
    close(hijo_fd); /* fin de la salida: terminó (o cerró su salida, que es lo mismo) */
    hijo_fd = -1;
    int codigo = esperar_hijo();
    if (hijo_fin) hijo_fin(codigo);
}

void plat_proceso_matar(void)
{
    if (hijo <= 0) return;
    kill(hijo, SIGTERM);
    close(hijo_fd);
    hijo_fd = -1;
    esperar_hijo();
}

void plat_lanzar(const char *const argv[])
{
    /* Doble fork: el nieto queda huérfano y lo adopta init, así no hay zombis ni SIGCHLD que
     * molesten a otros waitpid (el de grim). */
    pid_t p = fork();
    if (p == 0) {
        if (fork() == 0) {
            execvp(argv[0], (char *const *)argv);
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0) waitpid(p, NULL, 0);
}

void plat_abrir_url(const char *url)
{
    const char *argv[] = {"xdg-open", url, NULL};
    plat_lanzar(argv);
}

/* ---------- HTTPS, con curl (está en todas las distros; así no hay que linkear TLS) ---------- */

static pid_t red_pid = -1;
static int red_fd = -1;
static char *red_buf;
static size_t red_n, red_cap;
static void (*red_listo)(int, const char *, size_t);
static int red_sin_memoria;

int plat_https(const char *url, const char *archivo, void (*listo)(int, const char *, size_t))
{
    if (red_pid > 0) return -1;
    int p[2];
    if (pipe2(p, O_CLOEXEC) < 0) return -1;
    char ua[64];
    snprintf(ua, sizeof ua, "yomiocr/%s", YOMI_VERSION);
    const char *argv[24];
    int n = 0;
    argv[n++] = "curl";
    argv[n++] = "-sL";
    argv[n++] = "--proto";
    argv[n++] = "=https,http";
    argv[n++] = "--connect-timeout";
    argv[n++] = "15";
    argv[n++] = "--max-time";
    argv[n++] = "300";
    argv[n++] = "-A";
    argv[n++] = ua;
    argv[n++] = "-H";
    argv[n++] = "Accept: application/vnd.github+json";
    argv[n++] = "-w";
    argv[n++] = "\n%{http_code}"; /* al final de la salida: el código */
    if (archivo) {
        argv[n++] = "-o";
        argv[n++] = archivo;
    }
    argv[n++] = "--";
    argv[n++] = url;
    argv[n] = NULL;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return -1;
    }
    if (pid == 0) {
        dup2(p[1], 1);
        int nul = open("/dev/null", O_RDWR);
        if (nul >= 0) dup2(nul, 2), dup2(nul, 0);
        execvp(argv[0], (char *const *)argv);
        _exit(127);
    }
    close(p[1]);
    red_pid = pid;
    red_fd = p[0];
    red_n = 0;
    red_sin_memoria = 0;
    red_listo = listo;
    return 0;
}

static void leer_red(void)
{
    char tmp[4096];
    ssize_t r = read(red_fd, tmp, sizeof tmp);
    if (r > 0) {
        if (red_n + (size_t)r + 1 > red_cap) {
            size_t c = red_cap ? red_cap * 2 : 65536;
            char *b = realloc(red_buf, c);
            if (!b) {
                red_sin_memoria = 1;
                return;
            }
            red_buf = b, red_cap = c;
        }
        memcpy(red_buf + red_n, tmp, (size_t)r);
        red_n += (size_t)r;
        return;
    }
    if (r < 0 && errno == EINTR) return;
    close(red_fd);
    red_fd = -1;
    int st = 0;
    while (waitpid(red_pid, &st, 0) < 0 && errno == EINTR) {
    }
    red_pid = -1;
    if (!red_buf || red_sin_memoria) {
        red_sin_memoria = 0;
        if (red_listo) red_listo(-1, NULL, 0);
        return;
    }
    red_buf[red_n] = 0;
    char *nl = strrchr(red_buf, '\n');
    int codigo = nl ? atoi(nl + 1) : 0;
    if (nl) *nl = 0, red_n = (size_t)(nl - red_buf);
    /* curl falló (sin red, DNS, TLS, no está): -1; si no, el código HTTP */
    int estado = WIFEXITED(st) && WEXITSTATUS(st) == 0 && codigo > 0 ? codigo : -1;
    if (red_listo) red_listo(estado, red_buf, red_n);
}

/* ---------- bucle ---------- */

int plat_esperar(int max_ms)
{
    struct wl_display *d = wl_dpy();
    /* sd-bus puede tener mensajes ya leídos en su búfer: sin esto el poll no despertaría por ellos */
    portal_procesar();
    while (wl_display_prepare_read(d) != 0)
        if (wl_display_dispatch_pending(d) < 0) return -1;
    short ev_wl = POLLIN;
    if (wl_display_flush(d) < 0) {
        if (errno != EAGAIN) {
            wl_display_cancel_read(d);
            return -1;
        }
        ev_wl |= POLLOUT; /* socket lleno: despertar cuando se pueda seguir mandando */
    }
    enum { F_WL, F_TRAY, F_PORTAL, F_HIJO, F_RED, F_VIGIA, F_TIMERS, F_TECLAS = F_TIMERS + MAX_TIMERS };
    struct pollfd pf[F_TECLAS + 16];
    pf[F_WL] = (struct pollfd){wl_display_get_fd(d), ev_wl, 0};
    pf[F_TRAY] = (struct pollfd){tray_fd(), tray_eventos(), 0}; /* fd < 0: poll lo ignora */
    pf[F_PORTAL] = (struct pollfd){portal_fd(), portal_eventos(), 0};
    pf[F_HIJO] = (struct pollfd){hijo_fd, POLLIN, 0};
    pf[F_RED] = (struct pollfd){red_fd, POLLIN, 0};
    pf[F_VIGIA] = (struct pollfd){vigia, POLLIN, 0};
    for (int i = 0; i < MAX_TIMERS; i++) pf[F_TIMERS + i] = (struct pollfd){timers[i] - 1, POLLIN, 0};
    for (int i = 0; i < nteclados; i++) pf[F_TECLAS + i] = (struct pollfd){teclados[i], POLLIN, 0};
    int r = poll(pf, (nfds_t)(F_TECLAS + nteclados), max_ms);
    if (r < 0) {
        wl_display_cancel_read(d);
        return errno == EINTR && salir ? PLAT_SALIR : 0;
    }
    if (r > 0 && (pf[F_WL].revents & (POLLIN | POLLERR | POLLHUP | POLLOUT))) {
        if (wl_display_read_events(d) < 0) return -1;
    } else {
        wl_display_cancel_read(d);
    }
    if (wl_display_dispatch_pending(d) < 0 || (pf[F_WL].revents & (POLLERR | POLLHUP))) return -1;
    int res = salir ? PLAT_SALIR : 0;
    if (r <= 0) return res;
    if (pf[F_TRAY].revents) tray_procesar();
    if (pf[F_PORTAL].revents) portal_procesar();
    if (pf[F_HIJO].revents && hijo_fd >= 0) leer_hijo();
    if (pf[F_RED].revents && red_fd >= 0) leer_red();
    for (int i = 0; i < nteclados; i++) {
        if (pf[F_TECLAS + i].revents & POLLIN) tecla_leer(teclados[i]);
        if (pf[F_TECLAS + i].revents & (POLLERR | POLLHUP | POLLNVAL)) { /* teclado desenchufado */
            close(teclados[i]);
            teclados[i] = -1;
            tecla_soltar();
        }
    }
    if (pf[F_VIGIA].revents & POLLIN) { /* ¿apareció un dispositivo? reabrir todos, una sola vez */
        char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
        ssize_t n;
        int nuevo = 0;
        while ((n = read(vigia, buf, sizeof buf)) > 0)
            for (char *p = buf; p < buf + n; p += sizeof(struct inotify_event) + ((struct inotify_event *)p)->len) {
                const struct inotify_event *ev = (const struct inotify_event *)p;
                if (ev->len && !strncmp(ev->name, "event", 5)) nuevo = 1;
            }
        if (nuevo) abrir_teclados();
    }
    for (int i = 0; i < MAX_TIMERS; i++)
        if (pf[F_TIMERS + i].revents & POLLIN) {
            uint64_t n;
            if (read(timers[i] - 1, &n, sizeof n) > 0) res |= 1 << i;
        }
    return res;
}

/* ---------- elegir archivo: xdg-desktop-portal ---------- */

int plat_elegir_archivo(const char *titulo, const char *filtro_nombre, const char *patron,
                        void (*listo)(const char *, const char *), char *err, size_t cap)
{
    return portal_abrir(titulo, filtro_nombre, patron, listo, err, cap);
}

void plat_elegir_cerrar(void) { portal_cerrar(); }

/* ---------- portapapeles: wl-clipboard (sin tocar la conexión Wayland propia) ---------- */

int plat_copiar(const char *t)
{
    int fd[2];
    if (pipe(fd)) return -1;
    pid_t pid = fork();
    if (pid == 0) {
        dup2(fd[0], 0);
        close(fd[0]);
        close(fd[1]);
        execlp("wl-copy", "wl-copy", (char *)NULL);
        _exit(127);
    }
    close(fd[0]);
    if (pid > 0) {
        ssize_t w = write(fd[1], t, strlen(t)); /* entra en el buffer del pipe: no se traba */
        (void)w;
    }
    close(fd[1]);
    int st = 0;
    if (pid > 0)
        while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
        } /* wl-copy se va a segundo plano enseguida */
    if (pid < 0 || !WIFEXITED(st) || WEXITSTATUS(st)) {
        fprintf(stderr, "portapapeles: no pude correr wl-copy (¿está instalado wl-clipboard?)\n");
        return -1;
    }
    return 0;
}

size_t plat_pegar(char *buf, size_t cap)
{
    int p[2];
    if (!cap || pipe2(p, O_CLOEXEC) < 0) return 0;
    pid_t pid = fork();
    if (pid < 0) {
        close(p[0]);
        close(p[1]);
        return 0;
    }
    if (pid == 0) {
        dup2(p[1], 1);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, 2);
            close(devnull);
        }
        execlp("wl-paste", "wl-paste", "-n", (char *)NULL);
        _exit(127);
    }
    close(p[1]);
    size_t n = 0;
    /* Como mucho 1 s: si el dueño del portapapeles no contesta, la ventana no se congela. */
    struct pollfd pf = {p[0], POLLIN, 0};
    int vencido = 0;
    while (n < cap) {
        int pr = poll(&pf, 1, 1000);
        if (pr < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (pr == 0) {
            vencido = 1;
            break;
        }
        ssize_t r = read(p[0], buf + n, cap - n);
        if (r == 0) break;
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        n += (size_t)r;
    }
    int lleno = n >= cap;
    close(p[0]);
    if (vencido || lleno) kill(pid, SIGKILL); /* solo matar si se colgó o llenó el buffer */
    int st = 0;
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {
    }
    if (vencido || (!lleno && (!WIFEXITED(st) || WEXITSTATUS(st) != 0))) return 0;
    return n;
}
