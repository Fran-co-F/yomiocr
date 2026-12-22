VERSION = 0.3.0
PKGS    = wayland-client wayland-egl egl glesv2 freetype2 harfbuzz fontconfig json-c xkbcommon libsystemd libpng
CFLAGS ?= -O2 -g
CFLAGS += -std=gnu11 -Wall -Wextra -Wno-missing-field-initializers -Isrc -Ibuild $(shell pkg-config --cflags $(PKGS)) \
          -DYOMI_VERSION='"$(VERSION)"'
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
# Portable (src/) y lo de Linux (src/linux/: Wayland, Hyprland, evdev, D-Bus). Ver src/plat.h.
OBJS    = ocrpop ajustes tema anki ocr ocr_mida imagen texto dic deconj buscar diccionarios actualizar sha256 \
          juego juego_ccrt ws
PLAT    = plat archivos fuentes wl captura hypr tecla tray portal

all: yomiocr

yomiocr: $(OBJS:%=build/%.o) $(PLAT:%=build/linux/%.o) $(PROTO_O)
	$(CC) -o $@ $^ $(LDLIBS) $(ORT_LIBS)

# el primer prototipo (barra con la línea que llega por stdin); no se instala
yomipop: build/main.o build/texto.o build/dic.o build/deconj.o build/buscar.o build/linux/archivos.o build/linux/fuentes.o $(PROTO_O)
	$(CC) -o $@ $^ $(LDLIBS)

build/%-client-protocol.h: proto/%.xml | build
	wayland-scanner client-header $< $@
build/%-protocol.c: proto/%.xml | build
	wayland-scanner private-code $< $@

build/ocr.o: src/ocr.c src/ocr.h src/ocr_interno.h src/imagen.h | build
	$(CC) $(CFLAGS) $(ORT_CFLAGS) -c -o $@ $<
build/ocr_mida.o: src/ocr_mida.c src/ocr.h src/ocr_interno.h src/imagen.h | build
	$(CC) $(CFLAGS) $(ORT_CFLAGS) -c -o $@ $<
build/%.o: src/%.c src/*.h $(PROTO_H) | build
	$(CC) $(CFLAGS) -c -o $@ $<
build/linux/%.o: src/linux/%.c src/*.h src/linux/*.h $(PROTO_H) | build/linux
	$(CC) $(CFLAGS) -Isrc/linux -c -o $@ $<
build/%.o: build/%.c
	$(CC) $(CFLAGS) -c -o $@ $<

build:
	mkdir -p build

# ---------- Windows (cruzado con mingw-w64; ver src/win/ y «Windows» en el README) ----------
# Las dependencias son los paquetes de MSYS2 (mingw64) desempaquetados en third_party/win/ y
# onnxruntime-win-x64 de los releases de Microsoft: «make win-deps» los baja.
WIN_CC   = x86_64-w64-mingw32-gcc
WIN_RC   = x86_64-w64-mingw32-windres
WIN_DEP  = third_party/win/mingw64
WIN_ORT  = third_party/win/onnxruntime-win-x64-1.27.0
WIN_CFLAGS = -std=gnu11 -O2 -Wall -Wextra -Wno-missing-field-initializers -Isrc -I$(WIN_DEP)/include \
             -I$(WIN_DEP)/include/freetype2 -I$(WIN_DEP)/include/harfbuzz -Ithird_party/onnxruntime \
             -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DYOMI_VERSION='"$(VERSION)"'
WIN_LIBS = -L$(WIN_DEP)/lib -L$(WIN_ORT)/lib -lEGL -lGLESv2 -lfreetype -lharfbuzz -ljson-c -lpng16 -ljpeg -lz \
           -lonnxruntime -ld3d11 -ldxgi -ldwmapi -lshcore -lcomdlg32 -lws2_32 -lwinhttp -lgdi32 -luser32 -lshell32 -lole32 -lm
WIN_SRC  = $(OBJS:%=src/%.c) src/win/plat.c src/win/captura.c src/win/archivos.c
WIN_DIST = build/win/yomiocr
# DLLs que hay que llevar al lado del .exe
WIN_DLLS = libEGL.dll libGLESv2.dll libfreetype-6.dll libharfbuzz-0.dll libjson-c-5.dll libpng16-16.dll \
           libjpeg-8.dll zlib1.dll libbz2-1.dll libbrotlidec.dll libbrotlicommon.dll libgraphite2.dll \
           libglib-2.0-0.dll libintl-8.dll libiconv-2.dll libpcre2-8-0.dll libgcc_s_seh-1.dll \
           libwinpthread-1.dll libstdc++-6.dll

win: $(WIN_DIST)/yomiocr.exe

build/win/recursos.o: src/win/yomiocr.rc src/win/yomiocr.manifest build/win/yomiocr.ico | build/win
	$(WIN_RC) -I src/win -I build/win -O coff -o $@ $<

build/win/yomiocr.ico: yomiocr.svg tools/ico.py | build/win
	for n in 16 24 32 48 64 256; do rsvg-convert -w $$n -h $$n -o build/win/icono-$$n.png $<; done
	python3 tools/ico.py $@ $(foreach n,16 24 32 48 64 256,build/win/icono-$(n).png)

# Instalador (Inno Setup 6). Sin Windows, con Wine: make win-instalador ISCC="wine ~/.wine/drive_c/.../ISCC.exe"
# (VERSION está arriba de todo: también va adentro del binario, para el actualizador)
MODELOS_MEIKI = meiki.text.detect.v0.1.960x544.onnx meiki.text.rec.v0.960x32.onnx meiki.text.rec.v0.vertical.32x480.onnx
ISCC ?= ISCC.exe
win-instalador: win
	$(ISCC) /Q /DVersion=$(VERSION) src/win/yomiocr.iss
	@echo "listo: build/win/yomiocr-$(VERSION)-setup.exe"

$(WIN_DIST)/yomiocr.exe: $(WIN_SRC) src/*.h src/win/LICENCIAS.txt build/win/recursos.o | build/win
	mkdir -p $(WIN_DIST)/data/modelos $(WIN_DIST)/tools
	$(WIN_CC) $(WIN_CFLAGS) -mwindows -o $@ $(WIN_SRC) build/win/recursos.o $(WIN_LIBS)
	cp $(addprefix $(WIN_DEP)/bin/,$(WIN_DLLS)) $(WIN_ORT)/lib/onnxruntime.dll $(WIN_DIST)/
	cp data/deconjugator.json $(WIN_DIST)/data/
	cp tools/importar.py $(WIN_DIST)/tools/
	rm -rf $(WIN_DIST)/licencias && mkdir -p $(WIN_DIST)/licencias/onnxruntime
	cp -r $(WIN_DEP)/share/licenses/. $(WIN_DIST)/licencias/
	cp $(WIN_ORT)/LICENSE $(WIN_ORT)/ThirdPartyNotices.txt $(WIN_DIST)/licencias/onnxruntime/
	cp LICENSE $(WIN_DIST)/licencias/yomiocr-LICENSE.txt
	cp src/win/LICENCIAS.txt $(WIN_DIST)/licencias/LEEME.txt
	if [ -f data/jitendex.ydx ]; then cp data/jitendex.ydx $(WIN_DIST)/data/; fi
	# solo los de meikiocr: los de mida + VOCR6 (si se bajaron con make modelos-mida) no se reparten
	rm -f $(WIN_DIST)/data/modelos/*.onnx
	for m in $(wildcard $(addprefix $(DATOS)/modelos/,$(MODELOS_MEIKI)) \
	  $(addprefix $(HOME)/.cache/huggingface/hub/models--rtr46--*/snapshots/*/,$(MODELOS_MEIKI))); do \
	  cp -u $$m $(WIN_DIST)/data/modelos/; done
	@echo "listo: $(WIN_DIST)/ (copiá la carpeta entera a Windows y corré yomiocr.exe)"

build/win: | build
	mkdir -p build/win

WIN_PAQ = angleproject egl-headers gles-headers freetype harfbuzz json-c libpng libjpeg-turbo zlib bzip2 brotli \
          graphite2 glib2 libiconv gettext-runtime pcre2 libgcc libstdc%2B%2B libwinpthread
win-deps:
	mkdir -p third_party/win/pkgs
	curl -sfL https://repo.msys2.org/mingw/mingw64/ -o third_party/win/pkgs/indice.html
	cd third_party/win/pkgs && for p in $(WIN_PAQ); do \
	  f=$$(grep -o "mingw-w64-x86_64-$$p-[0-9r][^\"]*\.pkg\.tar\.zst\"" indice.html | tr -d '"' | sort -V | tail -1); \
	  [ -f "$$f" ] || curl -sfLO "https://repo.msys2.org/mingw/mingw64/$$f"; \
	  tar --zstd -xf "$$f" -C .. --exclude='.*'; done
	mkdir -p $(WIN_DEP)/include/KHR && cp /usr/include/KHR/khrplatform.h $(WIN_DEP)/include/KHR/
	cd third_party/win && curl -sfLO https://github.com/microsoft/onnxruntime/releases/download/v1.27.0/onnxruntime-win-x64-1.27.0.zip \
	  && python3 -I -c "import zipfile; zipfile.ZipFile('onnxruntime-win-x64-1.27.0.zip').extractall('.')"

# ---------- Android (etapa 1: CLI por adb; etapa 2: APK con libyomiocr.so; ver src/android/ y app/) ----------
# make android-deps  baja el NDK r27d, SDK (API 35), onnxruntime-android y compila las librerías (arm64-v8a)
# make android       build/android/yomiocr (+ libonnxruntime.so al lado): se prueba con «yomiocr -t img.ppm:x,y»
# make android-apk   build/android/yomiocr.apk (firmada con debug.keystore local)
AND      = third_party/android
AND_BIN  = $(AND)/android-ndk-r27d/toolchains/llvm/prebuilt/linux-x86_64/bin
AND_CC   = $(AND_BIN)/aarch64-linux-android26-clang
AND_SYS  = $(AND)/sysroot-arm64-v8a
AND_SDK  = $(AND)/sdk
AND_BT   = $(AND_SDK)/build-tools/35.0.0
AND_JAR  = $(AND_SDK)/platforms/android-35/android.jar
AND_KEY  = $(AND)/debug.keystore
AND_CMD  = commandlinetools-linux-15859902_latest.zip
AND_CFLAGS = -std=gnu11 -O2 -Wall -Wextra -Wno-missing-field-initializers -Isrc -I$(AND_SYS)/include \
             -I$(AND_SYS)/include/freetype2 -I$(AND_SYS)/include/harfbuzz -I$(AND)/ort/headers -DYOMI_VERSION='"$(VERSION)"'
AND_SRC  = $(OBJS:%=src/%.c) src/android/plat_cli.c src/linux/archivos.c
AND_APP_SRC = $(OBJS:%=src/%.c) src/android/archivos.c src/android/captura.c src/android/plat.c src/android/jni.c
AND_JAVA = $(wildcard app/java/io/yomiocr/app/*.java)
AND_RES  = $(wildcard app/res/values/*.xml app/res/xml/*.xml app/res/drawable/*.xml)
INCLUIR_DIC ?= 0
AND_DIC_TAG = build/android/apk/.dic-$(INCLUIR_DIC)

android: build/android/yomiocr
android-lib: build/android/apk/lib/arm64-v8a/libyomiocr.so
android-apk: build/android/yomiocr.apk

$(AND_DIC_TAG):
	mkdir -p build/android/apk
	rm -f build/android/apk/.dic-*
	touch $@

build/android/yomiocr: $(AND_SRC) src/*.h src/android/plat_cli.c
	mkdir -p build/android
	$(AND_CC) $(AND_CFLAGS) -o $@ $(AND_SRC) -L$(AND_SYS)/lib -L$(AND)/ort/jni/arm64-v8a -lonnxruntime \
	  -lfreetype -lharfbuzz -ljson-c -lpng16 -ljpeg -lGLESv2 -lEGL -lz -llog -lm -Wl,-rpath,'$$ORIGIN'
	cp $(AND)/ort/jni/arm64-v8a/libonnxruntime.so build/android/

build/android/apk/lib/arm64-v8a/libyomiocr.so: $(AND_APP_SRC) src/*.h src/android/android_interno.h
	mkdir -p build/android/apk/lib/arm64-v8a
	$(AND_CC) $(AND_CFLAGS) -shared -fPIC -Dmain=yomi_main -Wl,-z,max-page-size=16384 -Wl,--gc-sections -o $@ $(AND_APP_SRC) \
	  -L$(AND_SYS)/lib -L$(AND)/ort/jni/arm64-v8a -lonnxruntime \
	  -lfreetype -lharfbuzz -ljson-c -lpng16 -ljpeg -landroid -ljnigraphics -lGLESv2 -lEGL -lz -llog -lm
	$(AND_BIN)/llvm-strip --strip-unneeded $@
	cp $(AND)/ort/jni/arm64-v8a/libonnxruntime.so build/android/apk/lib/arm64-v8a/

$(AND_KEY):
	mkdir -p $(AND)
	keytool -genkeypair -v -keystore $@ -storepass android -keypass android -alias androiddebugkey \
	  -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=yomiocr,O=yomiocr,C=AR"

build/android/yomiocr.apk: build/android/apk/lib/arm64-v8a/libyomiocr.so src/android/LICENCIAS.txt app/AndroidManifest.xml $(AND_JAVA) $(AND_RES) data/deconjugator.json yomiocr.svg tools/prueba-img.py $(AND_KEY) $(AND_DIC_TAG)
	rm -rf build/android/apk/res build/android/apk/gen build/android/apk/obj build/android/apk/dex build/android/apk/assets build/android/apk/flat
	mkdir -p build/android/apk/res/mipmap-mdpi build/android/apk/res/mipmap-hdpi build/android/apk/res/mipmap-xhdpi \
	         build/android/apk/res/mipmap-xxhdpi build/android/apk/res/mipmap-xxxhdpi \
	         build/android/apk/gen build/android/apk/obj build/android/apk/dex build/android/apk/assets/modelos build/android/apk/flat
	cp -r app/res/* build/android/apk/res/
	rsvg-convert -w 48 -h 48 -o build/android/apk/res/mipmap-mdpi/ic_launcher.png yomiocr.svg
	rsvg-convert -w 72 -h 72 -o build/android/apk/res/mipmap-hdpi/ic_launcher.png yomiocr.svg
	rsvg-convert -w 96 -h 96 -o build/android/apk/res/mipmap-xhdpi/ic_launcher.png yomiocr.svg
	rsvg-convert -w 144 -h 144 -o build/android/apk/res/mipmap-xxhdpi/ic_launcher.png yomiocr.svg
	rsvg-convert -w 192 -h 192 -o build/android/apk/res/mipmap-xxxhdpi/ic_launcher.png yomiocr.svg
	cp data/deconjugator.json build/android/apk/assets/
	# licencias de lo que se reparte (las fuentes salen de make android-deps)
	mkdir -p build/android/apk/assets/licencias/onnxruntime build/android/apk/assets/licencias/freetype \
	  build/android/apk/assets/licencias/harfbuzz build/android/apk/assets/licencias/json-c \
	  build/android/apk/assets/licencias/libpng build/android/apk/assets/licencias/libjpeg-turbo
	cp $(AND)/ort-licencias/* build/android/apk/assets/licencias/onnxruntime/
	cp $(AND)/build/freetype-2.13.3/docs/FTL.TXT build/android/apk/assets/licencias/freetype/
	cp $(AND)/build/harfbuzz-10.2.0/COPYING build/android/apk/assets/licencias/harfbuzz/
	cp $(AND)/build/json-c-json-c-0.18-20240915/COPYING build/android/apk/assets/licencias/json-c/
	cp $(AND)/build/libpng-1.6.44/LICENSE build/android/apk/assets/licencias/libpng/
	cp $(AND)/build/libjpeg-turbo-3.0.4/LICENSE.md build/android/apk/assets/licencias/libjpeg-turbo/
	cp LICENSE build/android/apk/assets/licencias/yomiocr-LICENSE.txt
	cp src/android/LICENCIAS.txt build/android/apk/assets/licencias/LEEME.txt
	python3 tools/prueba-img.py build/android/apk/assets/prueba.png
	if [ -f data/jitendex.ydx ] && [ "$(INCLUIR_DIC)" = "1" ]; then cp data/jitendex.ydx build/android/apk/assets/; fi
	for m in $(wildcard $(addprefix $(DATOS)/modelos/,$(MODELOS_MEIKI)) \
	  $(addprefix $(HOME)/.cache/huggingface/hub/models--rtr46--*/snapshots/*/,$(MODELOS_MEIKI))); do \
	  cp -u $$m build/android/apk/assets/modelos/; done
	$(AND_BT)/aapt2 compile --dir build/android/apk/res -o build/android/apk/flat/res.zip
	$(AND_BT)/aapt2 link -I $(AND_JAR) --manifest app/AndroidManifest.xml \
	  -A build/android/apk/assets --java build/android/apk/gen \
	  -o build/android/apk/unaligned.apk build/android/apk/flat/res.zip
	javac --release 11 -classpath $(AND_JAR) -d build/android/apk/obj $(AND_JAVA) \
	  $$(find build/android/apk/gen -name '*.java')
	$(AND_BT)/d8 --min-api 26 --lib $(AND_JAR) --output build/android/apk/dex \
	  $$(find build/android/apk/obj -name '*.class')
	cd build/android/apk/dex && zip -q ../unaligned.apk classes.dex
	cd build/android/apk && zip -q -0 unaligned.apk lib/arm64-v8a/libyomiocr.so lib/arm64-v8a/libonnxruntime.so
	$(AND_BT)/zipalign -P 16 -f 4 build/android/apk/unaligned.apk build/android/apk/aligned.apk
	$(AND_BT)/apksigner sign --ks $(AND_KEY) --ks-pass pass:android --key-pass pass:android \
	  --out $@ build/android/apk/aligned.apk
	@echo "listo: $@"

android-sdk:
	mkdir -p $(AND)/sdk/cmdline-tools
	cd $(AND) && [ -f $(AND_CMD) ] || curl -fLO https://dl.google.com/android/repository/$(AND_CMD)
	if [ ! -d $(AND)/sdk/cmdline-tools/latest ]; then \
	  bsdtar -xf $(AND)/$(AND_CMD) -C $(AND)/sdk/cmdline-tools && \
	  mv $(AND)/sdk/cmdline-tools/cmdline-tools $(AND)/sdk/cmdline-tools/latest; fi
	yes | $(AND)/sdk/cmdline-tools/latest/bin/sdkmanager --sdk_root=$(AND)/sdk "platforms;android-35" "build-tools;35.0.0"

android-deps: android-sdk
	mkdir -p $(AND)/src
	cd $(AND) && [ -d android-ndk-r27d ] || { curl -fLO https://dl.google.com/android/repository/android-ndk-r27d-linux.zip \
	  && bsdtar -xf android-ndk-r27d-linux.zip; }
	cd $(AND) && [ -d ort ] || { curl -fLO https://repo1.maven.org/maven2/com/microsoft/onnxruntime/onnxruntime-android/1.27.0/onnxruntime-android-1.27.0.aar \
	  && mkdir ort && bsdtar -xf onnxruntime-android-1.27.0.aar -C ort; }
	cd $(AND)/src && for u in https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz \
	  https://github.com/harfbuzz/harfbuzz/releases/download/10.2.0/harfbuzz-10.2.0.tar.xz \
	  https://github.com/json-c/json-c/archive/refs/tags/json-c-0.18-20240915.tar.gz \
	  https://download.sourceforge.net/libpng/libpng-1.6.44.tar.xz \
	  https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.0.4/libjpeg-turbo-3.0.4.tar.gz; do \
	  [ -f $$(basename $$u) ] || curl -fLO $$u; done
	mkdir -p $(AND)/ort-licencias && cd $(AND)/ort-licencias && for f in LICENSE ThirdPartyNotices.txt; do \
	  [ -f $$f ] || curl -fLO https://raw.githubusercontent.com/microsoft/onnxruntime/v1.27.0/$$f; done
	tools/android-deps.sh

build/linux: | build
	mkdir -p build/linux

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

# Opcional: el plugin WebGPU de onnxruntime (Microsoft, MIT), para la opción «Detección en la GPU». En
# Linux corre sobre Vulkan, sin ROCm ni CUDA. Queda junto a los modelos.
WEBGPU_WHL = onnxruntime_ep_webgpu-0.6.0-py3-none-manylinux_2_28_x86_64.whl
WEBGPU_URL = https://files.pythonhosted.org/packages/98/57/656e7b4071d754674fc9f749bcd9dc0229efc685b084ca71932a34d7cad4/$(WEBGPU_WHL)
WEBGPU_SHA = 791d991f2779ae23cdd273d4689413e798080cfa4b736012ec53da8cd14a7c79
gpu:
	mkdir -p third_party/webgpu $(DATOS)
	cd third_party/webgpu && curl -sfLO $(WEBGPU_URL) && echo "$(WEBGPU_SHA)  $(WEBGPU_WHL)" | sha256sum -c \
	  && python3 -I -c "import zipfile; zipfile.ZipFile('$(WEBGPU_WHL)').extractall('.')"
	install -Dm755 third_party/webgpu/onnxruntime_ep_webgpu/libonnxruntime_providers_webgpu.so \
	  $(DATOS)/libonnxruntime_providers_webgpu.so

# Opcional: el otro motor de OCR, mida + VOCR6 (como el proveedor de meikipop): detector de
# rtr46/mida y reconocedor VOCR6 de bee-san/vita-vn-ocr. Los pesos de VOCR6 son de uso NO comercial.
MIDA_HF = https://huggingface.co/rtr46
modelos-mida:
	rm -rf build/mida && mkdir -p build/mida $(DATOS)/modelos
	cd build/mida && curl -fLO $(MIDA_HF)/mida/resolve/main/mida_l_alpha_v0.0.2.onnx \
	  && curl -fLO $(MIDA_HF)/vocr6/resolve/main/VOCR6.2_L_fast.onnx \
	  && curl -fLO $(MIDA_HF)/vocr6/resolve/main/VOCR6_V_fast.onnx \
	  && printf '%s  %s\n' \
	     7a09988b2596ef3fda2e5dfa815bfebbba6d3dcc385cc905cbb329cd8c95a4fa mida_l_alpha_v0.0.2.onnx \
	     3084fb3bd1332832c872009d869d267d5acd1bd69d26c80f742aa2f31a80c938 VOCR6.2_L_fast.onnx \
	     080f0651fe2f23e87befea16995c21089e02da85be96b6189c26c2ab413ac5eb VOCR6_V_fast.onnx | sha256sum -c
	install -m644 build/mida/*.onnx $(DATOS)/modelos/

# Diccionarios: se agregan desde «yomiocr -c», pestaña Diccionarios. Opcional, desde la terminal
# (queda instalado como el diccionario inicial):
#   make diccionario DIC=~/Descargas/jitendex-yomitan.zip
diccionario:
	@test -n "$(DIC)" || { echo "uso: make diccionario DIC=/ruta/al/diccionario-yomitan.zip"; exit 1; }
	python3 tools/importar.py data/jitendex.ydx "$(DIC)"

install: yomiocr
	install -Dm755 yomiocr $(PREFIX)/bin/yomiocr
	if [ -f data/jitendex.ydx ]; then install -Dm644 data/jitendex.ydx $(DATOS)/jitendex.ydx; \
	else echo "(sin diccionario: agregá uno en «yomiocr -c», pestaña Diccionarios)"; fi
	install -Dm644 tools/importar.py $(DATOS)/importar.py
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
	rm -f $(DATOS)/jitendex.ydx $(DATOS)/deconjugator.json $(DATOS)/noctalia.ini $(DATOS)/importar.py
	@echo "(los diccionarios importados quedan en $(DATOS)/diccionarios; borralos a mano si no los querés)"
	rm -f $(NOCTALIA)/yomiocr.toml

clean:
	rm -rf build yomipop yomiocr

test: | build/linux
	$(CC) -std=gnu11 -O1 -g -Wall -Wextra -Wno-missing-field-initializers -fsanitize=address,undefined -fno-omit-frame-pointer \
	  -Isrc -DYOMI_VERSION='"0.2.0"' tests/test_core.c src/tema.c src/anki.c src/deconj.c src/dic.c src/buscar.c src/diccionarios.c \
	  src/actualizar.c src/sha256.c src/linux/archivos.c \
	  $(shell pkg-config --cflags --libs json-c) -ljpeg -lm -o build/test_core
	./build/test_core

# las fuentes de juego (src/juego*.c) contra el juego abierto: ccrt con el texthooker prendido
test-juego: | build/linux
	$(CC) -std=gnu11 -O1 -g -Wall -Wextra -Wno-missing-field-initializers -fsanitize=address,undefined \
	  -Isrc tests/test_juego.c src/juego.c src/juego_ccrt.c src/ws.c src/linux/archivos.c \
	  $(shell pkg-config --cflags --libs json-c) -o build/test_juego
	./build/test_juego

.PHONY: android android-lib android-apk android-sdk android-deps win win-deps win-instalador all clean install uninstall modelos modelos-mida gpu diccionario test test-juego
