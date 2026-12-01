<#
.SYNOPSIS
    Zero-heap audit: list heap-allocation / free calls in zcsr-owned module
    sources, tagged by ownership.

.DESCRIPTION
    Read-only. Repository root is derived from this script's location; no
    machine-specific absolute path is hardcoded. Mirrors tools/heap_audit.sh.

    The audit keys on the identifier directly followed by "(", so identifiers
    that merely contain "malloc"/"free" (own pool helpers, arena callbacks,
    `atomic_is_lock_free`, library `*_free` context APIs) are not mistaken for
    libc heap calls.

    Tags:
      OWN_LIBC                 direct libc malloc/calloc/realloc/strdup/free
      OWN_STATE_VIA_ALLOCATOR  zcsr-owned state struct via a third-party
                               allocator wrapper (still zcsr ownership)
      THIRD_PARTY_MANAGED      library raw allocator for library-owned scratch
      THIRD_PARTY_API          library/OS context object released via its own API
      NON_ALLOCATOR_IDENT      own helper / arena callback; no heap call
      COMMENT                  prose mention only, no call
      VENDORED                 inside a vendored third_party subtree (excluded)

.PARAMETER Strict
    Exit 1 when any OWN_LIBC / OWN_STATE_VIA_ALLOCATOR hit remains (CI gate).

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File .\tools\heap_audit.ps1
#>
[CmdletBinding()]
param(
    [switch]$Strict
)

$ErrorActionPreference = 'Stop'

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path

# Explicit per-callsite overlay for the ambiguous third-party-allocator wrapper
# calls. Key: "<repo-relative path>:<line>".
$Overlay = @{
    'modules/music/music_ffmpeg.c:108' = 'OWN_STATE_VIA_ALLOCATOR'
    'modules/music/music_ffmpeg.c:306' = 'OWN_STATE_VIA_ALLOCATOR'
    'modules/music/music_ffmpeg.c:115' = 'THIRD_PARTY_MANAGED'
    'modules/music/music_ffmpeg.c:119' = 'THIRD_PARTY_MANAGED'
    'modules/music/music_ffmpeg.c:303' = 'THIRD_PARTY_MANAGED'
}

$LibcAlloc = @('malloc', 'calloc', 'realloc', 'strdup', 'strndup', 'free')
$FfRawAlloc = @('av_malloc', 'av_mallocz', 'av_calloc', 'av_realloc', 'av_free')
$LibApiFree = @('CoTaskMemFree', 'FreeLibrary', 'XFree', 'XFreeCursor', 'XFreeColormap',
    'XFreePixmap', 'XRRFreeCrtcInfo', 'XRRFreeOutputInfo', 'XRRFreeScreenResources',
    'av_packet_free', 'av_frame_free', 'swr_free', 'avio_context_free',
    'avcodec_free_context', 'avformat_close_input', 'sws_freeContext', 'avformat_free_context')

$counts = [ordered]@{
    OWN_LIBC = 0
    OWN_STATE_VIA_ALLOCATOR = 0
    THIRD_PARTY_MANAGED = 0
    THIRD_PARTY_API = 0
    NON_ALLOCATOR_IDENT = 0
    COMMENT = 0
    VENDORED = 0
}

$files = Get-ChildItem -Recurse -File (Join-Path $RepoRoot 'modules') |
    Where-Object { $_.Extension -in '.c', '.m', '.cpp', '.h', '.hpp' } |
    Sort-Object FullName

foreach ($file in $files) {
    $rel = $file.FullName.Substring($RepoRoot.Length + 1) -replace '\\', '/'
    $lineNo = 0
    foreach ($line in Get-Content -LiteralPath $file.FullName) {
        $lineNo++
        if ($line -notmatch 'malloc|calloc|realloc|strdup|strndup|free') { continue }
        $trimmed = $line.TrimStart()
        $key = "$rel`:$lineNo"

        if ($rel -match 'third_party/') {
            $tag = 'VENDORED'
        } elseif ($Overlay.ContainsKey($key)) {
            $tag = $Overlay[$key]
        } elseif ($trimmed -match '^(\*|/\*|//)') {
            $tag = 'COMMENT'
        } else {
            $tag = 'NON_ALLOCATOR_IDENT'
            $codeNc = $line -replace '//.*$', ''
            $idents = [regex]::Matches($codeNc, '([A-Za-z_][A-Za-z0-9_]*)\s*\(') |
                ForEach-Object { $_.Groups[1].Value }
            foreach ($ident in $idents) {
                if ($LibcAlloc -contains $ident) { $tag = 'OWN_LIBC'; break }
                elseif ($FfRawAlloc -contains $ident) { $tag = 'THIRD_PARTY_MANAGED'; break }
                elseif ($LibApiFree -contains $ident) { $tag = 'THIRD_PARTY_API'; break }
            }
        }

        $counts[$tag]++
        '{0,-24} {1}:{2}: {3}' -f $tag, $rel, $lineNo, $trimmed
    }
}

''
'-- summary --'
foreach ($k in $counts.Keys) {
    '{0,-24}: {1}' -f $k, $counts[$k]
}

if ($Strict -and ($counts['OWN_LIBC'] -ne 0 -or $counts['OWN_STATE_VIA_ALLOCATOR'] -ne 0)) {
    $remaining = $counts['OWN_LIBC'] + $counts['OWN_STATE_VIA_ALLOCATOR']
    "FAIL: $remaining own-code heap call(s) remain (tags OWN_LIBC / OWN_STATE_VIA_ALLOCATOR)"
    exit 1
}
exit 0
