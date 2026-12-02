# XENON OS — run make targets inside WSL from Windows PowerShell.
#
# Usage (from anywhere):
#   .\scripts\xenon.ps1              # make (debug ISO)
#   .\scripts\xenon.ps1 run          # boot in QEMU (window via WSLg)
#   .\scripts\xenon.ps1 test         # unit + integration tests
#   .\scripts\xenon.ps1 BUILD=release bench
#
# The WSL distribution and user can be overridden with $env:XENON_WSL_DISTRO
# and $env:XENON_WSL_USER (defaults: Ubuntu-24.04, root).
param([Parameter(ValueFromRemainingArguments = $true)][string[]]$MakeArgs)

$ErrorActionPreference = 'Stop'
$distro = if ($env:XENON_WSL_DISTRO) { $env:XENON_WSL_DISTRO } else { 'Ubuntu-24.04' }
$user = if ($env:XENON_WSL_USER) { $env:XENON_WSL_USER } else { 'root' }
$repo = Split-Path -Parent $PSScriptRoot

# Translate the Windows repository path into its WSL mount path.
$wslRepo = (& wsl.exe -d $distro -u $user -- wslpath -a "$repo").Trim()
if ($LASTEXITCODE -ne 0 -or -not $wslRepo) {
    throw "Could not map '$repo' into WSL distribution '$distro'."
}

& wsl.exe -d $distro -u $user --cd $wslRepo -- make @MakeArgs
exit $LASTEXITCODE
