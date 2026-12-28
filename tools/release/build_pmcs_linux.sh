#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
[[ $(uname -sm) == 'Linux x86_64' ]]
export PMCS_VERSION="${PMCS_VERSION:-local-$(date +%s)}"
build="$PWD/build/linux"
deps="$build/deps"
mkdir -p "$deps"
export PKG_CONFIG_PATH="$deps/lib/pkgconfig"
export LD_LIBRARY_PATH="$deps/lib"
export CC=clang CXX=clang++
export CMAKE_BUILD_PARALLEL_LEVEL=3

if [[ ! -f "$deps/lib/libSDL3.so.0" ]]; then
    curl -fsSL --retry 3 https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz -o "$build/sdl.tar.gz"
    echo "9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3  $build/sdl.tar.gz" | sha256sum -c
    tar -xf "$build/sdl.tar.gz" -C "$build"
    cmake -S "$build/SDL3-3.4.18" -B "$build/sdl" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DSDL_STATIC=OFF -DSDL_SHARED=ON -DSDL_TESTS=OFF -DCMAKE_INSTALL_LIBDIR=lib -DCMAKE_INSTALL_PREFIX="$deps"
    cmake --build "$build/sdl" -j 4
    cmake --install "$build/sdl"
fi
# Build just the Annex B decoder, avoiding distribution-specific multimedia dependencies.
if [[ ! -f "$deps/lib/libavcodec.so" ]]; then
    if [[ ! -d "$build/ffmpeg" ]]; then
        git clone --depth 1 --branch n7.1.1 https://github.com/FFmpeg/FFmpeg.git "$build/ffmpeg"
    fi
    (
        cd "$build/ffmpeg"
        ./configure --prefix="$deps" --disable-autodetect --disable-static --enable-shared \
            --disable-everything --disable-programs --disable-doc --disable-network --disable-debug \
            --disable-avformat --disable-avdevice --disable-avfilter --disable-swresample --disable-swscale \
            --disable-postproc --enable-decoder=h264
        make -j4
        make install
    )
fi

python3 tools/installer/test_pmcs_setup.py
python3 tools/release/pmcs_linux.py stub
cmake -S . -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DPMCS_LINUX=ON \
    -DWWHD_VERSION="$PMCS_VERSION" -DGEN_DIR="$PWD/build/pmcs-stub" -DCMAKE_PREFIX_PATH="$deps"
cmake --build "$build" --target pmcs-linux -j 3
"$build/pmcs-touch-test"
LD_LIBRARY_PATH="$build:$deps/lib" LD_BIND_NOW=1 "$build/pmcs-runtime" --build-identity
if readelf -rW "$build/pmcs-runtime" | grep 'COPY.*g_\(recomp\|guest\)_'; then
    echo "Unsafe guest table copy relocation" >&2
    exit 1
fi

# Bundle a relocatable Python and the guest C compiler for offline setup.
python3 -m venv "$build/venv"
"$build/venv/bin/pip" install uv==0.8.15 ziglang==0.14.1
uv="$build/venv/bin/uv"
export UV_PYTHON_INSTALL_DIR="$build/python-dist"
"$uv" python install 3.12 --no-bin
python_root=$(dirname "$(dirname "$(readlink -f "$("$uv" python find --managed-python 3.12)")")")
mkdir -p "$build/python" "$build/zig"
cp -a "$python_root/." "$build/python/"
cp -a "$build"/venv/lib/python*/site-packages/ziglang/. "$build/zig/"
python3 tools/release/pmcs_linux.py package
unset LD_LIBRARY_PATH
cd build/Release
image=Paper-Mario-Color-Splash-Recompiled-Linux-x64.AppImage
export RECOMPLAUNCHER_DATA="$build/test data"
export SDL_VIDEODRIVER=offscreen
timeout 90 "./$image" --appimage-extract-and-run --self-test
if "./$image" --appimage-extract-and-run --prepare --game="$build/missing dump" > "$build/prepare.log"; then
    exit 1
fi
grep -F 'wrong-input game' "$build/prepare.log"
sha256sum "$image" > SHA256SUMS
