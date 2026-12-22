#!/usr/bin/env bash
# Zero-heap audit: list heap-allocation / free calls in zcsr-owned module
# sources, tagged by ownership. Read-only: this script never edits, builds, or
# deletes anything. Repository root is derived from this script's location; no
# machine-specific absolute path is hardcoded.
#
# The audit keys on the identifier directly followed by "(", so identifiers
# that merely contain "malloc"/"free" (own pool helpers, arena callbacks,
# `atomic_is_lock_free`, library `*_free` context APIs) are not mistaken for
# libc heap calls.
#
# Tags:
#   OWN_LIBC                 direct libc malloc/calloc/realloc/strdup/free in
#                            zcsr-owned source (zero-heap violation unless an
#                            accepted DEV-xxx exception applies)
#   OWN_STATE_VIA_ALLOCATOR  a zcsr-owned state struct allocated through a
#                            third-party allocator wrapper. Per the zero-heap
#                            boundary this stays zcsr ownership; handing the
#                            pointer to a library does not relocate the duty.
#   THIRD_PARTY_MANAGED      memory allocated/released through a third-party
#                            library raw allocator for library-owned scratch
#   THIRD_PARTY_API          library/OS context object released through the
#                            library's own free/close API (not a libc call)
#   NON_ALLOCATOR_IDENT      own helper / arena callback / other identifier
#                            whose name contains malloc/free; no heap call
#   COMMENT                  prose mention only; no call
#   VENDORED                 inside a vendored third_party subtree. Excluded
#                            from the zcsr audit by policy; listed for visibility
#
# Usage:
#   tools/heap_audit.sh            human-readable inventory, exit 0
#   tools/heap_audit.sh --strict   exit 1 if any OWN_LIBC / OWN_STATE_VIA_ALLOCATOR
#                                  hit remains (CI gate mode)
#
# 中文对照：零堆审计，按归属标签列出 zcsr 自有模块源码中的堆分配/释放调用；只读，不编辑、
# 构建或删除任何内容。仓库根从脚本位置推导，不硬编码机器相关绝对路径。审计以标识符后
# 紧跟 `(` 为键，避免把名称含 malloc/free 的自有池辅助函数、arena 回调或库 `*_free`
# context API 误判为 libc 堆调用。标签含义、严格模式与用法见上方英文说明。
set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"

STRICT=0
[ "${1:-}" = "--strict" ] && STRICT=1

# Explicit per-callsite overlay for the ambiguous third-party-allocator wrapper
# calls. Key: "<repo-relative path>:<line>". Callsites not listed here fall back
# to the heuristics below.
declare -A OVERLAY=(
  ["modules/music/music_ffmpeg.c:108"]="OWN_STATE_VIA_ALLOCATOR"
  ["modules/music/music_ffmpeg.c:306"]="OWN_STATE_VIA_ALLOCATOR"
  ["modules/music/music_ffmpeg.c:115"]="THIRD_PARTY_MANAGED"
  ["modules/music/music_ffmpeg.c:119"]="THIRD_PARTY_MANAGED"
  ["modules/music/music_ffmpeg.c:303"]="THIRD_PARTY_MANAGED"
)

LIBC_ALLOC="malloc calloc realloc strdup strndup free"
FF_RAW_ALLOC="av_malloc av_mallocz av_calloc av_realloc av_free"
LIB_API_FREE="CoTaskMemFree FreeLibrary XFree XFreeCursor XFreeColormap XFreePixmap \
XRRFreeCrtcInfo XRRFreeOutputInfo XRRFreeScreenResources av_packet_free av_frame_free \
swr_free avio_context_free avcodec_free_context avformat_close_input sws_freeContext \
avformat_free_context"

ALLOC_PATTERN='[A-Za-z_][A-Za-z0-9_]*[[:space:]]*\('

is_comment() {
  case "$1" in
    \*|/*|//*) return 0 ;;
  esac
  return 1
}

contains_word() {
  local word="$1"; shift
  local w
  for w in "$@"; do [ "$w" = "$word" ] && return 0; done
  return 1
}

own=0
own_state=0
third=0
third_api=0
non_alloc=0
comment=0
vendored=0

while IFS= read -r f; do
  rel="${f#"${REPO_ROOT}/"}"
  while IFS= read -r line_hit; do
    [ -z "$line_hit" ] && continue
    line_no="${line_hit%%:*}"
    code="${line_hit#*:}"
    trimmed="$(printf '%s' "$code" | sed 's/^[[:space:]]*//')"
    key="${rel}:${line_no}"

    if [ "$rel" != "${rel#*third_party/}" ]; then
      tag="VENDORED"; vendored=$((vendored + 1))
    elif [ -n "${OVERLAY[$key]:-}" ]; then
      tag="${OVERLAY[$key]}"
    elif is_comment "$trimmed"; then
      tag="COMMENT"
    else
      tag="NON_ALLOCATOR_IDENT"
      code_nc="$(printf '%s' "$code" | sed 's://.*$::')"
      for ident in $(printf '%s' "$code_nc" | grep -oE '[A-Za-z_][A-Za-z0-9_]*[[:space:]]*\(' | sed 's/[[:space:]]*(//'); do
        if contains_word "$ident" $LIBC_ALLOC; then
          tag="OWN_LIBC"; break
        elif contains_word "$ident" $FF_RAW_ALLOC; then
          tag="THIRD_PARTY_MANAGED"; break
        elif contains_word "$ident" $LIB_API_FREE; then
          tag="THIRD_PARTY_API"; break
        fi
      done
    fi

    case "$tag" in
      OWN_LIBC) own=$((own + 1)) ;;
      OWN_STATE_VIA_ALLOCATOR) own_state=$((own_state + 1)) ;;
      THIRD_PARTY_MANAGED) third=$((third + 1)) ;;
      THIRD_PARTY_API) third_api=$((third_api + 1)) ;;
      NON_ALLOCATOR_IDENT) non_alloc=$((non_alloc + 1)) ;;
      COMMENT) comment=$((comment + 1)) ;;
    esac

    printf '[%-24s] %s:%s: %s\n' "$tag" "$rel" "$line_no" "$trimmed"
  done < <(grep -nE "$ALLOC_PATTERN" "$f" | grep -E 'malloc|calloc|realloc|strdup|strndup|free' || true)
done < <(find "$REPO_ROOT/modules" -type f \( -name '*.c' -o -name '*.m' -o -name '*.cpp' -o -name '*.h' -o -name '*.hpp' \) | sort)

printf '\n-- summary --\n'
printf 'OWN_LIBC                 : %d\n' "$own"
printf 'OWN_STATE_VIA_ALLOCATOR  : %d\n' "$own_state"
printf 'THIRD_PARTY_MANAGED      : %d\n' "$third"
printf 'THIRD_PARTY_API          : %d\n' "$third_api"
printf 'NON_ALLOCATOR_IDENT      : %d\n' "$non_alloc"
printf 'COMMENT (no call)        : %d\n' "$comment"
printf 'VENDORED (excluded)      : %d\n' "$vendored"

if [ "$STRICT" -ne 0 ] && { [ "$own" -ne 0 ] || [ "$own_state" -ne 0 ]; }; then
  printf '\nFAIL: %d own-code heap call(s) remain (see tags OWN_LIBC / OWN_STATE_VIA_ALLOCATOR)\n' \
    "$((own + own_state))"
  exit 1
fi
exit 0
