#requires -Version 5.1
<#
.SYNOPSIS
    Builds FF Guest Reset (C++20 / Win32 / Direct2D).

.DESCRIPTION
    Generates version.h + manifest + VERSIONINFO from the VERSION file (or -Version),
    compiles resources with windres and builds a statically linked single EXE.
    Object files are cached per flavour in build\obj\release and build\obj\test
    and rebuilt incrementally.

.PARAMETER Version
    Override the version for this build (MAJOR.MINOR.PATCH). Defaults to the VERSION file.

.PARAMETER UpdateUrl
    HTTPS URL of the signed latest.json feed embedded as the default update server
    (FFGR_DEFAULT_UPDATE_URL). When omitted, update_url.txt in the project root is
    used if it exists.

.PARAMETER TestBuild
    Produce an asInvoker build (no UAC prompt) for automated GUI/E2E testing.
    Output: build\FF Guest Reset Test.exe

.PARAMETER Force
    Rebuild every object even if it looks up to date.

.PARAMETER UnitTests
    Also build and run the core unit tests against tests\data.

.EXAMPLE
    .\build.ps1
.EXAMPLE
    .\build.ps1 -TestBuild
#>
param(
    [string]$Version = "",
    [string]$UpdateUrl = "",
    [switch]$TestBuild,
    [switch]$Force,
    [switch]$UnitTests
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root
$env:PATH = 'C:\Users\User\msys64\mingw64\bin;' + $env:PATH

# Native tools write progress/warnings to stderr; never let that abort the build.
$PSNativeCommandUseErrorActionPreference = $false

function Invoke-Native {
    param([string]$Exe, [string[]]$Arguments, [string]$What)
    $out = & $Exe @Arguments 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    if ($out) {
        $out | Where-Object { $_ -notmatch 'missing initializer for (field|member)' } | ForEach-Object { Write-Host $_ }
    }
    if ($code -ne 0) { throw "$What failed ($code)" }
}

function Write-IfChanged {
    param([string]$Path, [string]$Text, [System.Text.Encoding]$Encoding)
    $Text = $Text -replace "`r`n", "`n"
    if (Test-Path $Path) {
        $old = [System.IO.File]::ReadAllText($Path, $Encoding)
        if ($old -eq $Text) { return $false }
    }
    [System.IO.File]::WriteAllText($Path, $Text, $Encoding)
    return $true
}

if (-not $Version) {
    $Version = (Get-Content (Join-Path $root 'VERSION') -Raw).Trim()
}
if ($Version -notmatch '^(\d+)\.(\d+)\.(\d+)$') {
    throw "Invalid version '$Version' (expected MAJOR.MINOR.PATCH)"
}
$maj = [int]$Matches[1]; $min = [int]$Matches[2]; $pat = [int]$Matches[3]

# ---- Default update feed URL -----------------------------------------------------------------
# Precedence: -UpdateUrl parameter, then update_url.txt in the project root.
# The value is embedded into the EXE so every published build checks its feed.
if (-not $UpdateUrl) {
    $urlFile = Join-Path $root 'update_url.txt'
    if (Test-Path $urlFile) {
        $UpdateUrl = ((Get-Content $urlFile -Raw) -replace '\s+', '')
    }
}
if ($UpdateUrl -and $UpdateUrl -notmatch '^https://[A-Za-z0-9._~:/?#\[\]@!$&()*+,;=%-]+$') {
    throw "Invalid update URL '$UpdateUrl' (must be an https:// address without spaces or quotes)"
}

$exeName = if ($TestBuild) { 'FF Guest Reset Test' } else { 'FF Guest Reset' }
$stampKind = if ($TestBuild) { 'test' } else { 'release' }
$outExe = Join-Path $root "build\$exeName.exe"
$level = if ($TestBuild) { 'asInvoker' } else { 'requireAdministrator' }
# Each flavour keeps its own object cache so -O1 test objects and -O2 release
# objects can never be mixed when switching between builds.
$objDir = Join-Path $root "build\obj\$stampKind"
$resObj = Join-Path $objDir 'app.res.o'

Write-Host "== FF Guest Reset $Version  ($(if ($TestBuild) {'test / asInvoker'} else {'release / requireAdministrator'})) =="
if ($UpdateUrl) { Write-Host "-- update feed: $UpdateUrl" }

# ---- Folders ---------------------------------------------------------------------------------
$resDir = Join-Path $root 'build\res'
New-Item -ItemType Directory -Force -Path $objDir, $resDir | Out-Null

# ---- version.h -------------------------------------------------------------------------------
$vh = @"
#pragma once

// Generated from the VERSION file by build.ps1.
#define FFGR_VERSION_STR "$Version"
#define FFGR_VERSION_WSTR L"$Version"
#define FFGR_VERSION_MAJOR $maj
#define FFGR_VERSION_MINOR $min
#define FFGR_VERSION_PATCH $pat
#define FFGR_VERSION_BUILD 0
#define FFGR_DEFAULT_UPDATE_URL "$UpdateUrl"
"@ + "`n"
$null = Write-IfChanged (Join-Path $root 'src\core\version.h') $vh ([System.Text.Encoding]::ASCII)

# ---- Icon (generated once, or converted from resources\logo.png) -----------------------------
$ico = Join-Path $root 'resources\app.ico'
$logoPng = Join-Path $root 'resources\logo.png'
if ((Test-Path $logoPng) -and (-not (Test-Path $ico) -or (Get-Item $logoPng).LastWriteTimeUtc -gt (Get-Item $ico).LastWriteTimeUtc)) {
    Write-Host "-- converting resources\logo.png -> resources\app.ico"
    Invoke-Native 'python' @((Join-Path $root 'tools\png_to_ico.py'), $logoPng, $ico) 'png_to_ico.py'
} elseif (-not (Test-Path $ico)) {
    Write-Host "-- generating resources\app.ico"
    Invoke-Native 'python' @((Join-Path $root 'tools\make_icon.py'), $ico) 'make_icon.py'
}

# ---- Optional logo assets (RCDATA PNGs drawn by the UI) --------------------------------------
$logoMap = [ordered]@{ 'logo.png' = 102; 'ffmax_logo.png' = 103; 'ff_logo.png' = 104; 'update_logo.png' = 105; 'splash.png' = 106 }
$assetLines = @('// Generated by build.ps1 - optional logo resources (RCDATA PNG).')
foreach ($name in $logoMap.Keys) {
    if (Test-Path (Join-Path $root "resources\$name")) {
        $assetLines += "$($logoMap[$name]) RCDATA `"$name`""
    }
}
$null = Write-IfChanged (Join-Path $resDir 'assets.rc') (($assetLines -join "`n") + "`n") ([System.Text.Encoding]::ASCII)

# ---- Manifest (dotted version required by the side-by-side parser) ---------------------------
$manifestTpl = Get-Content (Join-Path $root 'resources\app.manifest.in') -Raw
$manifest = $manifestTpl.Replace('@VERSION4@', "$maj.$min.$pat.0").Replace('@LEVEL@', $level)
$null = Write-IfChanged (Join-Path $resDir 'app.manifest') $manifest (New-Object System.Text.UTF8Encoding($false))

# ---- VERSIONINFO -----------------------------------------------------------------------------
$versionRc = @"
#include <winver.h>
1 VERSIONINFO
FILEVERSION $maj,$min,$pat,0
PRODUCTVERSION $maj,$min,$pat,0
FILEOS 0x40004L
FILETYPE 0x1L
BEGIN
  BLOCK "StringFileInfo"
  BEGIN
    BLOCK "040904b0"
    BEGIN
      VALUE "CompanyName", "FF Guest Reset"
      VALUE "FileDescription", "FF Guest Reset - Free Fire & Free Fire MAX Guest ID Reset"
      VALUE "FileVersion", "$Version"
      VALUE "InternalName", "FFGuestReset"
      VALUE "LegalCopyright", "FF Guest Reset"
      VALUE "OriginalFilename", "$exeName.exe"
      VALUE "ProductName", "FF Guest Reset"
      VALUE "ProductVersion", "$Version"
    END
  END
  BLOCK "VarFileInfo"
  BEGIN
    VALUE "Translation", 0x409, 1200
  END
END
"@ + "`n"
$null = Write-IfChanged (Join-Path $resDir 'version.rc') $versionRc ([System.Text.Encoding]::ASCII)

# ---- Resources -------------------------------------------------------------------------------
$resInputs = @(
    (Join-Path $root 'resources\app.rc'),
    (Join-Path $root 'resources\app.ico'),
    (Join-Path $resDir 'assets.rc'),
    (Join-Path $resDir 'app.manifest'),
    (Join-Path $resDir 'version.rc')
)
$needRes = $Force -or -not (Test-Path $resObj)
if (-not $needRes) {
    $ot = (Get-Item $resObj).LastWriteTimeUtc
    foreach ($f in $resInputs) { if ((Get-Item $f).LastWriteTimeUtc -gt $ot) { $needRes = $true } }
}
if ($needRes) {
    Write-Host "-- windres"
    Invoke-Native 'windres' @('-I', $resDir, '-I', (Join-Path $root 'resources'), '-i', (Join-Path $root 'resources\app.rc'),
        '-o', $resObj, '-O', 'coff', '--codepage=65001') 'windres'
}

# ---- Compile ---------------------------------------------------------------------------------
$srcFiles = @((Join-Path $root 'src\main.cpp'))
$srcFiles += (Get-ChildItem (Join-Path $root 'src\core') -Filter *.cpp | Sort-Object Name | ForEach-Object { $_.FullName })
$srcFiles += (Get-ChildItem (Join-Path $root 'src\ui') -Filter *.cpp | Sort-Object Name | ForEach-Object { $_.FullName })

$defs = @('-std=c++20', '-Wall', '-Wextra', '-Wno-missing-field-initializers',
    '-DUNICODE', '-D_UNICODE', '-DWIN32_LEAN_AND_MEAN', '-D_WIN32_WINNT=0x0A00', '-DNOMINMAX',
    '-I', (Join-Path $root 'src'))
$optCompile = if ($TestBuild) { @('-O1', '-g0') } else { @('-O2', '-DNDEBUG') }
$optLink = if ($TestBuild) { @() } else { @('-s') }
$libs = @('-lwinhttp', '-lbcrypt', '-lshlwapi', '-lshell32', '-lole32', '-luuid', '-ld2d1', '-ldwrite', '-ldwmapi',
          '-lwindowscodecs', '-lgdi32', '-luser32', '-ladvapi32', '-lsapi')

$newestHeader = (Get-ChildItem (Join-Path $root 'src') -Recurse -Include *.h, *.hpp |
        Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 1).LastWriteTimeUtc

$objs = @()
$compiled = 0
foreach ($src in $srcFiles) {
    $obj = Join-Path $objDir ([System.IO.Path]::GetFileNameWithoutExtension($src) + '.o')
    $objs += $obj
    $stale = $Force -or -not (Test-Path $obj)
    if (-not $stale) {
        $ot = (Get-Item $obj).LastWriteTimeUtc
        if ((Get-Item $src).LastWriteTimeUtc -gt $ot -or $newestHeader -gt $ot) { $stale = $true }
    }
    if ($stale) {
        Write-Host "-- compile $(Split-Path -Leaf $src)"
        Invoke-Native 'g++' (@('-c') + $defs + $optCompile + @($src, '-o', $obj)) "g++ $src"
        $compiled++
    }
}
if ($compiled -eq 0) { Write-Host "-- objects up to date" }

# ---- Link ------------------------------------------------------------------------------------
$needLink = $Force -or -not (Test-Path $outExe) -or $needRes
$linkStamp = Join-Path $objDir "link_$stampKind.txt"
$stampText = "$exeName|$($optLink -join ' ')|$Version"
if (-not (Test-Path $linkStamp) -or ((Get-Content $linkStamp -Raw).Trim() -ne $stampText)) { $needLink = $true }
if (-not $needLink) {
    $ot = (Get-Item $outExe).LastWriteTimeUtc
    foreach ($o in ($objs + $resObj)) { if ((Get-Item $o).LastWriteTimeUtc -gt $ot) { $needLink = $true; break } }
}
if ($needLink) {
    Write-Host "-- link"
    Invoke-Native 'g++' (@('-municode', '-mwindows', '-static', '-static-libgcc', '-static-libstdc++') + $optLink +
        $objs + @($resObj, '-o', $outExe) + $libs) 'link'
    [System.IO.File]::WriteAllText($linkStamp, $stampText)
}

$item = Get-Item $outExe
Write-Host ("== Built {0}  ({1:N0} bytes) ==" -f $item.FullName, $item.Length)

# ---- Unit tests ------------------------------------------------------------------------------
if ($UnitTests) {
    $testExe = Join-Path $root 'build\tests\test_core.exe'
    New-Item -ItemType Directory -Force -Path (Split-Path $testExe) | Out-Null
    Write-Host "-- building core unit tests"
    $coreFiles = Get-ChildItem (Join-Path $root 'src\core') -Filter *.cpp | ForEach-Object { $_.FullName }
    Invoke-Native 'g++' (@('-std=c++20', '-O1', '-Wall', '-Wextra', '-Wno-missing-field-initializers', '-DUNICODE', '-D_UNICODE',
        '-D_WIN32_WINNT=0x0A00', '-DNOMINMAX', '-I', (Join-Path $root 'src'), (Join-Path $root 'tests\test_core.cpp')) +
        $coreFiles + @('-o', $testExe, '-static', '-static-libgcc', '-static-libstdc++', '-lwinhttp', '-lbcrypt', '-lshlwapi',
        '-lshell32', '-lole32', '-luuid')) 'test build'
    & $testExe (Join-Path $root 'tests\data')
    if ($LASTEXITCODE -ne 0) { throw "unit tests failed ($LASTEXITCODE)" }
}
