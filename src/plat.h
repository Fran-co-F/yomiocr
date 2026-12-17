// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Lo que depende del sistema. El resto del programa (OCR, diccionarios, búsqueda, dibujo, Anki,
 * la lógica del popup y de la configuración) es C portable y solo habla con esto.
 *
 *   Linux (Hyprland): src/linux/  Wayland + EGL, screencopy, IPC de Hyprland, evdev, sd-bus.
 *   Windows:          src/win/    Win32 + EGL (ANGLE), Desktop Duplication.
 *
 * Todo corre en un solo hilo: los callbacks (entrada, timers, procesos, selector de archivos) se
 * llaman desde plat_esperar().
 */
#ifndef PLAT_H
#define PLAT_H
#include <stddef.h>
#include <stdint.h>

#include "imagen.h"

/* ---------- arranque y bucle ---------- */

typedef struct Sup Sup;

/* Lo que el programa quiere saber del mouse y del teclado sobre sus superficies. */
typedef struct {
    void (*enter)(Sup *s, double x, double y); /* x, y: píxeles lógicos dentro de la superficie */
    void (*leave)(Sup *s);
    void (*motion)(Sup *s, double x, double y);
    void (*button)(Sup *s, uint32_t boton, int apretado); /* BOTON_IZQ... */
    void (*axis)(Sup *s, double v);                       /* rueda: ~10-15 por clic, + hacia abajo */
    void (*tecla)(Sup *s, uint32_t tecla, const char *utf8); /* solo ventanas normales; TECLA_... */
} PlatEntrada;

#define BOTON_IZQ 0x110 /* el mismo número que BTN_LEFT de Linux */

/* Teclas: los mismos valores que los keysyms de X/xkb; las letras, en ASCII. */
#define TECLA_BORRAR 0xff08
#define TECLA_TAB 0xff09
#define TECLA_ENTER 0xff0d
#define TECLA_ESC 0xff1b
#define TECLA_ENTER_NUM 0xff8d

/* Conecta con el sistema de ventanas y prepara GL. 0 si salió bien. */
int plat_iniciar(const PlatEntrada *e);
/* Espera eventos (como mucho max_ms; -1 = sin límite) y los reparte a los callbacks. Devuelve la
 * máscara de timers que vencieron (bit id), PLAT_SALIR si pidieron cerrar (Ctrl+C, señal), o -1 si
 * se cortó la conexión con el compositor. */
int plat_esperar(int max_ms);
#define PLAT_SALIR (1 << 30)
/* Manda ya lo pendiente al compositor (antes de algo que tarda, para que se vea el estado). */
void plat_vaciar(void);
/* Espera a que el compositor haya procesado todo lo mandado (que el popup ya no esté al capturar). */
void plat_sincronizar(void);
/* Si la conexión se cayó, explica por qué. */
void plat_explicar_error(void);
/* Timer id (0-15): cada periodo_ms (0 = una vez), el primero a primera_ms. primera_ms 0 lo apaga. */
void plat_timer(int id, int primera_ms, int periodo_ms);
double plat_ms(void); /* reloj monótono, en ms */

/* ---------- superficies ---------- */

typedef struct SupPlat SupPlat;
struct Sup {
    int w, h;       /* tamaño lógico */
    int bw, bh;     /* tamaño del buffer en píxeles reales (= lógico × escala) */
    double escala;
    int configurado; /* ya se puede dibujar */
    int cerrada;     /* ventana: el usuario apretó cerrar */
    int blur;        /* radio (lógico) de las esquinas a difuminar detrás; 0 = sin blur */
    int recibe;      /* lo último que pidió sup_input (se aplica también al crearla) */
    void (*pintar)(Sup *);    /* dibuja con GL; después se presenta solo */
    void (*refrescar)(Sup *); /* opcional: se llama en vez de pintar al cambiar tamaño o escala */
    SupPlat *p;               /* lo del sistema */
};

typedef struct {
    char nombre[32];
    int x, y;      /* posición en el escritorio, en píxeles lógicos */
    int w, h;      /* resolución física */
    double escala;
    int transform; /* 0 = sin rotar ni espejar */
} Monitor;

/* Popup: encima de todo, sin foco, en el monitor m. x, y: esquina, lógica y relativa al monitor.
 * La primera vez lo crea; después lo mueve y cambia de tamaño (y lo redibuja). */
void sup_popup(Sup *s, const Monitor *m, int x, int y, int w, int h);
/* Deja listo un popup para el monitor m sin mostrarlo (se llama al apretar, así crearlo no se
 * suma a la búsqueda). */
void sup_preparar(Sup *s, const Monitor *m);
/* Saca el popup de la pantalla pero lo guarda para la próxima vez; sup_destruir lo suelta. */
void sup_ocultar(Sup *s);
/* Ventana normal de tamaño fijo w × h lógicos (la de configuración). */
void sup_ventana(Sup *s, const char *titulo, int w, int h);
void sup_destruir(Sup *s);
void sup_pintar(Sup *s);
void sup_input(Sup *s, int recibe); /* 0: el mouse la atraviesa; 1: la superficie entera recibe */
/* El compositor difumina lo de atrás (Sup.blur); si no, el programa lo hace con la captura. */
int plat_blur_compositor(void);
/* Las superficies pueden ser translúcidas píxel a píxel (en Windows, sin DirectComposition no). */
int plat_transparencia(void);
void plat_cursor_forma(int forma);  /* 0 flecha, 1 mano (botón), 2 texto */
int plat_ctrl(void);                /* Control apretado (atajos en la ventana de configuración) */

/* ---------- pantalla ---------- */

int plat_cursor(int *x, int *y);               /* lógico, en el escritorio. 0 si salió bien */
int plat_monitor_en(int x, int y, Monitor *m); /* el monitor que contiene ese punto */
/* La zona (x, y, w, h) del monitor (lógica, relativa al monitor) en resolución física. Con w <= 0,
 * el monitor entero. 0 si salió bien. */
int capturar(const Monitor *m, int x, int y, int w, int h, Imagen *im);
/* El monitor entero, pero a RGB solo la zona (x, y, w, h en píxeles físicos): el resto queda
 * guardado y capturar_entera() lo convierte recién si hace falta (la imagen de Anki). La zona se
 * recorta a lo que entre en el monitor. 0 si salió bien. */
int capturar_diferida(const Monitor *m, int x, int y, int w, int h, Imagen *zona);
int capturar_entera(Imagen *im); /* la última captura diferida, entera; -1 si no hay */
void capturar_liberar(void);     /* suelta los buffers que se guardan entre capturas */

/* ---------- la tecla para buscar, global (aunque el foco esté en un juego) ---------- */

/* Cuál: Shift (por defecto), Ctrl, Alt o un botón lateral del mouse. Se puede cambiar en cualquier
 * momento, antes o después de plat_shift_iniciar. */
enum { BUSCAR_SHIFT, BUSCAR_CTRL, BUSCAR_ALT, BUSCAR_RATON_ATRAS, BUSCAR_RATON_ADELANTE };
void plat_tecla_buscar(int cual);
int plat_shift_iniciar(int verbose); /* 0 si hay alguna forma de leerla */
int plat_shift(void);                /* la tecla elegida está apretada */

/* ---------- bandeja ---------- */

enum { TRAY_CONFIG = 1, TRAY_PAUSA = 2, TRAY_SALIR = 4, TRAY_ACTUALIZAR = 8 };
struct Fuente;
int tray_iniciar(struct Fuente *f, void (*accion)(int que)); /* 0 si se pudo */
void tray_pausado(int si);
void tray_ayuda(const char *texto); /* lo que dice al pasarle el mouse ("Mantené Ctrl sobre...") */
void tray_cerrar(void);
/* El ítem TRAY_ACTUALIZAR del menú, con esa etiqueta ("Actualizar a 0.3.0"); NULL lo saca. */
void tray_actualizacion(const char *etiqueta);
/* Un aviso del sistema (globo de la bandeja en Windows, notify-send en Linux). En Windows, el clic
 * en el globo hace lo mismo que el ítem de actualizar, si está. */
void tray_aviso(const char *titulo, const char *texto);

/* ---------- elegir un archivo (diálogo del sistema) ---------- */

/* Abre el selector; listo(ruta, NULL) al elegir, listo(NULL, motivo) si falla, nada si se cancela.
 * 0 si se abrió; si no, el motivo queda en err. */
int plat_elegir_archivo(const char *titulo, const char *filtro_nombre, const char *patron,
                        void (*listo)(const char *ruta, const char *err), char *err, size_t cap);
void plat_elegir_cerrar(void);

/* ---------- procesos ---------- */

/* Lanza argv con la salida (stdout + stderr) a salida() y avisa fin(código) al terminar (127: no
 * se encontró el programa). Uno a la vez. 0 si arrancó. */
int plat_proceso(const char *const argv[], void (*salida)(const char *datos, size_t n), void (*fin)(int codigo));
void plat_proceso_matar(void);    /* sin llamar a fin */
void plat_lanzar(const char *const argv[]); /* suelto: no se espera ni se lee */
const char *plat_ejecutable(void);          /* la ruta de este programa */
void plat_abrir_url(const char *url);       /* en el navegador */
#ifdef _WIN32
#define PLAT_PYTHON "python"
#else
#define PLAT_PYTHON "python3"
#endif

/* ---------- portapapeles ---------- */

int plat_copiar(const char *texto);           /* 0 si salió bien */
size_t plat_pegar(char *buf, size_t cap);      /* bytes leídos (sin terminar en 0) */

/* ---------- archivos ---------- */

const char *plat_home(void);       /* HOME / USERPROFILE */
const char *plat_dir_config(void); /* ~/.config (XDG_CONFIG_HOME) / %APPDATA% */
const char *plat_dir_datos(void);  /* ~/.local/share (XDG_DATA_HOME) / %LOCALAPPDATA% */
int plat_una_instancia(const char *nombre); /* 0 si somos la única; dura lo que el proceso */
void plat_soltar_instancia(void);           /* suelta la de "yomiocr" antes de tiempo (para el instalador) */
const char *plat_dir_temp(void);            /* para bajar archivos de paso */
const void *plat_mapear(const char *ruta, size_t *tam); /* solo lectura; NULL si no se pudo */
void plat_desmapear(const void *p, size_t tam);
int plat_mkdir(const char *ruta);
int plat_renombrar(const char *de, const char *a); /* reemplazando a si existe (atómico donde se pueda) */
/* La fuente para un patrón ("Noto Sans CJK JP") o una ruta a un .ttf/.otf/.ttc. 0 si hay. */
int plat_fuente(const char *patron, char *ruta, size_t cap, int *indice);

/* ---------- red: lo justo para AnkiConnect (TCP a una IP local) ---------- */

/* Conecta a ip:puerto (IPv4 numérica) con ese tope para conectar, mandar y recibir. Devuelve el
 * socket, -1 si no hay nadie escuchando o -2 si la dirección no es válida. */
long long plat_tcp_conectar(const char *ip, int puerto, int tope_ms);
int plat_tcp_enviar(long long s, const void *datos, size_t n); /* 0 si salió todo */
/* Bytes recibidos, 0 al cerrar la otra punta, -1 error, -2 si venció el tope. */
long plat_tcp_recibir(long long s, void *buf, size_t cap);
void plat_tcp_cerrar(long long s);
long long plat_mtime_ns(const char *ruta); /* 0 si no existe */
/* ---------- HTTPS: lo justo para el actualizador ---------- */
/* GET a url (siguiendo redirecciones), en segundo plano. Con archivo, el cuerpo va ahí; si no, a
 * memoria. listo(estado, datos, n) desde plat_esperar: estado es el código HTTP (200 = bien) o -1 si
 * no hubo conexión; datos (solo sin archivo) termina en 0. Una a la vez: -1 si hay otra en curso. */
int plat_https(const char *url, const char *archivo, void (*listo)(int estado, const char *datos, size_t n));
#endif
