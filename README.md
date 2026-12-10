# yomipop / yomiocr

Diccionario popup japonés en C para Hyprland, sin toolkit: Wayland directo (wlr-layer-shell,
xdg-shell, fractional-scale-v1, viewporter, cursor-shape-v1), EGL + GLES2, HarfBuzz + FreeType con
atlas de glifos propio y bandeja del sistema por D-Bus (`StatusNotifierItem` + `dbusmenu`).

- **`yomiocr`**: estilo meikipop. Queda en la bandeja del sistema (ícono `読`). Mantené **Shift**
  sobre texto en pantalla → captura (`grim`), OCR con los modelos de meikiocr en onnxruntime, popup
  al lado de la palabra. Al **soltar Shift** el popup queda fijo y clickeable: «＋ Anki» agrega la
  nota, «✓ Anki» abre las que ya tenés, la rueda pasa entradas. Se cierra al salir del popup o al
  alejar el mouse.
- **`yomipop`**: el primer prototipo; barra con la línea que llega por stdin.

## Armar e instalar

    make
    make install    # instala en ~/.local (bin, datos, .desktop, ícono y libonnxruntime)

Si todavía no tenés los modelos descargados (por meikipop en `~/.cache/huggingface/hub`):

    make modelos    # los baja a ~/.local/share/yomiocr/modelos/

Para regenerar el índice de diccionario desde un ZIP de Jitendex:

    python3 tools/importar.py data/jitendex.ydx "~/meikipop-rs/[Bilingual] Jitendex (Recommended).zip"

`onnxruntime`: si está instalado en el sistema (`sudo pacman -S onnxruntime-cpu`) se usa ese; si no,
el enlazado en `third_party/onnxruntime/lib/` (el header de la API en C, v1.27, está en
`third_party/onnxruntime/`), que `make install` copia a `~/.local/lib/yomiocr/`.

Para desinstalar: `make uninstall`.

## Usar

    yomiocr            # queda en la bandeja; -v muestra tiempos de captura, OCR y búsqueda
    yomiocr -c         # ventana de configuración (Popup y Anki; ~/.config/yomiocr/config.ini)
    yomiocr -t captura.ppm:x,y   # prueba sin Hyprland: imagen como captura, (x,y) como mouse

- **Bandeja del sistema**: clic izquierdo abre la configuración, clic del medio pausa/reanuda, clic
  derecho abre el menú (*Configuración…*, *Pausar / Reanudar*, *Salir*).
- **Atajo global de Hyprland**: registra `yomiocr:buscar` (con evdev de respaldo). En `keybinds.lua`:
  ```lua
  hl.bind("Shift_L", hl.dsp.global("yomiocr:buscar"), { non_consuming = true, ignore_mods = true })
  ```
- **Modelos bajo demanda**: los modelos de OCR se cargan al primer Shift y se descargan tras unos
  minutos sin uso (configurable en `yomiocr -c`).
- **Anki**: toda la configuración de AnkiConnect (URL, mazo, tipo de nota, campos, modo de imagen,
  etiquetas, duplicados) se edita desde la pestaña *Anki* de `yomiocr -c` (la primera vez importa
  automáticamente `[Anki]` desde `~/.config/meikipop/config.ini` si existe). Si Anki falla, el
  motivo aparece arriba del popup.

## Recorrido del código (en orden de lectura)

| Archivo | Líneas | Qué hace |
|---|---|---|
| `src/ocrpop.c` | 842 | programa principal: estados (escaneando / fijo), hit test, popup, Anki, bucle con `poll` |
| `src/tray.c` | 374 | bandeja del sistema (`StatusNotifierItem` + `com.canonical.dbusmenu` vía `sd-bus`) |
| `src/ajustes.c` | 580 | `config.ini` propio + ventana de configuración (`xdg-shell`, pestañas Popup y Anki) |
| `src/anki.c` | 472 | cliente HTTP a mano para AnkiConnect, JSON, JPEG en memoria, base64, validación |
| `src/wl.c` | 489 | Wayland + EGL: layer-shell, xdg-shell, escala fraccional, puntero, `cursor-shape-v1`, teclado `xkbcommon` |
| `src/texto.c` | 455 | HarfBuzz, corte de líneas, atlas FreeType, shaders de texto y rectángulos (SDF), ícono de bandeja |
| `src/ocr.c` | 302 | onnxruntime: preproceso (bilineal, BGR, NCHW), detección, reconocimiento, supresión de solapamientos |
| `src/deconj.c` | 165 | deconjugación (puerto de meikipop, mismo `deconjugator.json`) |
| `src/hypr.c` | 101 | socket IPC de Hyprland: cursor y monitores (incluye monitores rotados) |
| `src/buscar.c` | 93 | coincidencia más larga + filtro gramatical + orden |
| `src/dic.c` | 70 | índice `.ydx` mapeado en memoria, búsqueda binaria |
| `src/tecla.c` | 59 | Shift leído del kernel por evdev (respaldo) |
| `src/captura.c` | 54 | `grim -t ppm` por un pipe a un buffer RGB |

Costo en reposo: nada (`poll` bloqueado, sin hilos girando). Por consulta: detección ~20 ms + ~10 ms
por línea reconocida (solo la del mouse) + búsqueda < 1 ms.

Nota Mesa: el atlas se crea con un buffer en ceros; con `NULL` el primer upload no se veía.
