PKGS    = wayland-client wayland-egl egl glesv2 freetype2 harfbuzz fontconfig json-c xkbcommon libsystemd
CFLAGS ?= -O2 -g
CFLAGS += -std=gnu11 -Wall -Wextra -Wno-missing-field-initializers -Isrc -Ibuild $(shell pkg-config --cflags $(PKGS))
LDLIBS  = $(shell pkg-config --libs $(PKGS)) -ljpeg -lm

PREFIX ?= $(HOME)/.local
DATOS   = $(PREFIX)/share/yomiocr
CONFDIR = $(or $(XDG_CONFIG_HOME),$(HOME)/.config)
NOCTALIA = $(CONFDIR)/noctalia

# onnxruntime: la del sistema si está (Arch: pacman -S onnxruntime-cpu). Si no, poné
# libonnxruntime.so.1 (de https://github.com/microsoft/onnxruntime/releases, o la de un venv de
# Python con onnxruntime) en third_party/onnxruntime/lib/: «make install» la copia a
# $(PREFIX)/lib/yomiocr y el binario la busca ahí primero ($ORIGIN/../lib/yomiocr).
ifneq ($(wildcard /usr/include/onnxruntime/onnxruntime_c_api.h),)
ORT_CFLAGS = -I/usr/include/onnxruntime
ORT_LIBS   = -lonnxruntime
ORT_PROPIA =
else
ORT_DIR    = $(CURDIR)/third_party/onnxruntime/lib
ORT_CFLAGS = -Ithird_party/onnxruntime
ORT_LIBS   = -L$(ORT_DIR) -lonnxruntime -Wl,-rpath,'$$ORIGIN/../lib/yomiocr':$(ORT_DIR)
ORT_PROPIA = 1
endif

PROTOS  = wlr-layer-shell-unstable-v1 wlr-screencopy-unstable-v1 ext-background-effect-v1 xdg-shell fractional-scale-v1 viewporter hyprland-global-shortcuts-v1 \
          cursor-shape-v1 tablet-unstable-v2
PROTO_H = $(PROTOS:%=build/%-client-protocol.h)
PROTO_O = $(PROTOS:%=build/%-protocol.o)
OBJS    = ocrpop ajustes tema anki tray wl ocr imagen captura hypr tecla texto dic deconj buscar

all: yomiocr

yomiocr: $(OBJS:%=build/%.o) $(PROTO_O)
	$(CC) -o $@ $^ $(LDLIBS) $(ORT_LIBS)

# el primer prototipo (barra con la línea que llega por stdin); no se instala
yomipop: build/main.o build/texto.o build/dic.o build/deconj.o build/buscar.o $(PROTO_O)
	$(CC) -o $@ $^ $(LDLIBS)

build/%-client-protocol.h: proto/%.xml | build
	wayland-scanner client-header $< $@
build/%-protocol.c: proto/%.xml | build
	wayland-scanner private-code $< $@

build/ocr.o: src/ocr.c src/ocr.h src/imagen.h | build
	$(CC) $(CFLAGS) $(ORT_CFLAGS) -c -o $@ $<
build/%.o: src/%.c src/*.h $(PROTO_H) | build
	$(CC) $(CFLAGS) -c -o $@ $<
build/%.o: build/%.c
	$(CC) $(CFLAGS) -c -o $@ $<

build:
	mkdir -p build

# Los modelos de OCR (los mismos que usa meikipop; si ya está meikipop no hace falta).
HF = https://huggingface.co/rtr46
modelos:
	mkdir -p $(DATOS)/modelos
	curl -fL -o $(DATOS)/modelos/meiki.text.detect.v0.1.960x544.onnx \
	  $(HF)/meiki.text.detect.v0/resolve/main/meiki.text.detect.v0.1.960x544.onnx
	curl -fL -o $(DATOS)/modelos/meiki.text.rec.v0.960x32.onnx \
	  $(HF)/meiki.txt.recognition.v0/resolve/main/meiki.text.rec.v0.960x32.onnx
	curl -fL -o $(DATOS)/modelos/meiki.text.rec.v0.vertical.32x480.onnx \
	  $(HF)/meiki.txt.recognition.v0/resolve/main/meiki.text.rec.v0.vertical.32x480.onnx

# Diccionario: cualquier diccionario de Yomitan en .zip (probado con Jitendex).
#   make diccionario DIC=~/Descargas/jitendex-yomitan.zip
diccionario:
	@test -n "$(DIC)" || { echo "uso: make diccionario DIC=/ruta/al/diccionario-yomitan.zip"; exit 1; }
	python3 tools/importar.py data/jitendex.ydx "$(DIC)"

install: yomiocr
	@test -f data/jitendex.ydx || { echo "falta data/jitendex.ydx: corré antes «make diccionario DIC=...»"; exit 1; }
	install -Dm755 yomiocr $(PREFIX)/bin/yomiocr
	install -Dm644 data/jitendex.ydx $(DATOS)/jitendex.ydx
	install -Dm644 data/deconjugator.json $(DATOS)/deconjugator.json
	install -Dm644 yomiocr.svg $(PREFIX)/share/icons/hicolor/scalable/apps/yomiocr.svg
	install -dm755 $(PREFIX)/share/applications
	sed "s|^Exec=yomiocr|Exec=$(PREFIX)/bin/yomiocr|" yomiocr.desktop > $(PREFIX)/share/applications/yomiocr.desktop
	chmod 644 $(PREFIX)/share/applications/yomiocr.desktop
ifdef ORT_PROPIA
	install -Dm755 $(ORT_DIR)/libonnxruntime.so.1 $(PREFIX)/lib/yomiocr/libonnxruntime.so.1
endif
	install -Dm644 noctalia/plantilla.ini $(DATOS)/noctalia.ini
	@# noctalia 5: plantilla de usuario (solo si noctalia está configurado en esta cuenta)
	if [ -d $(NOCTALIA) ]; then \
	  sed -e 's|"$$XDG_DATA_HOME/yomiocr/noctalia.ini"|"$(DATOS)/noctalia.ini"|' \
	      -e 's|"$$XDG_CONFIG_HOME/yomiocr/noctalia.ini"|"$(CONFDIR)/yomiocr/noctalia.ini"|' \
	      noctalia/yomiocr.toml > $(NOCTALIA)/yomiocr.toml; \
	fi

uninstall:
	rm -f $(PREFIX)/bin/yomiocr $(PREFIX)/share/applications/yomiocr.desktop
	rm -f $(PREFIX)/share/icons/hicolor/scalable/apps/yomiocr.svg
	rm -rf $(PREFIX)/lib/yomiocr
	rm -f $(DATOS)/jitendex.ydx $(DATOS)/deconjugator.json $(DATOS)/noctalia.ini
	rm -f $(NOCTALIA)/yomiocr.toml

clean:
	rm -rf build yomipop yomiocr

test: | build
	$(CC) -std=gnu11 -O1 -g -Wall -Wextra -Wno-missing-field-initializers -fsanitize=address,undefined -fno-omit-frame-pointer \
	  -Isrc tests/test_core.c src/tema.c src/anki.c src/deconj.c src/dic.c src/buscar.c \
	  $(shell pkg-config --cflags --libs json-c) -ljpeg -lm -o build/test_core
	./build/test_core

.PHONY: all clean install uninstall modelos diccionario test
