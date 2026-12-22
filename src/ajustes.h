// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Ajustes de yomiocr: ~/.config/yomiocr/config.ini (clave = valor) y la ventana para editarlos.
 * La primera vez, la parte de Anki se importa de ~/.config/meikipop/config.ini.
 */
#ifndef AJUSTES_H
#define AJUSTES_H

typedef struct {
    /* popup */
    char tecla[16];           /* la que se mantiene para buscar: shift, ctrl, alt, raton_atras, raton_adelante */
    int px_titulo, px_glosa;  /* tamaños de letra */
    int ancho, alto_max;      /* píxeles lógicos */
    int max_resultados;
    int descargar_min;        /* minutos sin buscar hasta descargar los modelos (0 = nunca: se cargan al arrancar) */
    char motor_ocr[16];       /* meikiocr o mida (mida + VOCR6, ver ocr_mida.c) */
    int ocr_gpu;              /* la detección en la GPU (plugin WebGPU de onnxruntime) */
    int hilos_ocr;            /* hilos de onnxruntime en la CPU (0 = auto: hasta 8) */
    char actualizar[16];      /* instalar (Windows, con el instalador: sola al arrancar), avisar o no */
    char zona[16];            /* "pantalla" o "AxB": zona lógica alrededor del mouse que se lee */
    char tema[16];            /* yomiocr, sistema (noctalia) o propio (ver tema.h) */
    int opacidad;             /* del fondo del popup, en % */
    int blur;                 /* pedirle al compositor que difumine lo que queda detrás */
    int resaltar;             /* marcar en pantalla la palabra encontrada, con el color de acento */
    int solo_apretada;        /* el popup se cierra al soltar la tecla (si no, queda fijo para Anki) */
    int cerrar_seg;           /* el popup fijo se cierra solo tras estos segundos si no entrás (0 = nunca) */
    int copiar_oracion;       /* al soltar la tecla, la oración (todo el párrafo) va al portapapeles */
    char color_fondo[16], color_texto[16], color_acento[16]; /* tema propio: "#rrggbb" */
    /* Anki */
    int anki;
    char anki_url[128], anki_clave[128], mazo[128], modelo[128]; /* anki_clave: apiKey de AnkiConnect (opcional) */
    char c_palabra[64], c_lectura[64], c_significado[64], c_oracion[64], c_imagen[64];
    char c_audio[64];         /* la voz de la línea, si la da una fuente de juego (juego.h) */
    char c_audio_palabra[64]; /* el audio de la palabra sola (como Yomitan), bajado de url_audio */
    char url_audio[256];      /* con {term} y {reading}, como las fuentes de audio de Yomitan; "" = no */
    char fuente[16];          /* fuentes de juego: auto (todas), no, o el id de una (ccrt) */
    char modo_imagen[16];     /* paragraph, fullscreen, both (los mismos valores que meikipop) */
    char etiquetas[128];
    int duplicados;           /* permitir notas repetidas */
    int alcance_mazo;         /* buscar repetidas solo en el mazo (1) o en toda la colección (0) */
} Ajustes;

extern Ajustes aj;

/* Lee el archivo si cambió desde la última vez (o lo crea). Devuelve 1 si hubo cambios. */
int ajustes_cargar(void);
int ajustes_guardar(void);
const char *ajustes_ruta(void);
/* aj.tecla como BUSCAR_... (plat.h), y su nombre para mostrar ("Shift", ...). */
int ajustes_tecla(void);
const char *ajustes_tecla_nombre(void);

/* La ventana de configuración (yomiocr -c). Bloquea hasta que se cierra. */
int ajustes_ventana(const char *fuente);
#endif
