# Run with pwsh -File so the developer environment stays local to the build.
[CmdletBinding()]
param(
    [string[]]$Target,
    [switch]$Headless,
    [switch]$Configure,
    [switch]$CleanFirst
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$preset = if ($Headless) { 'windows-ninja-headless-debug' } else { 'windows-ninja-debug' }
. (Join-Path $PSScriptRoot 'NativeBuildLock.ps1')
$gate = Enter-NativeBuildLock
Push-Location $root
try {
    if (!$env:VSCMD_VER -or $env:VSCMD_ARG_TGT_ARCH -ne 'x64') {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        $env:Path = "$(Split-Path -Parent $vswhere);$env:Path"
        $vcpkg = $env:VCPKG_ROOT
        $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        & "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation -NoLogo
        if ($vcpkg) { $env:VCPKG_ROOT = $vcpkg }
    }
    Get-Command ccache, ninja, cmake, cl | Out-Null
    $graph = Get-Item "build/$preset/build.ninja" -ErrorAction SilentlyContinue
    if ($Configure -or !$graph -or (Get-Item CMakePresets.json).LastWriteTimeUtc -gt $graph.LastWriteTimeUtc) {
        # Cached find_package paths can otherwise point at a previous install root.
        cmake --fresh --preset $preset
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    }
    $options = @('--build', '--preset', $preset, '--parallel', [Environment]::ProcessorCount)
    if ($CleanFirst) { $options += '--clean-first' }
    if ($Target) { $options += '--target'; $options += $Target }
    & cmake @options
    exit $LASTEXITCODE
} finally {
    $gate.Dispose()
    Pop-Location
}
