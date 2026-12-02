<#
.SYNOPSIS
    Preprocessor-debt audit for the modules/ implementation tree.

.DESCRIPTION
    Scans modules/**/*.c and modules/**/*.h for conditional preprocessor
    directives (#if / #ifdef / #ifndef / #elif), excludes header inclusion
    guards, classifies the remaining branches, and compares the result
    against a committed baseline snapshot.

    The scan is read-only and deterministic: it writes nothing in verify
    mode, uses only repository-relative paths, and does not depend on any
    machine-specific absolute path.

    Ownership boundary: files under a third_party/ or vendored/ path segment
    are excluded. They are owned by an upstream project, not by this engine,
    and their conditional directives are outside the audit.

.PARAMETER SourceDir
    Repository root. Defaults to the parent of the tools/ directory.

.PARAMETER Baseline
    Baseline snapshot file. Defaults to tests/preprocessor_baseline.txt.

.PARAMETER WriteBaseline
    Regenerate the normalized snapshot from the current tree instead of
    verifying against it. Use deliberately after a reviewed change.

.EXIT CODES
    0  verify passed, or baseline written successfully
    1  verify failed: debt exceeds or drifts from the baseline
    2  usage / input error
#>

[CmdletBinding()]
param(
    [string]$SourceDir,
    [string]$Baseline,
    [switch]$WriteBaseline
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# --- classification token sets ------------------------------------------------

$OsTokenPattern = @(
    '_WIN32', 'WIN32', '__APPLE__', '__linux__', '__ANDROID__', 'ANDROID',
    '__unix__', '__FreeBSD__', '__HAIKU__', '_MSC_VER', '__GNUC__', '__clang__',
    '__MINGW32__', '__MINGW64__', 'ZCSR_LINUX_BACKEND_', 'ZCSR_AUDIO_BACKEND_',
    'ZCSR_HAVE_XRANDR', 'ELOOP', 'BTN_', 'AMETA_', 'MWM_', 'CLOCK_MONOTONIC',
    '_POSIX_C_SOURCE', '_FILE_OFFSET_BITS', 'ZCSR_PLATFORM_IS_',
    'ZCSR_COMPILER_IS_'
) -join '|'

$TierTokenPattern = @(
    'ZCSR_INSTANCE_LAYOUT', 'ZCSR_LAYOUT_COMPACT', 'ZCSR_LAYOUT_POS_UV',
    'ZCSR_COLOR_TIER', 'ZCSR_COLOR_OPT_', 'ZCSR_SORT_TIER', 'ZCSR_LOG_MODE',
    'ZCSR_INST_PERSISTENT_RING', 'ZCSR_CULL_FULL_SCAN_RATIO',
    'ZCSR_HAVE_LIBWEBP', 'ZCSR_HAVE_FFMPEG', 'ZCSR_VIDEO_HAVE_FFMPEG',
    'GL_', 'EGL_'
) -join '|'

$DirectivePattern = '^\s*#\s*(if|ifdef|ifndef|elif)\b'
$GuardMacroPattern = '^\s*#\s*(?:ifndef|ifdef)\s+([A-Za-z_][A-Za-z0-9_]*)'
$DefinePattern = '^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)'

function Get-Classification {
    param([string]$Condition)
    if ($Condition -match $OsTokenPattern) { return 'os' }
    if ($Condition -match $TierTokenPattern) { return 'tier' }
    return 'variant'
}

# --- resolve paths --------------------------------------------------------------

if (-not $SourceDir) {
    $SourceDir = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
}
if (-not (Test-Path -LiteralPath $SourceDir)) {
    Write-Error "Source directory not found: $SourceDir"
    exit 2
}

if (-not $Baseline) {
    $Baseline = Join-Path $SourceDir 'tests/preprocessor_baseline.txt'
}

$moduleRoot = Join-Path $SourceDir 'modules'
if (-not (Test-Path -LiteralPath $moduleRoot)) {
    Write-Error "modules/ directory not found under $SourceDir"
    exit 2
}

# --- scan the tree -------------------------------------------------------------

$records = New-Object System.Collections.Generic.List[object]
$total = 0
$osCount = 0
$tierCount = 0
$variantCount = 0
$guardCount = 0

$sourceFiles = Get-ChildItem -LiteralPath $moduleRoot -Recurse -File |
    Where-Object {
        $rel = $_.FullName.Substring($SourceDir.Length).TrimStart('\').Replace('\', '/')
        ($_.Extension -eq '.c' -or $_.Extension -eq '.h') -and
        ($rel -notmatch '/third_party/') -and ($rel -notmatch '/vendored/')
    } |
    Sort-Object FullName

foreach ($file in $sourceFiles) {
    $rel = $file.FullName.Substring($SourceDir.Length).TrimStart('\').Replace('\', '/')
    $lines = [System.IO.File]::ReadAllLines($file.FullName, [System.Text.Encoding]::UTF8)

    $defined = New-Object System.Collections.Generic.HashSet[string]
    $hasPragmaOnce = $false
    foreach ($line in $lines) {
        if ($line -match $DefinePattern) { [void]$defined.Add($Matches[1]) }
        if ($line -match '^\s*#\s*pragma\s+once') { $hasPragmaOnce = $true }
    }

    $fileCategories = New-Object System.Collections.Generic.HashSet[string]
    $fileLines = New-Object System.Collections.Generic.List[int]

    for ($i = 0; $i -lt $lines.Count; $i++) {
        $line = $lines[$i]
        if ($line -notmatch $DirectivePattern) { continue }

        # Header inclusion guard: guard-convention macro paired with
        # `#define MACRO` in the same file, or with `#pragma once`.
        $guardMacro = $null
        if ($line -match $GuardMacroPattern) { $guardMacro = $Matches[1] }
        if ($guardMacro -and $guardMacro.EndsWith('_H') -and
            ($defined.Contains($guardMacro) -or $hasPragmaOnce)) {
            $guardCount++
            continue
        }

        $category = Get-Classification -Condition $line
        [void]$fileCategories.Add($category)
        $fileLines.Add($i + 1)
        switch ($category) {
            'os'      { $osCount++ }
            'tier'    { $tierCount++ }
            'variant' { $variantCount++ }
        }
        $total++
    }

    if ($fileLines.Count -gt 0) {
        if ($fileCategories.Count -eq 1) {
            $fileCategory = ($fileCategories | Select-Object -First 1)
        } else {
            $fileCategory = 'mixed'
        }
        $records.Add([pscustomobject]@{
            Path     = $rel
            Category = $fileCategory
            Count    = $fileLines.Count
            Lines    = ($fileLines -join ',')
        })
    }
}

# --- baseline serialization -----------------------------------------------------

function Format-Snapshot {
    param([System.Collections.Generic.List[object]]$Records)
    # Deterministic ordinal ordering so a regenerated snapshot is byte-for-byte
    # independent of filesystem enumeration order and host culture.
    $copy = @($Records)
    [Array]::Sort($copy, [Comparison[object]]{
        param($a, $b) [StringComparer]::Ordinal.Compare($a.Path, $b.Path)
    })
    $header = @(
        '# Preprocessor debt baseline for the modules/ implementation tree.',
        '# Generated by tools/check_preprocessor_guard.ps1; do not edit by hand.',
        '# Record format: record: <relative-path>|<category>|<count>|<comma-separated line numbers>',
        '# Paths are relative to the repository root with forward slashes.',
        'schema_version=1'
    )
    $body = foreach ($r in $copy) {
        "record: $($r.Path)|$($r.Category)|$($r.Count)|$($r.Lines)"
    }
    return ($header + $body) -join "`n"
}

if ($WriteBaseline) {
    $parentDir = Split-Path $Baseline -Parent
    if ($parentDir -and -not (Test-Path -LiteralPath $parentDir)) {
        New-Item -ItemType Directory -Force -Path $parentDir | Out-Null
    }
    $snapshot = Format-Snapshot -Records $records
    [System.IO.File]::WriteAllText($Baseline, $snapshot + "`n", [System.Text.UTF8Encoding]::new($false))
    Write-Host ("PREPROCESSOR_AUDIT action=write_baseline files={0} total={1} os={2} tier={3} variant={4} guards_excluded={5}" -f `
        $records.Count, $total, $osCount, $tierCount, $variantCount, $guardCount)
    exit 0
}

# --- verify against the committed baseline ------------------------------------

if (-not (Test-Path -LiteralPath $Baseline)) {
    Write-Error "Baseline snapshot not found: $Baseline"
    exit 2
}

$baselineLines = [System.IO.File]::ReadAllLines($Baseline, [System.Text.Encoding]::UTF8)
$baselineMap = @{}
foreach ($bl in $baselineLines) {
    if ($bl -match '^\s*#' -or $bl.Trim() -eq '' -or $bl -match '^schema_version=') { continue }
    if ($bl -notmatch '^record: ') { continue }
    $payload = $bl.Substring('record: '.Length)
    $fields = $payload.Split('|')
    if ($fields.Count -lt 3) { continue }
    $baselineMap[$fields[0]] = [pscustomobject]@{
        Category = $fields[1]
        Count    = [int]$fields[2]
    }
}

$violations = New-Object System.Collections.Generic.List[string]
$current = @{}
foreach ($r in $records) { $current[$r.Path] = $r }

# New debt: current file absent from the baseline.
foreach ($r in $records) {
    if (-not $baselineMap.ContainsKey($r.Path)) {
        $violations.Add(
            "NEW $($r.Path) ($($r.Count) directives, category $($r.Category)): " +
            'file carries preprocessor debt absent from the baseline; triage it ' +
            'and refresh the baseline deliberately.')
    }
}

# Removed debt: baseline file absent from the current tree.
foreach ($bPath in $baselineMap.Keys) {
    if (-not $current.ContainsKey($bPath)) {
        $violations.Add(
            "REMOVED ${bPath}: listed in the baseline but absent from the current " +
            'tree; refresh the baseline after the debt reduction.')
    }
}

# Category and count drift for shared files.
foreach ($r in $records) {
    if (-not $baselineMap.ContainsKey($r.Path)) { continue }
    $base = $baselineMap[$r.Path]
    if ($r.Category -ne $base.Category) {
        $violations.Add(
            "CATEGORY $($r.Path): baseline $($base.Category), current $($r.Category).")
    }
    if ($r.Count -gt $base.Count) {
        $violations.Add(
            "COUNT $($r.Path): baseline $($base.Count), current $($r.Count) (debt grew).")
    }
}

if ($violations.Count -gt 0) {
    Write-Host ("PREPROCESSOR_AUDIT action=verify violations={0}" -f $violations.Count)
    foreach ($v in $violations) { Write-Host "  $v" }
    exit 1
}

Write-Host ("PREPROCESSOR_AUDIT action=verify files={0} total={1} os={2} tier={3} variant={4} guards_excluded={5}" -f `
    $records.Count, $total, $osCount, $tierCount, $variantCount, $guardCount)
exit 0
