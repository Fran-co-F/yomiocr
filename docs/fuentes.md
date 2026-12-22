# Fuentes de juego

Una *fuente de juego* es un módulo que le pide a un juego abierto la línea que está mostrando, la voz de
esa línea y una captura limpia de la pantalla. yomiocr la usa al agregar una nota a Anki:

1. La búsqueda sigue siendo por OCR: la palabra sale de lo que hay bajo el mouse.
2. Al apretar «＋ Anki», yomiocr prueba las fuentes (ajuste `fuente`: `auto` las prueba todas en orden,
   `no` ninguna, o el id de una). La primera que responde da la línea.
3. Si la palabra encontrada por OCR está en esa línea, la oración de la nota es la línea del juego (con
   la palabra en negrita), la imagen «de la pantalla» es la captura del juego y la voz va a
   `campo_audio` como `[sound:yomipop_v_….wav]`. Si no está (el mouse estaba sobre otra cosa: el
   historial, otra ventana), la nota se arma con el OCR como siempre.

Todo es por pedido y sincrónico: no hay conexiones abiertas ni hilos. Un juego que no está abierto
rechaza la conexión en el acto, así que probar fuentes no demora la nota.

## Fuentes que hay

| id | Juego / motor | Cómo habla |
|---|---|---|
| `ccrt` | [ccrt](https://github.com/Fran-co-F/ccrt) (CROSS†CHANNEL) | WebSocket `ws://127.0.0.1:6677/ccrt`, JSON ([protocolo](https://github.com/Fran-co-F/ccrt/blob/main/docs/protocolo.md)) |

## Sumar un motor

1. Un archivo `src/juego_<motor>.c` que defina un `FuenteJuego` (ver `src/juego.h`):

   ```c
   static int pedir(JuegoDatos *d, int audio, int imagen, char *err, size_t cap)
   {
       /* llenar d->texto (UTF-8, sin saltos de línea) y, si hay, d->hablante;
        * con audio: d->audio = ruta a un archivo de sonido (WAV, MP3, OGG...);
        * con imagen: d->imagen = ruta a un PNG o JPEG con la pantalla del juego.
        * 0 si el juego respondió; -1 y el motivo en err si no. */
   }
   const FuenteJuego juego_motor = {"motor", "Nombre para mostrar", pedir};
   ```

2. Declararlo y sumarlo a la lista de `src/juego.c`, agregarlo a `OBJS` en el `Makefile` y a los valores
   del ajuste `fuente` en `src/ajustes.c`.
3. Probarlo con el juego abierto: `make test-juego` (imprime largos y rutas, no el texto).

Para hablar con el juego hay un cliente WebSocket mínimo (`src/ws.h`) y sockets TCP (`plat_tcp_*` en
`src/plat.h`), en Linux, Windows y Android. Un motor puede usar otra cosa (un archivo, un pipe) mientras
`pedir` no tarde más de un par de segundos: corre en el hilo del popup.

Ideas para motores que no tienen un servidor así: un texthooker (Textractor, LunaHook) da la línea;
la voz y la captura dependen de cada motor.
