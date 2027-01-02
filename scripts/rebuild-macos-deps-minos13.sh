#!/bin/bash
# Rebuild the bundled third-party dylibs with MACOSX_DEPLOYMENT_TARGET=13.0 so
# the app bundle's LSMinimumSystemVersion floor stays at 13.0 (no Finder "no
# entry" sign on older macOS). Custom-prefix Homebrew on the build Mac cannot
# pour/build bottles, so this builds the exact Cellar versions from source and
# swaps the dylibs in place (headers/ABI unchanged, install_name preserved).
#
# Usage: bash scripts/rebuild-macos-deps-minos13.sh [--only pkg1,pkg2]
# Per-library failures are reported at the end; successful swaps are immediate.
set -uo pipefail

export MACOSX_DEPLOYMENT_TARGET=13.0
export CMAKE_OSX_DEPLOYMENT_TARGET=13.0
export PATH="$HOME/homebrew/bin:$HOME/janus-deps/bin:$HOME/.local/bin:$HOME/.ashterm-tools/bin:/usr/bin:/bin:/usr/sbin:/sbin:$PATH"
export CMAKE_PREFIX_PATH="$HOME/homebrew:$HOME/homebrew/opt/libarchive:$HOME/janus-deps"
export PKG_CONFIG_PATH="$HOME/homebrew/lib/pkgconfig:$HOME/janus-deps/lib/pkgconfig"
export ACLOCAL_PATH="$HOME/janus-deps/share/aclocal:$HOME/homebrew/share/aclocal"

BREW="$HOME/homebrew"
JDEPS="$HOME/janus-deps"
SRC="$JDEPS/src"
WORK="$JDEPS/work/minos13"
STAGE="$WORK/stage"
JOBS="$(sysctl -n hw.ncpu)"
ONLY="${2:-}"
mkdir -p "$SRC" "$WORK" "$STAGE"

FAILED=()
DONE=()

fetch() { # name url
  local f="$SRC/$1"
  if [ ! -f "$f" ]; then
    echo "==> fetch $1"
    curl -fsSL --retry 5 --retry-all-errors -C - -o "$f.part" "$2" || { rm -f "$f.part"; return 1; }
    mv "$f.part" "$f"
  fi
}
unpack() { # dir archive
  rm -rf "$WORK/$1"
  mkdir -p "$WORK/$1"
  tar -xf "$SRC/$2" -C "$WORK/$1" --strip-components=1
}
cmake_build() { # name srcsubdir extra...
  local name="$1"; shift
  local sub="$1"; shift
  cmake -S "$WORK/$name/$sub" -B "$WORK/$name/b" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 \
    -DCMAKE_INSTALL_PREFIX="$STAGE/$name" -DBUILD_SHARED_LIBS=ON \
    -DBUILD_TESTING=OFF "$@" > "$WORK/$name/configure.log" 2>&1 || return 1
  cmake --build "$WORK/$name/b" --parallel "$JOBS" > "$WORK/$name/build.log" 2>&1 || return 1
  cmake --install "$WORK/$name/b" > "$WORK/$name/install.log" 2>&1 || return 1
}
autotools_build() { # name extra_configure_args...
  local name="$1"; shift
  ( cd "$WORK/$name" && autoreconf -fi > "$WORK/$name/autoreconf.log" 2>&1 \
    && ./configure --prefix="$STAGE/$name" --disable-static --enable-shared \
       --disable-dependency-tracking "$@" > "$WORK/$name/configure.log" 2>&1 \
    && make -j"$JOBS" > "$WORK/$name/build.log" 2>&1 \
    && make install > "$WORK/$name/install.log" 2>&1 )
}
swap_cellar() { # pkg version
  local pkg="$1" ver="$2"
  local cellar="$BREW/Cellar/$pkg/$ver/lib"
  local staged="$STAGE/$pkg/lib"
  [ -d "$cellar" ] || { echo "  cellar missing: $cellar"; return 1; }
  [ -d "$staged" ] || { echo "  stage missing: $staged"; return 1; }
  local n=0
  for dy in "$staged"/*.dylib; do
    [ -f "$dy" ] || continue
    local base="$(basename "$dy")"
    # match the real (non-symlink) cellar dylib by version-suffix family
    local target=""
    for cand in "$cellar"/*.dylib; do
      [ -L "$cand" ] && continue
      case "$(basename "$cand")" in
        "$base"|"$base".*) target="$cand"; break ;;
      esac
    done
    if [ -z "$target" ]; then
      # e.g. staged libjxl.dylib vs cellar libjxl.0.13.0.dylib
      local stem="${base%.dylib}"
      for cand in "$cellar"/*.dylib; do
        [ -L "$cand" ] && continue
        case "$(basename "$cand")" in "$stem".*) target="$cand"; break ;; esac
      done
    fi
    [ -n "$target" ] || { echo "  no cellar match for $base"; continue; }
    local id="$(otool -D "$target" | tail -1)"
    cp -f "$dy" "$target"
    install_name_tool -id "$id" "$target" 2>/dev/null || true
    codesign -f -s - "$target" 2>/dev/null || true
    n=$((n+1))
  done
  echo "  swapped $n dylib(s) into $pkg/$ver"
  [ "$n" -gt 0 ]
}
run() { # pkg buildfn
  local pkg="$1"; shift
  if [ -n "$ONLY" ] && [[ ",$ONLY," != *",$pkg,"* ]]; then return 0; fi
  echo "==> $pkg"
  if "$@"; then DONE+=("$pkg"); else FAILED+=("$pkg"); echo "  FAILED (see $WORK/$pkg/*.log)"; fi
}

# ---- order: leaves first ----
b_brotli() { fetch brotli-1.2.1.tar.gz https://github.com/google/brotli/archive/refs/tags/v1.2.1.tar.gz && unpack brotli brotli-1.2.1.tar.gz && cmake_build brotli . -DBROTLI_BUNDLED_MODE=OFF && swap_cellar brotli 1.2.1; }
b_b2() { fetch libb2-0.98.1.tar.gz https://github.com/BLAKE2/libb2/releases/download/v0.98.1/libb2-0.98.1.tar.gz && unpack libb2 libb2-0.98.1.tar.gz && autotools_build libb2 && swap_cellar libb2 0.98.1; }
b_lz4() { fetch lz4-1.12.0.tar.gz https://github.com/lz4/lz4/archive/refs/tags/v1.12.0.tar.gz && unpack lz4 lz4-1.12.0.tar.gz && cmake_build lz4 build/cmake -DLZ4_BUILD_CLI=OFF -DLZ4_BUILD_LEGACY_LZ4C=OFF && swap_cellar lz4 1.12.0; }
b_xz() { fetch xz-5.8.5.tar.gz https://github.com/tukaani-project/xz/releases/download/v5.8.5/xz-5.8.5.tar.gz && unpack xz xz-5.8.5.tar.gz && cmake_build xz . -DXZ_TOOL_XZ=OFF -DXZ_TOOL_XZDEC=OFF -DXZ_TOOL_LZMADEC=OFF -DXZ_TOOL_LZMAINFO=OFF -DXZ_TOOL_SCRIPTS=OFF -DXZ_DOC=OFF && swap_cellar xz 5.8.5; }
b_zstd() { fetch zstd-1.6.0.tar.gz https://github.com/facebook/zstd/releases/download/v1.6.0/zstd-1.6.0.tar.gz && unpack zstd zstd-1.6.0.tar.gz && cmake_build zstd build/cmake -DZSTD_BUILD_PROGRAMS=OFF -DZSTD_BUILD_TESTS=OFF -DZSTD_BUILD_CONTRIB=OFF && swap_cellar zstd 1.6.0; }
b_jpeg() { fetch libjpeg-turbo-3.2.2.tar.gz https://github.com/libjpeg-turbo/libjpeg-turbo/releases/download/3.2.2/libjpeg-turbo-3.2.2.tar.gz && unpack jpeg-turbo libjpeg-turbo-3.2.2.tar.gz && cmake_build jpeg-turbo . -DENABLE_STATIC=OFF -DWITH_TOOLS=OFF -DWITH_TESTS=OFF && swap_cellar jpeg-turbo 3.2.2; }
b_hwy() { fetch highway-1.4.0.tar.gz https://github.com/google/highway/releases/download/1.4.0/highway-1.4.0.tar.gz && unpack highway highway-1.4.0.tar.gz && cmake_build highway . -DHWY_ENABLE_TESTS=OFF -DHWY_ENABLE_EXAMPLES=OFF -DHWY_ENABLE_CONTRIB=OFF && swap_cellar highway 1.4.0; }
b_lcms2() { fetch lcms2-2.20.tar.gz https://github.com/mm2/Little-CMS/releases/download/lcms2.20/lcms2-2.20.tar.gz && unpack little-cms2 lcms2-2.20.tar.gz && autotools_build little-cms2 && swap_cellar little-cms2 2.20; }
b_de265() { fetch libde265-1.1.3.tar.gz https://github.com/strukturag/libde265/releases/download/v1.1.3/libde265-1.1.3.tar.gz && unpack libde265 libde265-1.1.3.tar.gz && cmake_build libde265 . -DENABLE_SDL=OFF -DBUILD_DECODER=ON && swap_cellar libde265 1.1.3; }
b_webp() { fetch libwebp-1.6.0.tar.gz https://github.com/webmproject/libwebp/archive/refs/tags/v1.6.0.tar.gz && unpack webp libwebp-1.6.0.tar.gz && cmake_build webp . -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF && swap_cellar webp 1.6.0; }
b_archive() { fetch libarchive-3.8.12.tar.gz https://github.com/libarchive/libarchive/releases/download/v3.8.12/libarchive-3.8.12.tar.gz && unpack libarchive libarchive-3.8.12.tar.gz && cmake_build libarchive . -DENABLE_TEST=OFF -DENABLE_TAR=OFF -DENABLE_CPIO=OFF -DENABLE_CAT=OFF -DENABLE_ACL=OFF -DENABLE_ICONV=OFF -DENABLE_EXPAT=OFF -DENABLE_LIBB2=ON -DENABLE_LZ4=ON -DENABLE_ZSTD=ON -DENABLE_LZMA=ON -DENABLE_BZip2=OFF -DENABLE_LIBXML2=OFF && swap_cellar libarchive 3.8.12; }
b_raw() { fetch LibRaw-0.22.3.tar.gz https://github.com/LibRaw/LibRaw/archive/refs/tags/0.22.3.tar.gz && unpack libraw LibRaw-0.22.3.tar.gz && autotools_build libraw && swap_cellar libraw 0.22.3; }
b_omp() { fetch llvmorg-23.1.8.tar.gz https://github.com/llvm/llvm-project/archive/refs/tags/llvmorg-23.1.8.tar.gz && rm -rf "$WORK/libomp" && mkdir -p "$WORK/libomp/mono" && tar -xzf "$SRC/llvmorg-23.1.8.tar.gz" -C "$WORK/libomp/mono" --strip-components=1 "llvm-project-llvmorg-23.1.8/cmake" "llvm-project-llvmorg-23.1.8/runtimes" "llvm-project-llvmorg-23.1.8/llvm" "llvm-project-llvmorg-23.1.8/openmp" "llvm-project-llvmorg-23.1.8/third-party" && cmake -S "$WORK/libomp/mono/runtimes" -B "$WORK/libomp/b" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 -DLLVM_ENABLE_RUNTIMES=openmp -DLLVM_INCLUDE_TESTS=OFF -DOPENMP_ENABLE_LIBOMPTARGET=OFF -DLIBOMP_ENABLE_SHARED=ON -DLIBOMP_INSTALL_ALIASES=OFF -DCMAKE_INSTALL_PREFIX="$STAGE/libomp" > "$WORK/libomp/configure.log" 2>&1 && cmake --build "$WORK/libomp/b" --parallel "$JOBS" > "$WORK/libomp/build.log" 2>&1 && cmake --install "$WORK/libomp/b" > "$WORK/libomp/install.log" 2>&1 && swap_cellar libomp 23.1.8; }
b_vmaf() { fetch vmaf-3.2.1.tar.gz https://github.com/Netflix/vmaf/archive/refs/tags/v3.2.1.tar.gz && unpack libvmaf vmaf-3.2.1.tar.gz && ( cd "$WORK/libvmaf/libvmaf" && meson setup b --prefix="$STAGE/libvmaf" --buildtype=release -Denable_tests=false -Denable_docs=false > "$WORK/libvmaf/configure.log" 2>&1 && ninja -C b -j"$JOBS" > "$WORK/libvmaf/build.log" 2>&1 && ninja -C b install > "$WORK/libvmaf/install.log" 2>&1 ) && swap_cellar libvmaf 3.2.1; }
b_aom() { fetch aom-3.15.3.tar.gz https://aomedia.googlesource.com/aom/+archive/v3.15.3.tar.gz && rm -rf "$WORK/aom" && mkdir -p "$WORK/aom" && tar -xzf "$SRC/aom-3.15.3.tar.gz" -C "$WORK/aom" && cmake_build aom . -DENABLE_TESTS=OFF -DENABLE_EXAMPLES=OFF -DENABLE_DOCS=OFF -DENABLE_TOOLS=OFF -DCONFIG_AV1_ENCODER=1 -DCONFIG_AV1_DECODER=1 && swap_cellar aom 3.15.3; }
b_x265() { fetch x265_4.4.tar.gz https://github.com/Multicorewareinc/x265/releases/download/4.4/x265_4.4.tar.gz && unpack x265 x265_4.4.tar.gz && cmake_build x265 source -DENABLE_CLI=OFF -DENABLE_TESTS=OFF && swap_cellar x265 4.4 && nm -gU "$BREW/Cellar/x265/4.4/lib/libx265.224.dylib" | grep -q x265_api_get_224; }
b_jxl() { fetch libjxl-0.13.0.tar.gz https://github.com/libjxl/libjxl/archive/refs/tags/v0.13.0.tar.gz && unpack jpeg-xl libjxl-0.13.0.tar.gz && cmake_build jpeg-xl . -DJPEGXL_ENABLE_BENCHMARK=OFF -DJPEGXL_ENABLE_EXAMPLES=OFF -DJPEGXL_ENABLE_MANPAGES=OFF -DJPEGXL_ENABLE_SJPEG=OFF -DJPEGXL_ENABLE_OPENEXR=OFF -DJPEGXL_ENABLE_PLUGINS=OFF -DJPEGXL_ENABLE_TOOLS=OFF -DJPEGXL_ENABLE_JNI=OFF -DJPEGXL_ENABLE_DOXYGEN=OFF -DBUILD_TESTING=OFF -DJPEGXL_ENABLE_SKCMS=OFF -DJPEGXL_FORCE_SYSTEM_BROTLI=ON -DJPEGXL_FORCE_SYSTEM_HWY=ON -DJPEGXL_FORCE_SYSTEM_LCMS2=ON -DJPEGXL_FORCE_SYSTEM_LIBJPEG=ON -DJPEGXL_FORCE_SYSTEM_LIBPNG=ON -DJPEGXL_FORCE_SYSTEM_ZLIB=ON && swap_cellar jpeg-xl 0.13.0; }
b_tiff() { fetch tiff-4.7.2.tar.gz https://gitlab.com/libtiff/libtiff/-/archive/v4.7.2/libtiff-v4.7.2.tar.gz && unpack libtiff tiff-4.7.2.tar.gz && cmake_build libtiff . -Dtiff-tools=OFF -Dtiff-tests=OFF -Dtiff-contrib=OFF -Dtiff-docs=OFF -Dtiff-deprecated=OFF && swap_cellar libtiff 4.7.2; }

# janus-deps libraries (installed directly into ~/janus-deps, no Cellar swap)
b_exif() { unpack libexif libexif-0.6.25.tar.gz && ( cd "$WORK/libexif" && ./configure --prefix="$JDEPS" --disable-static --enable-shared --disable-dependency-tracking --disable-nls > "$WORK/libexif/configure.log" 2>&1 && make -j"$JOBS" > "$WORK/libexif/build.log" 2>&1 && make install > "$WORK/libexif/install.log" 2>&1 ); }
b_heif() { rm -rf "$WORK/libheif13" && mkdir -p "$WORK/libheif13" && tar -xf "$SRC/libheif-1.23.7.tar.gz" -C "$WORK/libheif13" --strip-components=1 && cmake -S "$WORK/libheif13" -B "$WORK/libheif13/b" -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=13.0 -DCMAKE_PREFIX_PATH="$BREW;$JDEPS" -DCMAKE_INSTALL_PREFIX="$JDEPS" -DCMAKE_INSTALL_NAME_DIR="@rpath" -DBUILD_TESTING=OFF -DWITH_EXAMPLES=OFF -DWITH_GDK_PIXBUF=OFF -DWITH_LIBDE265=ON -DWITH_X265=ON -DWITH_AOM_DECODER=ON -DWITH_AOM_ENCODER=ON -DWITH_LIBSHARPYUV=ON -DWITH_UNCOMPRESSED_CODEC=ON -DWITH_HEADER_COMPRESSION=ON > "$WORK/libheif13/configure.log" 2>&1 && cmake --build "$WORK/libheif13/b" --parallel "$JOBS" > "$WORK/libheif13/build.log" 2>&1 && cmake --install "$WORK/libheif13/b" > "$WORK/libheif13/install.log" 2>&1; }
run libexif b_exif
run libheif b_heif

b_deflate() { fetch libdeflate-1.27.tar.gz https://github.com/ebiggers/libdeflate/releases/download/v1.27/libdeflate-1.27.tar.gz && unpack libdeflate libdeflate-1.27.tar.gz && cmake_build libdeflate . -DLIBDEFLATE_BUILD_STATIC_LIB=OFF -DLIBDEFLATE_BUILD_GZIP=OFF -DLIBDEFLATE_BUILD_SHARED_LIB=ON && swap_cellar libdeflate 1.27; }
run libdeflate b_deflate

run brotli b_brotli
run libb2 b_b2
run lz4 b_lz4
run xz b_xz
run zstd b_zstd
run jpeg-turbo b_jpeg
run highway b_hwy
run little-cms2 b_lcms2
run libde265 b_de265
run webp b_webp
run libarchive b_archive
run libraw b_raw
run libomp b_omp
run libvmaf b_vmaf
run aom b_aom
run x265 b_x265
run jpeg-xl b_jxl
run libtiff b_tiff

echo ""
echo "==== minos13 rebuild summary ===="
echo "OK: ${DONE[*]:-none}"
echo "FAILED: ${FAILED[*]:-none}"
[ "${#FAILED[@]}" -eq 0 ]
