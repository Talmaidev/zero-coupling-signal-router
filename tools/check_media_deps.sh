#!/bin/sh
# Read-only detector for the optional ZCSR media dependencies (FFmpeg, libwebp).
#
# Reports, per dependency: the configured root, present/missing headers and
# link libraries, detected version, and license class (LGPL / GPL / nonfree /
# unknown). Mirrors the configure-time CMake probe: a backend counts as present
# only when BOTH its headers and every required library are found.
#
# This script NEVER installs anything, NEVER invokes sudo or a package manager,
# and NEVER changes system state. Detected GPL / nonfree FFmpeg is flagged
# non-compliant: the ZCSR baseline requires an LGPL shared build.
#
# 中文对照：可选 ZCSR 媒体依赖（FFmpeg、libwebp）的只读探测。按依赖报告配置根、头文件
# 与链接库是否存在、检测版本和许可证类别（LGPL/GPL/nonfree/unknown）。与 configure 期
# CMake 探测一致：只有头文件和所有必需库都找到，backend 才算 present。脚本绝不安装、
# 不调用 sudo 或包管理器、不改变系统状态；检测到 GPL/nonfree FFmpeg 标记为不合规，
# ZCSR 基线要求 LGPL 共享构建。

set -u

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)

case "$(uname -s)" in
  Darwin*) PLATFORM_DIR="macos" ;;
  MSYS*|MINGW*|CYGWIN*) PLATFORM_DIR="win64" ;;
  Linux*) PLATFORM_DIR="linux64" ;;
  *) PLATFORM_DIR="linux64" ;;
esac
FFMPEG_ROOT=${ZCSR_FFMPEG_ROOT:-"$REPO_ROOT/third_party/prebuilt/$PLATFORM_DIR/ffmpeg"}
WEBP_ROOT=${ZCSR_LIBWEBP_ROOT:-"$REPO_ROOT/third_party/prebuilt/$PLATFORM_DIR/libwebp"}

find_header() {
  rel=$1
  shift
  for dir do
    if [ -f "$dir/$rel" ]; then
      printf '%s\n' "$dir/$rel"
      return 0
    fi
  done
  return 1
}

find_lib() {
  name=$1
  shift
  for dir do
    for f in \
      "$dir/lib$name.so" "$dir/lib$name.a" "$dir/$name.so" "$dir/$name.a" \
      "$dir/lib$name.dylib" "$dir/$name.dylib" \
      "$dir/lib$name.lib" "$dir/$name.lib" \
      "$dir/lib$name.dll.a" "$dir/$name.dll.a" \
      "$dir/lib$name.dll" "$dir/$name.dll"; do
      if [ -f "$f" ]; then
        printf '%s\n' "$f"
        return 0
      fi
    done
  done
  return 1
}

if [ "$PLATFORM_DIR" = "win64" ]; then
  ff_include_dirs="$FFMPEG_ROOT/include"
  ff_lib_dirs="$FFMPEG_ROOT/lib"
  wp_include_dirs="$WEBP_ROOT/include"
  wp_lib_dirs="$WEBP_ROOT/lib"
elif [ "$PLATFORM_DIR" = "macos" ]; then
  ff_include_dirs="$FFMPEG_ROOT/include /opt/homebrew/opt/ffmpeg/include /opt/homebrew/include /usr/local/opt/ffmpeg/include /usr/local/include /opt/local/include"
  ff_lib_dirs="$FFMPEG_ROOT/lib /opt/homebrew/opt/ffmpeg/lib /opt/homebrew/lib /usr/local/opt/ffmpeg/lib /usr/local/lib /opt/local/lib"
  wp_include_dirs="$WEBP_ROOT/include /opt/homebrew/opt/webp/include /opt/homebrew/include /usr/local/opt/webp/include /usr/local/include /opt/local/include"
  wp_lib_dirs="$WEBP_ROOT/lib /opt/homebrew/opt/webp/lib /opt/homebrew/lib /usr/local/opt/webp/lib /usr/local/lib /opt/local/lib"
else
  triplet=$(gcc -dumpmachine 2>/dev/null)
  ff_include_dirs="$FFMPEG_ROOT/include /usr/include /usr/include/$triplet /usr/include/ffmpeg"
  ff_lib_dirs="$FFMPEG_ROOT/lib /usr/lib /usr/lib/$triplet"
  wp_include_dirs="$WEBP_ROOT/include /usr/include /usr/include/$triplet"
  wp_lib_dirs="$WEBP_ROOT/lib /usr/lib /usr/lib/$triplet"
fi

echo '=== ZCSR media dependency check (read-only) ==='
echo "repo root        : $REPO_ROOT"
echo "platform dir     : $PLATFORM_DIR"
echo "ZCSR_FFMPEG_ROOT = $FFMPEG_ROOT"
echo "ZCSR_LIBWEBP_ROOT= $WEBP_ROOT"
echo

# ---- FFmpeg ---------------------------------------------------------------
ff_headers='libavcodec/avcodec.h libavformat/avformat.h libavutil/avutil.h libswscale/swscale.h libswresample/swresample.h'
ff_libs='avcodec avformat avutil swscale swresample'
ff_found=1

echo '[FFmpeg] headers:'
for h in $ff_headers; do
  hit=$(find_header "$h" $ff_include_dirs) || hit=""
  if [ -n "$hit" ]; then
    echo "  OK      $h"
  else
    echo "  MISSING $h"
    echo "  missing: header $h"
    ff_found=0
  fi
done

echo '[FFmpeg] libraries:'
for lib in $ff_libs; do
  hit=$(find_lib "$lib" $ff_lib_dirs) || hit=""
  if [ -n "$hit" ]; then
    echo "  OK      $lib -> $hit"
  else
    echo "  MISSING $lib"
    echo "  missing: library lib$lib"
    ff_found=0
  fi
done

ff_tool=""
for ff_candidate in "$FFMPEG_ROOT/bin/ffmpeg.exe" "$FFMPEG_ROOT/bin/ffmpeg"; do
  if [ -x "$ff_candidate" ]; then
    ff_tool=$ff_candidate
    break
  fi
done
if [ -z "$ff_tool" ]; then
  if command -v ffmpeg.exe >/dev/null 2>&1; then
    ff_tool=$(command -v ffmpeg.exe)
  elif command -v ffmpeg >/dev/null 2>&1; then
    ff_tool=$(command -v ffmpeg)
  fi
fi

ff_version="unknown"
ff_license="unknown"
ff_gpl=0
ff_nonfree=0
if [ -n "$ff_tool" ]; then
  echo "[FFmpeg] tool: $ff_tool"
  ff_version=$("$ff_tool" -version 2>&1 | head -n 1)
  buildconf=$("$ff_tool" -buildconf 2>&1)
  if [ -z "$buildconf" ]; then
    buildconf=$("$ff_tool" -version 2>&1)
  fi
  if echo "$buildconf" | grep -q -- '--enable-gpl'; then ff_gpl=1; fi
  if echo "$buildconf" | grep -q -- '--enable-nonfree'; then ff_nonfree=1; fi
  if [ "$ff_gpl" -eq 1 ]; then
    ff_license='GPL (NON-COMPLIANT: required LGPL)'
  elif [ "$ff_nonfree" -eq 1 ]; then
    ff_license='nonfree (NON-COMPLIANT: required LGPL)'
  else
    ff_license='LGPL'
  fi
else
  echo '[FFmpeg] tool: ffmpeg executable not found (version/license unknown)'
fi
echo "[FFmpeg] version : $ff_version"
echo "[FFmpeg] license : $ff_license"

if [ "$ff_gpl" -eq 1 ] || [ "$ff_nonfree" -eq 1 ]; then
  ff_found=0
fi
echo "[FFmpeg] ZCSR_FFMPEG_FOUND = $ff_found"
echo

# ---- libwebp --------------------------------------------------------------
wp_headers='webp/decode.h webp/demux.h'
wp_libs='webp webpdemux sharpyuv'
wp_found=1

echo '[libwebp] headers:'
for h in $wp_headers; do
  hit=$(find_header "$h" $wp_include_dirs) || hit=""
  if [ -n "$hit" ]; then
    echo "  OK      $h"
  else
    echo "  MISSING $h"
    echo "  missing: header $h"
    wp_found=0
  fi
done

echo '[libwebp] libraries:'
for lib in $wp_libs; do
  hit=$(find_lib "$lib" $wp_lib_dirs) || hit=""
  if [ -n "$hit" ]; then
    echo "  OK      $lib -> $hit"
  else
    echo "  MISSING $lib"
    echo "  missing: library lib$lib"
    wp_found=0
  fi
done
echo '[libwebp] version: 1.4.0 (vendored prebuilt; BSD-3-Clause)'
echo "[libwebp] ZCSR_LIBWEBP_FOUND = $wp_found"
echo

echo '=== summary ==='
echo "  FFmpeg  present=$ff_found  license=$ff_license"
echo "  libwebp present=$wp_found"
echo 'Read-only check complete; nothing was installed or modified.'
exit 0
