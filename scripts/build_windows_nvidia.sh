#!/usr/bin/env bash
# Windows x86-64. Isolate the pinned packages used by the upstream Windows job from the MSYS2 installation.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
[[ ${MSYSTEM:-} == MINGW64 ]] || { echo "Start build-nvidia.cmd in Windows, or use an MSYS2 MINGW64 shell."; exit 1; }
export PATH="/mingw64/bin:/usr/bin:/c/Program Files/Git/cmd:$PATH"
out="$PWD/build-nvidia"
mkdir -p "$out"
exec > >(tee "$out/build.log") 2>&1
trap 'echo "Build failed at line $LINENO (exit $?)."' ERR

for tool in g++ tee; do command -v "$tool" >/dev/null || { echo "Missing $tool"; exit 1; }; done
[[ $(g++ -dumpmachine) == x86_64-w64-mingw32 ]] || { echo "Requires the x86_64 MinGW compiler."; exit 1; }
echo "Running shared filters, live sources, scheduler, shader and Direct3D 11 tests..."
g++ -std=c++17 -O2 -static -I wiliwili/include -I wiliwili/include/api \
    -I library/borealis/library/include/borealis/extern tests/content_filter.cpp -o "$out/content-filter.exe"
"$out/content-filter.exe"
g++ -std=c++17 -O2 -static -I wiliwili/include tests/nvidia_video_policy.cpp -o "$out/policy.exe"
"$out/policy.exe"
g++ -std=c++17 -O2 -static -DWILI_NVIDIA_VIDEO -I wiliwili/include -I library/nvof \
    tests/nvidia_video_smoke.cpp wiliwili/platform/windows/nvidia/nvidia_video.cpp -ld3d11 -ld3dcompiler_47 \
    -o "$out/nvidia-video-test.exe"
test_rc=0
"$out/nvidia-video-test.exe" || test_rc=$?
case $test_rc in
    0) echo "All D3D11 passes completed. Check NVIDIA App for actual VSR activation." ;;
    2) echo "Some GPU features were unavailable. The client can still run with fallback." ;;
    *) echo "D3D11 diagnostic failed ($test_rc)."; exit 1 ;;
esac
if [[ ${WILI_TEST_ONLY:-0} == 1 ]]; then exit "$test_rc"; fi

for tool in cmake ninja pkg-config bsdtar sha256sum curl windres objdump cygpath; do
    command -v "$tool" >/dev/null || { echo "Missing $tool"; exit 1; }
done
# Do not reset, update or clean any existing submodule checkout.
ensure_module() {
    local repo=$1 path=$2 required=$3
    if [[ ! -s "$repo/$path/$required" ]]; then
        if [[ -e "$repo/$path/.git" ]]; then
            echo "Incomplete checkout in $repo/$path. Missing $required."
            exit 1
        fi
        git -C "$repo" submodule update --init --depth 1 -- "$path"
        [[ -s "$repo/$path/$required" ]] || { echo "Missing $path/$required"; exit 1; }
    fi
}
ensure_module . library/borealis library/cmake/commonOption.cmake
ensure_module library/borealis library/lib/extern/glfw CMakeLists.txt
ensure_module . library/QR-Code-generator cpp/qrcodegen.cpp
ensure_module . library/pystring pystring.cpp
ensure_module . library/lunasvg CMakeLists.txt
ensure_module . library/libpdr CMakeLists.txt
ensure_module . library/cpr CMakeLists.txt
ensure_module . library/mongoose mongoose.c

cache="$out/downloads"
deps="$out/deps"
mkdir -p "$cache" "$deps"
verify() {
    [[ -f "$1" ]] && [[ $(sha256sum "$1" | cut -d' ' -f1) == "$2" ]]
}
package() {
    local name="mingw-w64-x86_64-$1-any.pkg.tar.zst" digest=$2
    local file="$cache/$name"
    if ! verify "$file" "$digest"; then
        echo "Downloading $name"
        curl --fail --location --retry 3 --connect-timeout 20 --max-time 600 --proto '=https' --proto-redir '=https' \
            "https://github.com/dragonflylee/mpv-build/releases/download/mingw-package/$name" -o "$file.part"
        verify "$file.part" "$digest" || { echo "SHA256 mismatch for $name. Stopping."; exit 1; }
        mv -f "$file.part" "$file"
    fi
    echo "Verified $name"
    bsdtar -xf "$file" -C "$deps" mingw64
}
package mpv-0.41.0-4 bb6679eba19a4158ebf7dbadc11c9adb5041d4e5de171eb99c47991c77c50743
package curl-8.22.0-2 ac6f2d555f911fa38fa3aecc9438ef7edd1cff033d7ebc69b375a97131af2262
package libwebp-1.6.0-1 b386f2ea8a58085d0b225ac6fd6f31ff085a1a19cdd78242eabf1415a08654e4

prefix=$(cygpath -am "$deps/mingw64")
for required in bin/libmpv-2.dll include/mpv/render_d3d11.h lib/libmpv.dll.a lib/libcurl.a lib/libwebp.a lib/libsharpyuv.a; do
    [[ -s "$deps/mingw64/$required" ]] || { echo "Missing dependency: $required"; exit 1; }
done
export PKG_CONFIG_PATH="$prefix/lib/pkgconfig${PKG_CONFIG_PATH:+;$PKG_CONFIG_PATH}"
build="$out/cmake"
cmake -S . -B "$build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    -DPLATFORM_DESKTOP=ON -DUSE_D3D11=ON -DUSE_GLFW=ON -DUSE_SDL2=OFF -DWIN32_TERMINAL=OFF \
    -DENABLE_NVIDIA_VIDEO=ON -DNVIDIA_VIDEO_AUTO=ON -DMPV_SW_RENDER=OFF -DUSE_LIBROMFS=ON -DUSE_SYSTEM_CURL=ON \
    -DBRLS_UNITY_BUILD=ON -DCMAKE_UNITY_BUILD_BATCH_SIZE=20 \
    -DZLIB_USE_STATIC_LIBS=ON -DCURL_USE_STATIC_LIBS=ON "-DCMAKE_PREFIX_PATH=$prefix" \
    -DMPV_BUNDLE_DLL:BOOL=OFF "-DMPV_INCLUDE_DIR:PATH=$prefix/include" \
    "-DMPV_LIBRARY_mpv:FILEPATH=$prefix/lib/libmpv.dll.a" \
    "-DWebP_LIBRARY:FILEPATH=$prefix/lib/libwebp.a" "-DWebP_INCLUDE_DIR:PATH=$prefix/include"
grep -q -- '-DWILI_NVIDIA_VIDEO_AUTO' "$build/build.ninja" || { echo "NVIDIA features were not enabled."; exit 1; }
# The pinned mpv build uses native thread-local storage. MemoryModule loads it but crashes on
# D3D11 playback on Windows. Keep the matched DLL beside the executable for the Windows loader.
cmake --build "$build" --parallel "${WILI_BUILD_JOBS:-4}"
objdump -p "$build/wiliwili.exe" | grep 'DLL Name:' > "$out/imports.txt"
grep -qi 'DLL Name: libmpv-2\.dll' "$out/imports.txt" || { echo "Missing native libmpv import."; exit 1; }
if grep -Ei '(libstdc\+\+|libgcc|libwinpthread|libcurl|libwebp|libsharpyuv|zlib1|nvofapi64)' "$out/imports.txt"; then
    echo "Unexpected runtime dependency. Check build-nvidia/imports.txt."
    exit 1
fi
dist="$out/dist"
# Build alongside an open client. Windows locks the running EXE and its DLL.
case ${WILI_DIST_NAME:-} in
    dist-live|dist-fps|dist-fullscreen|dist-focus) dist="$out/$WILI_DIST_NAME" ;;
esac
mkdir -p "$dist"
cp "$deps/mingw64/bin/libmpv-2.dll" "$build/"
cp "$build/wiliwili.exe" "$build/libmpv-2.dll" README.md LICENSE "$dist/"
cp docs/nvidia-video.md "$dist/"
ffmpeg_bin=$(command -v ffmpeg || true)
if [[ -n ${WILI_FFMPEG:-} ]]; then ffmpeg_bin=$(cygpath -u "$WILI_FFMPEG"); fi
if [[ -x "$ffmpeg_bin" ]]; then
    # Repeat the same three seconds for the five playback modes. No local input media required.
    if "$ffmpeg_bin" -loglevel error -nostdin -y -f lavfi -i "testsrc2=size=640x360:rate=30:duration=3" \
        -vf "loop=loop=4:size=90:start=0,setpts=N/(30*TB)" -an -t 15 -c:v libx264 -g 90 -sc_threshold 0 \
        -preset veryfast -crf 21 -pix_fmt yuv420p -movflags +faststart "$out/nvidia-demo.mp4"; then
        cp "$out/nvidia-demo.mp4" scripts/RTX-Demo.cmd "$dist/"
    else
        echo "Optional video generation failed. Install FFmpeg with libx264 to build the demo."
    fi
fi
sed -n '1,/^ \*\//p' library/nvof/nvOpticalFlowCommon.h > "$dist/LICENSE.nvof.txt"
(cd "$dist" && sha256sum wiliwili.exe libmpv-2.dll > SHA256SUMS && sha256sum --check SHA256SUMS)
echo "Built $(cygpath -aw "$dist/wiliwili.exe")"
