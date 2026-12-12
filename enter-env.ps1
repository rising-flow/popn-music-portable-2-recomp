# Activates the 100% portable local environment for this terminal session ONLY.
# Does NOT modify Windows system/user PATH, Registry, or %APPDATA%.
# Usage:  . .\enter-env.ps1

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$env:POPN_ROOT = $Root
$env:PIP_CACHE_DIR = Join-Path $Root "tools\pip-cache"
$env:VIRTUAL_ENV = Join-Path $Root ".venv"

$LocalBins = @(
    (Join-Path $Root ".venv\Scripts"),
    (Join-Path $Root "tools\bin"),
    (Join-Path $Root "tools\llvm-mingw\bin"),
    (Join-Path $Root "tools\sdl2\x86_64-w64-mingw32\bin"),
    (Join-Path $Root "tools\ffmpeg\bin")
)

$Existing = ($LocalBins | Where-Object { Test-Path $_ }) -join ";"
if ($Existing) {
    $env:PATH = "$Existing;$env:PATH"
}

Write-Host "[popn-env] Activated isolated environment at: $Root" -ForegroundColor Green
