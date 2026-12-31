#!/bin/bash
#
# 编译Android arm64-v8a的libass，结果直接放进工程：
#   app/jniLibs/arm64-v8a/libass.so   所有依赖都静态链接在里面，只导出libass的公开接口
#   app/src/main/cpp/ass              头文件
#
# 用法：tools/build_libass.sh [工作目录]
# 源码和中间产物放在工作目录里，默认在系统临时目录，可以随时删除。
# 需要：Android SDK里的NDK和CMake、python3、gperf、pkg-config。没有meson时会在工作目录里装一个。

set -euo pipefail

PROJECT=$(cd "$(dirname "$0")/.." && pwd)
# 和Gradle使用同一个SDK
ANDROID_SDK=$(sed -n 's/^sdk\.dir=//p' "$PROJECT/local.properties")
NDK=${ANDROID_NDK_HOME:-$ANDROID_SDK/ndk/28.2.13676358}
CMAKE_BIN=$ANDROID_SDK/cmake/3.22.1/bin
API=26
TRIPLE=aarch64-linux-android

WORK=${1:-${TMPDIR:-/tmp}/libass-build}
mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd)

DOWNLOAD=$WORK/download
SRC=$WORK/src
BUILD=$WORK/build
PREFIX=$WORK/prefix
LOG=$WORK/log

TOOLCHAIN=$(echo "$NDK"/toolchains/llvm/prebuilt/*)
[ -d "$TOOLCHAIN" ] || { echo "找不到NDK：$NDK" >&2; exit 1; }
CC=$TOOLCHAIN/bin/$TRIPLE$API-clang
CFLAGS="-O2 -fPIC -ffunction-sections -fdata-sections"

# 名称 版本 SHA-256 地址
PACKAGES="
expat-2.11.0.tar.xz 61e7614b602201c28a189dafee78f5bceaee192bbde46a930752ff09cf5542fa https://github.com/libexpat/libexpat/releases/download/R_2_11_0/expat-2.11.0.tar.xz
fontconfig-2.18.4.tar.xz 95013637eff5f81d4871dd16cd098c273264c16d0f9f0b27cc43b81b2794bee3 https://gitlab.freedesktop.org/api/v4/projects/890/packages/generic/fontconfig/2.18.4/fontconfig-2.18.4.tar.xz
freetype-2.15.0.tar.xz 93cd47eb719c325107f2d3cf087d06299e944c3b48a40b55537302304dea1dd5 https://download.savannah.gnu.org/releases/freetype/freetype-2.15.0.tar.xz
fribidi-1.0.18.tar.xz 1de5e8073d035388b71d0b2d452b1da1f8caeea8a7702997b401fe1b6250727f https://github.com/fribidi/fribidi/releases/download/v1.0.18/fribidi-1.0.18.tar.xz
harfbuzz-15.2.0.tar.xz e2ec49090744383cdbe7df808c1cedaafba06a97be8dc4211fe546ba585f12cb https://github.com/harfbuzz/harfbuzz/releases/download/15.2.0/harfbuzz-15.2.0.tar.xz
libass-0.17.5.tar.xz 2dca25c0e0c837ddf00b52011b3f82cac1e4ddd3ad018227806b0c2288864acc https://github.com/libass/libass/releases/download/0.17.5/libass-0.17.5.tar.xz
libunibreak-8.0.1.tar.gz ac0dcc96c395bc86ff7f86f6b91d8b45bc8c39db775f3f1e73f947a11520737b https://github.com/adah1972/libunibreak/releases/download/libunibreak_8_0_1/libunibreak-8.0.1.tar.gz
"

fetch() {
    local file=$1 sha=$2 url=$3
    [ -f "$DOWNLOAD/$file" ] || curl -fsSL --retry 2 -o "$DOWNLOAD/$file" "$url"
    echo "$sha  $DOWNLOAD/$file" | shasum -a 256 -c - >/dev/null
    tar xf "$DOWNLOAD/$file" -C "$SRC"
}

# 并行执行，任何一个失败就退出
run_parallel() {
    local pids=() names=() failed=0 i
    for task in "$@"; do
        ( set -e; $task ) >"$LOG/${task// /_}.log" 2>&1 &
        pids+=($!)
        names+=("${task// /_}")
    done
    for i in "${!pids[@]}"; do
        if wait "${pids[$i]}"; then
            echo "完成：${names[$i]}"
        else
            echo "失败：${names[$i]}，日志：$LOG/${names[$i]}.log" >&2
            tail -20 "$LOG/${names[$i]}.log" >&2
            failed=1
        fi
    done
    return $failed
}

meson_build() {
    local dir=$1
    shift
    "$MESON" setup "$BUILD/$dir" "$SRC/$dir" --cross-file "$WORK/cross.txt" --prefix "$PREFIX" --libdir lib \
        --buildtype release --default-library static --wrap-mode nofallback "$@"
    "$MESON" install -C "$BUILD/$dir"
}

build_expat() {
    cmake -S "$SRC/expat-2.11.0" -B "$BUILD/expat" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=$API -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_FLAGS="$CFLAGS" \
        -DCMAKE_INSTALL_PREFIX="$PREFIX" -DEXPAT_SHARED_LIBS=OFF -DEXPAT_BUILD_TOOLS=OFF \
        -DEXPAT_BUILD_EXAMPLES=OFF -DEXPAT_BUILD_TESTS=OFF -DEXPAT_BUILD_DOCS=OFF
    cmake --build "$BUILD/expat" --target install
}

build_unibreak() {
    mkdir -p "$BUILD/unibreak"
    cd "$BUILD/unibreak"
    CC=$CC AR=$TOOLCHAIN/bin/llvm-ar RANLIB=$TOOLCHAIN/bin/llvm-ranlib CFLAGS=$CFLAGS \
        "$SRC/libunibreak-8.0.1/configure" --host=$TRIPLE --prefix="$PREFIX" --enable-static --disable-shared
    make -j4 install
}

build_fribidi() {
    meson_build fribidi-1.0.18 -Ddocs=false -Dbin=false -Dtests=false
}

# 字体里的PNG、Brotli等用不到，不引入更多依赖
build_freetype() {
    meson_build freetype-2.15.0 -Dharfbuzz=disabled -Dbrotli=disabled -Dbzip2=disabled -Dpng=disabled -Dzlib=internal
}

build_harfbuzz() {
    meson_build harfbuzz-15.2.0 -Dauto_features=disabled
}

build_fontconfig() {
    meson_build fontconfig-2.18.4 -Dauto_features=disabled -Dxml-backend=expat -Dcache-build=disabled
}

build_libass() {
    meson_build libass-0.17.5 -Dfontconfig=enabled -Dlibunibreak=enabled -Dasm=enabled
}

link_shared() {
    local symbols=$SRC/libass-0.17.5/libass/libass.sym
    { echo "{ global:"; sed '/^[[:space:]]*$/d; s/$/;/' "$symbols"; echo "local: *; };"; } >"$WORK/libass.map"
    "$CC" -shared -o "$WORK/libass.so" -Wl,-soname,libass.so \
        -Wl,--whole-archive "$PREFIX/lib/libass.a" -Wl,--no-whole-archive \
        -Wl,--start-group "$PREFIX"/lib/lib{fontconfig,freetype,harfbuzz,fribidi,unibreak,expat}.a -Wl,--end-group \
        -Wl,--version-script="$WORK/libass.map" -Wl,--gc-sections -Wl,--no-undefined -Wl,-z,max-page-size=16384 -lm
}

mkdir -p "$DOWNLOAD" "$LOG"
rm -rf "$SRC" "$BUILD" "$PREFIX"
mkdir -p "$SRC" "$BUILD" "$PREFIX"
export PATH=$CMAKE_BIN:$PATH

MESON=$(command -v meson || true)
if [ -z "$MESON" ]; then
    MESON=$WORK/venv/bin/meson
    [ -x "$MESON" ] || { python3 -m venv "$WORK/venv" && "$WORK/venv/bin/pip" -q install meson==1.13.1; }
fi

# 只在PREFIX里找依赖，避免用到本机的库
cat >"$WORK/cross.txt" <<CROSS
[binaries]
c = '$CC'
cpp = '$CC++'
ar = '$TOOLCHAIN/bin/llvm-ar'
strip = '$TOOLCHAIN/bin/llvm-strip'
pkg-config = '$(command -v pkg-config)'
[built-in options]
c_args = [$(printf "'%s'," $CFLAGS)]
cpp_args = [$(printf "'%s'," $CFLAGS)]
[properties]
pkg_config_libdir = '$PREFIX/lib/pkgconfig'
[host_machine]
system = 'android'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
CROSS

while read -r file sha url; do
    [ -n "$file" ] && fetch "$file" "$sha" "$url"
done <<<"$PACKAGES"

run_parallel build_expat build_unibreak build_fribidi build_freetype build_harfbuzz
run_parallel build_fontconfig
run_parallel build_libass
link_shared

mkdir -p "$PROJECT/app/src/main/cpp/ass"
cp "$PREFIX"/include/ass/*.h "$PROJECT/app/src/main/cpp/ass/"
cp "$WORK/libass.so" "$PROJECT/app/jniLibs/arm64-v8a/libass.so"
echo "已更新 app/jniLibs/arm64-v8a/libass.so 和 app/src/main/cpp/ass"
