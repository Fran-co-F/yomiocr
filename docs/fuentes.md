# Fuentes de juego

Una *fuente de juego* es un módulo que le pide a un juego abierto la línea donde está una palabra (la que
muestra o una de su historial), la voz de esa línea y una captura limpia de la pantalla en ese momento.
yomiocr la usa al agregar una nota a Anki:

1. La búsqueda sigue siendo por OCR: la palabra sale de lo que hay bajo el mouse.
2. Al apretar «＋ Anki», yomiocr prueba las fuentes (ajuste `fuente`: `auto` las prueba todas en orden,
   `no` ninguna, o el id de una). La primera que responde da la línea.
3. yomiocr le pasa la palabra que encontró el OCR y lo que el OCR leyó a los costados; el juego busca
   esa palabra en la línea en pantalla y en su historial y elige la línea donde más contexto coincide.
   Así se puede minar también desde el historial (backlog) del juego.
4. Si la encuentra, la oración de la nota es esa línea (con la palabra en negrita), la imagen «de la
   pantalla» es la captura del juego en ese momento y la voz va a `campo_audio` como
   `[sound:yomipop_v_….wav]`. Si no está (el mouse estaba sobre otra ventana), la nota se arma con el
   OCR como siempre.

Al fijar el popup, arriba dice de dónde va a salir la nota («ccrt: oración, voz y captura del juego»,
«… del historial (3 páginas atrás)» o «la palabra no está en el juego, va el OCR»). En la configuración,
pestaña Anki, debajo de «Probar Anki», qué juegos están abiertos.

Todo viaja como texto (JSON); la voz y la imagen son archivos locales que el juego escribe, y se pasa
solo la ruta.

Todo es por pedido y sincrónico: no hay conexiones abiertas ni hilos. Un juego que no está abierto
rechaza la conexión en el acto, así que probar fuentes no demora la nota.

## Fuentes que hay

| id | Juego / motor | Cómo habla |
|---|---|---|
| `ccrt` | [ccrt](https://github.com/Fran-co-F/ccrt) (CROSS†CHANNEL) | WebSocket `ws://127.0.0.1:6677/ccrt`, JSON ([protocolo](https://github.com/Fran-co-F/ccrt/blob/main/docs/protocolo.md)) |

## Sumar un motor

1. Un archivo `src/juego_<motor>.c` que defina un `FuenteJuego` (ver `src/juego.h`):

   ```c
   static int pedir(JuegoDatos *d, const JuegoPedido *q, char *err, size_t cap)
   {
       /* con q->texto: la línea que contiene esa palabra (q->antes y q->despues son el contexto del
        * OCR, para elegir entre varias); sin q->texto: la línea en pantalla. Llenar d->texto (UTF-8,
        * sin saltos de línea), d->atras (0 = en pantalla) y, si hay, d->hablante;
        * con q->audio: d->audio = ruta a un archivo de sonido (WAV, MP3, OGG...);
        * con q->imagen: d->imagen = ruta a un PNG o JPEG con la pantalla en esa línea.
        * 0 si la encontró; -1 si el juego no está abierto; -2 si está pero no tiene la palabra. */
   }
   const FuenteJuego juego_motor = {"motor", "Nombre para mostrar", pedir};
   ```

2. Declararlo y sumarlo a la lista de `src/juego.c`, agregarlo a `OBJS` en el `Makefile` y a los valores
   del ajuste `fuente` en `src/ajustes.c`.
3. Probarlo con el juego abierto: `make test-juego`, o `build/test_juego <id> <palabra> [antes] [después]`
   para buscar una palabra (imprime largos y rutas, no el texto).

Para hablar con el juego hay un cliente WebSocket mínimo (`src/ws.h`) y sockets TCP (`plat_tcp_*` en
`src/plat.h`), en Linux, Windows y Android. Un motor puede usar otra cosa (un archivo, un pipe) mientras
`pedir` no tarde más de un par de segundos: corre en el hilo del popup.

Ideas para motores que no tienen un servidor así: un texthooker (Textractor, LunaHook) da la línea;
la voz y la captura dependen de cada motor.
