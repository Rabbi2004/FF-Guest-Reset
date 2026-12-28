#requires -Version 5.1
<#
.SYNOPSIS
    Builds, signs and publishes a GitHub Releases update for FF Guest Reset.

.DESCRIPTION
    1. Builds the release EXE with the GitHub feed URL embedded:
       https://github.com/<owner>/<repo>/releases/latest/download/latest.json
    2. Signs latest.json with the release private key (tools\make_release.py).
    3. Uploads the EXE + latest.json to a GitHub Release tagged v<version>.

    Because every published build checks releases/latest/download/latest.json,
    installed copies update themselves whenever a newer signed release exists.
    No web server is needed - GitHub serves the files over HTTPS.

.PARAMETER Repo
    GitHub repository in "owner/name" form, e.g. "myuser/FF-Guest-Reset".

.PARAMETER Version
    Release version (MAJOR.MINOR.PATCH). Defaults to the VERSION file.

.PARAMETER Notes
    Release notes (use \n for line breaks). Shown in the app's update dialog.

.PARAMETER SkipBuild
    Reuse the existing dist\FF Guest Reset.exe instead of rebuilding.

.EXAMPLE
    .\tools\publish_github.ps1 -Repo myuser/FF-Guest-Reset -Notes "What's new:\n- Android ID stays unchanged"
#>
param(
    [Parameter(Mandatory = $true)][string]$Repo,
    [string]$Version = "",
    [string]$Notes = "",
    [switch]$SkipBuild
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
Set-Location $root

if ($Repo -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') {
    throw "Repo must look like owner/name (got '$Repo')"
}
if (-not $Version) {
    $Version = (Get-Content (Join-Path $root 'VERSION') -Raw).Trim()
}
if ($Version -notmatch '^\d+\.\d+\.\d+$') {
    throw "Invalid version '$Version' (expected MAJOR.MINOR.PATCH)"
}

$feedUrl = "https://github.com/$Repo/releases/latest/download/latest.json"
$exe = Join-Path $root 'dist\FF Guest Reset.exe'
$feedDir = Join-Path $root ('feed\v' + $Version)
$artifact = Join-Path $feedDir "FF-Guest-Reset-$Version.exe"

if (-not $SkipBuild) {
    & (Join-Path $root 'build.ps1') -Version $Version -UpdateUrl $feedUrl
    if ($LASTEXITCODE -ne 0) { throw 'build.ps1 failed' }
    New-Item -ItemType Directory -Force -Path (Split-Path $exe) | Out-Null
    Copy-Item (Join-Path $root 'build\FF Guest Reset.exe') $exe -Force
}

$args = @((Join-Path $root 'tools\make_release.py'), '--exe', $exe, '--version', $Version,
    '--github-repo', $Repo, '--out', $feedDir)
if ($Notes) { $args += @('--notes', $Notes) }
& python @args
if ($LASTEXITCODE -ne 0) { throw 'make_release.py failed' }

$tag = "v$Version"
$gh = Get-Command gh -ErrorAction SilentlyContinue
if ($gh) {
    Write-Host "== uploading release $tag to $Repo with GitHub CLI"
    $releaseArgs = @('release', 'create', $tag, $artifact, (Join-Path $feedDir 'latest.json'),
        '--repo', $Repo, '--title', "$tag", '--notes', ($Notes -replace '\\n', "`n"))
    & $gh.Source @releaseArgs
    if ($LASTEXITCODE -ne 0) { throw "gh release create failed ($LASTEXITCODE)" }
    Write-Host "== published $tag - installed apps will find $feedUrl"
} else {
    Write-Host ''
    Write-Host "GitHub CLI (gh) is not installed, so upload these two files manually:"
    Write-Host "  1. Create a GitHub release in $Repo with tag $tag"
    Write-Host "     - artifact : $artifact"
    Write-Host "     - manifest : $(Join-Path $feedDir 'latest.json')"
    Write-Host "  2. Publish the release. Installed apps check:"
    Write-Host "     $feedUrl"
    Write-Host ''
    Write-Host "Tip: install GitHub CLI (https://cli.github.com) and re-run this script to upload automatically."
}
