# yomiocr

Diccionario popup japonés por OCR para **Hyprland**, escrito en C sin toolkit. Mantenés **Shift**
(u otra tecla que elijas) sobre texto japonés en cualquier parte de la pantalla (un juego, un video,
una imagen) y aparece la definición al lado de la palabra; al soltarla el popup queda fijo y podés
mandar la palabra a **Anki**. Es la idea de [meikipop](https://github.com/rtr46/meikipop), reescrita en C para Wayland.

- OCR local con los modelos de [meikiocr](https://github.com/rtr46/meikiocr) sobre onnxruntime:
  texto horizontal y vertical (縦書き).
- Diccionarios de Yomitan (probado con Jitendex), varios a la vez y con prioridad, que se agregan
  desde la configuración; deconjugación con las reglas de meikipop.
- Anki vía AnkiConnect: agrega notas con lectura, definiciones, oración e imagen, y avisa qué
  palabras del popup ya tenés (aunque estén guardadas en kana, con furigana o con HTML alrededor).
- Ventana de configuración con vista previa; colores propios o los de [noctalia](https://github.com/noctalia-dev/noctalia)
  (v5); fondo translúcido con blur del compositor.
- Liviano: en reposo no usa CPU; los modelos se cargan en la primera búsqueda y se descargan solos
  tras unos minutos sin uso.

> Estado: hecho para uso propio en Hyprland. Funciona, pero no está probado en otras máquinas;
> los reportes de errores son bienvenidos.

## Requisitos

- **Hyprland** (usa su socket IPC para el cursor y los monitores, y su protocolo de atajos globales).
- Bibliotecas: `wayland`, EGL/GLES2 (`libglvnd`/Mesa), `freetype2`, `harfbuzz`, `fontconfig`,
  `json-c`, `libxkbcommon`, `libsystemd` (bandeja por D-Bus), `libjpeg`, `libpng`; `wayland-scanner` para
  compilar.
- `python3` (para importar diccionarios) y `xdg-desktop-portal` con un backend que tenga selector
  de archivos (GTK, KDE...), para elegir el `.zip` desde la configuración.
- **onnxruntime** (API en C). En Arch: `pacman -S onnxruntime-cpu`. Si tu distribución no lo trae,
  poné `libonnxruntime.so.1` (de las [releases oficiales](https://github.com/microsoft/onnxruntime/releases)
  o de un venv de Python con `onnxruntime`) en `third_party/onnxruntime/lib/`.
- Una fuente con japonés (por ejemplo Noto Sans CJK).
- Opcional: `wl-clipboard` (Ctrl+V en los campos de la configuración y copiar la oración), `grim` (respaldo si el
  compositor no ofrece `wlr-screencopy`), Anki con
  [AnkiConnect](https://ankiweb.net/shared/info/2055492159).

En Arch:

    pacman -S wayland libglvnd freetype2 harfbuzz fontconfig json-c libxkbcommon systemd-libs \
              libjpeg-turbo libpng onnxruntime-cpu noto-fonts-cjk python

## Instalar

    make
    make modelos     # baja los modelos de OCR (no hace falta si ya usás meikipop)
    make install     # en ~/.local (PREFIX=... para otro lugar)

Después, en `yomiocr -c`, pestaña *Diccionarios*, «Agregar diccionario…» y elegí un diccionario de
Yomitan en `.zip` (por ejemplo [Jitendex](https://jitendex.org)). También se puede dejar uno
instalado desde la terminal con `make diccionario DIC=~/Descargas/jitendex-yomitan.zip` antes de
`make install`.

`make uninstall` lo saca. Si usás noctalia 5, `make install` también deja la plantilla de colores
(ver *Colores*).

Después, el atajo en Hyprland. yomiocr registra el atajo global `yomiocr:buscar`; hay que asociarlo a
Shift sin consumir la tecla:

```lua
-- hyprland.lua
hl.bind("Shift_L", hl.dsp.global("yomiocr:buscar"), { non_consuming = true, ignore_mods = true })
```

```ini
# hyprland.conf (formato clásico)
bindni = , Shift_L, global, yomiocr:buscar
```

Y que arranque con la sesión (`yomiocr` queda en la bandeja del sistema).

Si tenés animaciones de capas (`layersIn`, `fadeLayersIn`), conviene sacárselas al popup: si no,
entra con la animación (cientos de ms) y tarda más en verse que todo el OCR. El namespace de la
capa es `yomipop` (en `hyprland.conf`, la regla `no_anim` equivalente):

```lua
hl.layer_rule({ match = { namespace = "^yomipop$" }, no_anim = true })
```

## Usar

    yomiocr            # queda en la bandeja; -v muestra tiempos de captura, OCR y búsqueda
    yomiocr -c         # ventana de configuración (~/.config/yomiocr/config.ini)
    yomiocr -V         # la versión
    yomiocr -t captura.ppm:x,y   # prueba sin Hyprland: la imagen hace de pantalla, (x,y) de mouse

- **Tecla apretada**: el popup sigue al mouse. **Soltarla**: queda fijo; «＋ Anki» agrega la
  palabra, «✓ Anki» abre las notas que ya tenés, la rueda pasa entradas. Se cierra al alejar el
  mouse, o solo a los 4 s si no entrás al popup (para consultas rápidas sin tocar el mouse). Entrar
  lo frena; salir lo vuelve a poner. Se cambia en «Cerrar el popup fijo tras» (0 = nunca).
- **Tecla para buscar**: Shift por defecto; en la configuración se cambia por Ctrl, Alt o un botón
  lateral del mouse (útil si el juego usa Shift). Se lee por evdev o, en Windows, con un hook; el
  atajo de Hyprland es la tecla del bind, así que sin evdev hay que cambiarla también ahí.
- **Solo con la tecla apretada**: el popup se cierra al soltar la tecla en vez de quedar fijo. Para
  dejarlo fijo (y usar Anki), dos toques seguidos: apretar, soltar y volver a apretar enseguida
  (así fijado no se cierra solo).
- **Bandeja**: al pasarle el mouse dice qué tecla está elegida; clic izquierdo abre la configuración,
  clic del medio pausa, clic derecho abre el menú.
- **Zona que se lee**: por defecto el OCR mira 1280×720 alrededor del mouse (lee mejor la letra
  chica); para líneas muy largas conviene «toda la pantalla». Si la pantalla no cambió desde la
  búsqueda anterior, no se vuelve a detectar.
- **Diccionarios** (pestaña *Diccionarios*): agregar (selector de archivos del sistema por
  `xdg-desktop-portal`; la importación corre aparte, Jitendex tarda unos 15 s), activar o desactivar,
  ordenar (el de arriba aparece primero en el popup) y borrar. Como en Yomitan, cada palabra aparece
  una vez con las definiciones de todos los diccionarios que la traen, cada bloque con el nombre de
  su diccionario, y «+ Anki» las agrega todas. Las imágenes de los diccionarios (ilustraciones,
  orden de trazos, íconos dentro del texto; PNG y JPEG) se ven en el popup y se suben a Anki. Los de
  frecuencias (JPDB...) se muestran como etiqueta debajo de la palabra. Los cambios se toman en la
  próxima búsqueda. Los índices quedan en `~/.local/share/yomiocr/diccionarios/` (las imágenes en una
  carpeta `.img` al lado) y la lista en `~/.config/yomiocr/diccionarios.ini`. Los de kanji y de
  acento todavía no sirven.
- **Anki**: URL, clave (apiKey), mazo, tipo de nota, campos, imagen (la línea, la pantalla o las dos),
  etiquetas y repetidas, desde la pestaña *Anki*. «Campo: audio de la palabra» agrega la pronunciación de
  la palabra, como el botón de audio de Yomitan: por defecto de JapanesePod101 (la misma URL que Yomitan,
  con `{term}` y `{reading}`; se puede poner otra). AnkiConnect la baja; si no hay, la nota va sin ella. Si existe `~/.config/meikipop/config.ini`, la
  primera vez se importa su sección `[Anki]`. La oración que va a Anki se corta antes de los bloques
  de texto latino (romaji o traducciones pegadas al japonés). Los errores aparecen arriba del popup.
- **Juegos que hablan con yomiocr** (*fuentes de juego*, pestaña *Anki*): si el juego está abierto y la
  palabra está en una línea que mostró (en pantalla o en su historial, así que se puede minar desde el
  backlog), la oración sale exacta del juego (sin OCR), la imagen es una captura limpia de ese momento y
  la voz de la línea va al «Campo: voz» (`[sound:…]`). Si la palabra no está, se usa el OCR como siempre;
  arriba del popup fijo dice de dónde va a salir la nota. Hoy: [ccrt](https://github.com/Fran-co-F/ccrt) (CROSS†CHANNEL).
  Cada motor es un módulo chico; cómo sumar otro: [docs/fuentes.md](docs/fuentes.md).
- **Colores**: «yomiocr», «propio» (fondo, texto y acento) o «del sistema»: con noctalia 5,
  `make install` agrega la plantilla de usuario `~/.config/noctalia/yomiocr.toml`; noctalia escribe
  la paleta en `~/.config/yomiocr/noctalia.ini` con cada cambio de tema y yomiocr la toma sola.
- **Opacidad y blur**: con opacidad menor a 100 % el popup le pide blur al compositor por
  `ext-background-effect-v1` (no hacen falta reglas en Hyprland). Si el compositor no lo ofrece
  (y en Windows), lo hace yomiocr con la captura de la búsqueda: es una foto difuminada de lo que
  había atrás, así que no sigue lo que se mueva después.
- **Resaltar la palabra**: como la selección de Yomitan en el navegador, la palabra encontrada (la
  coincidencia más larga, conjugación incluida, aunque siga en el renglón de abajo) queda marcada en
  pantalla con el color de acento del tema. Es otra capa encima de todo que el mouse atraviesa, y se
  saca antes de cada captura, así que el OCR nunca la ve. En Windows hace falta DirectComposition
  (Windows 8 o más nuevo); sin eso no se muestra.
- **Pestaña OCR**: «Descargar los modelos sin uso tras» libera los modelos (unos 150 MB) cuando
  no se usan; la primera búsqueda después los vuelve a cargar (unos 300 ms). En «nunca» se cargan
  apenas arranca yomiocr, con una corrida de prueba, y ninguna búsqueda espera. «Hilos en la
  CPU»: «auto» usa hasta 8 (más no acelera); con un juego abierto pueden convenir menos.
- **Motor** (pestaña OCR): «meikiocr» (los modelos de meikipop) o «mida + VOCR6», el proveedor
  nuevo de meikipop: detector rtr46/mida y reconocedor VOCR6 de
  [vita-vn-ocr](https://github.com/bee-san/vita-vn-ocr). Se bajan con `make modelos-mida` (5 MB;
  si meikipop ya los bajó, los usa). Medido en 10 imágenes de prueba con texto conocido: error por
  carácter 0,4 % contra 4 % de meikiocr (en vertical, 1-2 % contra 18-26 %), y el doble de rápido
  (detección 8 ms contra 15, cada renglón 2 ms contra 6, carga 36 ms contra 230). Los pesos de
  VOCR6 son de **uso no comercial**: por eso no vienen con yomiocr ni son el motor por defecto.
- **OCR en la GPU** (experimental): con `make gpu` se baja el plugin WebGPU de onnxruntime (de
  Microsoft) y la opción «Detección en la GPU» corre la detección en la placa, por Vulkan (no hace
  falta ROCm ni CUDA); el reconocimiento queda en la CPU, donde es más rápido. Con estos modelos
  chicos gana poco (medido en una placa AMD de escritorio: mida, 7 ms contra 8; meikiocr, nada),
  la primera búsqueda compila los shaders y compite con el juego por la GPU. Si el plugin no está
  o no encuentra placa, sigue en la CPU.
- **Versiones nuevas** (pestaña OCR): yomiocr le pregunta a los
  [releases de GitHub](https://github.com/Fran-co-F/yomiocr/releases) si hay una versión más nueva,
  20 s después de arrancar y después cada 12 horas (un pedido a `api.github.com`; no manda nada más
  que la versión, en el User-Agent). Si hay, aparece «Actualizar a …» en el menú de la bandeja y un
  aviso (en Linux, con `notify-send`). En Windows, instalado con el instalador, «instalarlas solas»
  (por defecto) baja el instalador nuevo al arrancar, lo verifica contra el `SHA256SUMS.txt` del
  release y lo corre en silencio: yomiocr se cierra y vuelve a abrirse ya actualizado; «solo avisar»
  hace lo mismo recién al elegir «Actualizar». En Linux, o en Windows desde el `.zip`, solo avisa y
  el menú abre la página del release. «no buscar» lo apaga.
- **Copiar la oración al soltar la tecla**: al fijar el popup, la oración bajo el mouse va al
  portapapeles (con `wl-copy`). Si sigue en el renglón de abajo o empezó en el de arriba, se suman
  hasta un 。！？」 o hasta un renglón que empieza con 「『（【.

## Cómo está hecho

Todo es C11 sin toolkit: Wayland directo (`wlr-layer-shell`, `xdg-shell`, `wlr-screencopy`,
`fractional-scale-v1`, `viewporter`, `cursor-shape-v1`, `ext-background-effect-v1`, atajos globales de
Hyprland), EGL + GLES2 con texto propio (HarfBuzz + FreeType en un atlas), y la bandeja por D-Bus
(`StatusNotifierItem` + `dbusmenu`).

| Archivo | Qué hace |
|---|---|
| `src/plat.h` | todo lo que depende del sistema (ventanas, captura, mouse, la tecla para buscar, bandeja, procesos, rutas); el resto es C portable |
| `src/ocrpop.c` | programa principal: estados (escaneando / fijo), zona, caché, hit test, popup, Anki |
| `src/ajustes.c` | `config.ini` y la ventana de configuración con vista previa |
| `src/linux/wl.c` | Wayland + EGL: superficies, escala fraccional, puntero, teclado, blur del compositor |
| `src/anki.c` | cliente HTTP mínimo para AnkiConnect, JSON, JPEG, búsqueda de repetidas en un solo pedido |
| `src/juego.c`, `src/juego_*.c`, `src/ws.c` | fuentes de juego: línea, voz y captura que da el juego (un módulo por motor; cliente WebSocket mínimo) |
| `src/texto.c` | HarfBuzz, corte de líneas, atlas FreeType, shaders de texto y rectángulos (SDF) |
| `src/linux/tray.c` | bandeja del sistema por `sd-bus` |
| `src/ocr.c` | onnxruntime: preproceso, detección, reconocimiento horizontal y vertical (puerto de meikiocr) |
| `src/ocr_mida.c` | el otro motor: detector mida + reconocedores VOCR6 (puerto del proveedor de meikipop) |
| `src/linux/captura.c` | `wlr-screencopy` a memoria compartida; `grim` de respaldo |
| `src/tema.c` | colores a partir de una paleta con roles (Material / noctalia) |
| `src/diccionarios.c` | la lista de diccionarios (orden, activos) compartida por el popup y la configuración |
| `src/linux/portal.c` | selector de archivos por `xdg-desktop-portal` (D-Bus), sin toolkit |
| `src/deconj.c` | deconjugación (puerto de la de meikipop, mismo `deconjugator.json`) |
| `src/buscar.c`, `src/dic.c` | coincidencia más larga sobre índices `.ydx` mapeados en memoria, en varios diccionarios |
| `src/linux/hypr.c`, `src/linux/tecla.c` | IPC de Hyprland; la tecla por evdev (respaldo del atajo, o la única forma si no es Shift) |
| `src/linux/plat.c`, `src/linux/archivos.c`, `src/linux/fuentes.c` | bucle de eventos (`poll`), timers, procesos, portapapeles, rutas XDG, `mmap`, sockets, fontconfig |
| `src/win/` | el puerto a Windows (experimental): Win32 + EGL de ANGLE, Desktop Duplication, hook de teclado; ver abajo |
| `tools/importar.py` | convierte diccionarios de Yomitan al índice `.ydx` |
| `tools/ico.py` | arma el ícono de Windows (`.ico`) a partir de los PNG de `yomiocr.svg` |
| `src/main.c` | `yomipop`, el primer prototipo: popup para líneas que llegan por stdin (`make yomipop`) |

Por cada búsqueda (2560×1440, zona media): captura ~6 ms, detección ~25 ms (0 si la pantalla no
cambió), ~11 ms por línea reconocida (solo la del mouse) y búsqueda ~0,05 ms. Memoria: ~84 MB con
los modelos cargados, ~33 MB sin ellos.

## Windows (experimental)

En [Releases](https://github.com/Fran-co-F/yomiocr/releases) hay un instalador
(`yomiocr-…-setup.exe`) y un `.zip` portable para Windows 10/11 x64. Los dos traen los modelos y
Jitendex, así que anda apenas se abre: mantené Shift (o la tecla que elijas) sobre texto japonés.
El instalador no pide administrador (instala en `%LOCALAPPDATA%\Programs\yomiocr`), ofrece
arrancar con Windows y se desinstala desde Configuración → Aplicaciones; la config y los
diccionarios que agregues quedan. Desde la 0.3.0 se actualiza sola (ver «Versiones nuevas»).
Para importar otros diccionarios hace falta [Python 3](https://www.python.org/downloads/) en el
`PATH`. `yomiocr.exe -v` desde una consola muestra lo que hace (tiempos, captura, errores).

Para compilarlo: `make win-deps` baja las dependencias (paquetes de MSYS2 y onnxruntime para
Windows) a `third_party/win/`, y `make win` compila con mingw-w64 y arma `build/win/yomiocr/`: el
`.exe`, las DLLs, los datos, los modelos y sus licencias. `make win-instalador` arma el instalador
con [Inno Setup 6](https://jrsoftware.org/isinfo.php) (`src/win/yomiocr.iss`); sin Windows anda con
Wine: `make win-instalador ISCC="wine …/ISCC.exe"`.

Cambia solo `src/win/`; el OCR, los diccionarios, el popup y Anki son el mismo código:

- dibujo: EGL/GLES2 con [ANGLE](https://chromium.googlesource.com/angle/angle) sobre Direct3D 11.
  El popup se presenta por DirectComposition, con transparencia real; si no hay, sale opaco con
  las esquinas recortadas. El blur lo hace yomiocr desde la captura (ver «Opacidad y blur»).
- captura: DXGI Desktop Duplication (la imagen ya compuesta en la GPU; anda con juegos en
  pantalla completa sin bordes), con GDI de respaldo. El popup se excluye de la captura
  (`WDA_EXCLUDEFROMCAPTURE`).
- La tecla para buscar: hook de teclado (o de mouse) de bajo nivel. No ve las teclas si el foco
  está en un programa que corre como administrador, salvo que yomiocr también corra así.
- bandeja con `Shell_NotifyIcon`; config en `%APPDATA%\yomiocr`, diccionarios en `%LOCALAPPDATA%\yomiocr`;
  fuente: la pedida si está instalada; si no, Yu Gothic UI o Meiryo.

Probado en Wine (popup, configuración, Anki, importar diccionarios, instalador) y en una VM con
Windows 10; falta más uso con juegos de verdad: si algo no anda, abrí un issue con la salida de
`yomiocr.exe -v`.

## Android

La app de Android (`arm64-v8a`, Android 8+ / API 26+) usa el mismo núcleo en C compilado como
`libyomiocr.so` junto con `src/android/` y una interfaz mínima en `app/`. Es experimental; la APK está
en [Releases](https://github.com/Fran-co-F/yomiocr/releases) desde la 0.3.0:

- **captura:** `MediaProjection` en un servicio en primer plano (`foregroundServiceType="mediaProjection"`)
  con `ImageReader` bajo demanda. Las apps protegidas con `FLAG_SECURE` (bancos, algunos reproductores
  con DRM) se capturan en negro por restricción de Android.
- **popup y resaltado:** overlays (`TYPE_APPLICATION_OVERLAY`) dibujados con EGL/GLES2 sobre
  `SurfaceView` (`ANativeWindow`), ocultados automáticamente antes de capturar.
- **burbuja flotante (`読`):** arrastrala sobre el texto japonés y tocala para buscar ese punto, o
  mantenela apretada y deslizá para escanear en vivo; al soltar, el popup queda fijo (se puede
  desplazar con el dedo, tocar botones de Anki y cerrar tocando afuera).
- **Anki:** funciona con **AnkiConnect Android** en `http://127.0.0.1:8765`, configurable desde
  «Ajustes y Anki».
- **diccionarios y modelos:** los modelos de meikiocr se empaquetan en la APK (si fueron bajados con
  `make modelos`); los de «mida + VOCR6» no se empaquetan por su licencia no comercial, pero se pueden
  importar desde la app (al igual que cualquier diccionario `.ydx` generado con `tools/importar.py`).
  La APK de Releases trae Jitendex (CC BY-SA 4.0); si la compilás vos, va sin diccionario salvo que
  uses `INCLUIR_DIC=1`. Las licencias de lo que reparte están en `assets/licencias/`.
- **HyperOS / MIUI (Xiaomi/POCO/Redmi):** la app ofrece accesos directos para excluirla del ahorro de
  batería y habilitar «ventanas emergentes en segundo plano» e «inicio automático».

Para compilar la APK desde Linux:

```sh
make android-deps          # baja NDK r27d, SDK API 35, onnxruntime-android y compila dependencias en third_party/android/
make android-apk           # genera build/android/yomiocr.apk firmada con clave de debug local
make android-apk INCLUIR_DIC=1  # opcional: incluye también data/jitendex.ydx dentro de la APK
```

Para probar solo el núcleo por `adb shell` (`yomiocr -t imagen.ppm:x,y`), sigue disponible `make android`.

## Créditos

- [**meikipop**](https://github.com/rtr46/meikipop) (rtr46, GPL-3.0): la idea, el diseño de uso y la
  deconjugación; `data/deconjugator.json` viene de meikipop y `src/deconj.c` es un puerto de su
  `deconjugator.py`.
- [**meikiocr**](https://github.com/rtr46/meikiocr) (rtr46, Apache-2.0): los modelos de OCR y el
  preproceso que `src/ocr.c` reproduce.
- [**mida**](https://huggingface.co/rtr46/mida) (rtr46) y **VOCR6** de
  [vita-vn-ocr](https://github.com/bee-san/vita-vn-ocr) (GPL-3.0, pesos de uso no comercial): el
  motor «mida + VOCR6»; `src/ocr_mida.c` es un puerto del proveedor `mida_vocr6` de meikipop. Los
  modelos no se incluyen: los baja `make modelos-mida`.
- [**Jitendex**](https://jitendex.org) y el formato de diccionarios de [Yomitan](https://github.com/yomidevs/yomitan).
  En Linux el diccionario no se incluye: se genera con `make diccionario` desde el que descargues
  (respetá su licencia). La versión de Windows trae Jitendex convertido (CC BY-SA 4.0, basado en
  JMdict del EDRDG); las licencias de todo lo que trae están en `licencias/`.
- [**onnxruntime**](https://github.com/microsoft/onnxruntime) (MIT): el header de la API en C está en
  `third_party/onnxruntime/`.
- Los protocolos de `proto/` son de sus respectivos proyectos (wayland-protocols, wlr-protocols,
  hyprland-protocols) con sus licencias.

## Uso de IA

Este proyecto se escribió con ayuda de inteligencia artificial (Claude, de Anthropic): buena parte
del código fue generada por IA a partir de pedidos, pruebas y revisiones del autor.

## Licencia

[GPL-3.0-or-later](LICENSE). Incluye código derivado de meikipop (GPL-3.0).
