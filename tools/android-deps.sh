#!/bin/sh
# Compila para Android (arm64-v8a) las librerías que usa el núcleo: freetype, harfbuzz, json-c,
# libpng, libjpeg-turbo. Necesita third_party/android/android-ndk-r27d y los .tar de
# third_party/android/src (los baja «make android-deps»). Queda en third_party/android/sysroot.
set -e
cd "$(dirname "$0")/.."
A=$PWD/third_party/android
NDK=$A/android-ndk-r27d
ABI=${ABI:-arm64-v8a}
OUT=$A/sysroot-$ABI

CM="cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=$NDK/build/cmake/android.toolchain.cmake -DANDROID_ABI=$ABI \
 -DANDROID_PLATFORM=android-26 -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=$OUT \
 -DCMAKE_PREFIX_PATH=$OUT -DCMAKE_FIND_ROOT_PATH=$OUT -DBUILD_SHARED_LIBS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON"
mkdir -p $A/build $OUT
cd $A/build
for t in $A/src/*.tar.*; do tar -xf $t; done
build() { # nombre dir opciones...
  n=$1; d=$2; shift 2
  [ -f $OUT/.hecho-$n ] && return
  rm -rf b-$ABI-$n; $CM -S $d -B b-$ABI-$n "$@"; cmake --build b-$ABI-$n; cmake --install b-$ABI-$n; touch $OUT/.hecho-$n
}
build png libpng-1.6.44 -DPNG_SHARED=OFF -DPNG_TESTS=OFF -DPNG_TOOLS=OFF -DPNG_FRAMEWORK=OFF -DPNG_ARM_NEON=on
build jpeg libjpeg-turbo-3.0.4 -DENABLE_SHARED=OFF -DWITH_TURBOJPEG=OFF -DWITH_JPEG8=ON
build freetype freetype-2.13.3 -DFT_DISABLE_HARFBUZZ=ON -DFT_DISABLE_BZIP2=ON -DFT_DISABLE_BROTLI=ON -DFT_REQUIRE_PNG=ON
build harfbuzz harfbuzz-10.2.0 -DHB_HAVE_FREETYPE=OFF -DHB_BUILD_UTILS=OFF -DHB_BUILD_SUBSET=OFF
build jsonc json-c-json-c-0.18-20240915 -DBUILD_TESTING=OFF -DBUILD_APPS=OFF -DDISABLE_WERROR=ON
echo "listo: $OUT"
