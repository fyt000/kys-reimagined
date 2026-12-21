[CmdletBinding()]
param(
    [string]$DepsDir,
    [string]$GameDir,
    [switch]$Development,
    [switch]$CodeOnly
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'WasmCommon.ps1')

$paths = Get-WasmPaths -WasmDir $PSScriptRoot
if ($Development) { $paths.BuildDir = Join-Path $PSScriptRoot 'build-dev' }
Set-EmscriptenEnvironment -Paths $paths

if ([string]::IsNullOrWhiteSpace($DepsDir))
{
    $localDeps = Join-Path $PSScriptRoot 'wasm_deps'
    if (Test-Path (Join-Path $localDeps 'lib'))
    {
        $DepsDir = $localDeps
    }
    else
    {
        $DepsDir = $paths.VcpkgWasm
        if ($Development -and !(Test-Path (Join-Path $DepsDir 'include/tinysoundfont/tsf.h'))) {
            Install-WasmDependencies -Paths $paths
        }
    }
}

Ensure-PathExists -Path (Join-Path $DepsDir 'lib') -Message "Dependencies not found at $DepsDir. Run rebuild.ps1 for the vcpkg flow or populate wasm_deps first."

$manifest = Join-Path $paths.BuildDir (Get-WasmManifestFileName)
if ($CodeOnly) {
    Ensure-PathExists -Path $manifest -Message 'Run the same build without -CodeOnly once to prepare assets.'
} else {
    $gameTarget = if ($GameDir) { $GameDir } else { Join-Path $paths.ProjectDir 'build\content\game' }
    Ensure-PathExists -Path $gameTarget -Message "Game assets not found at $gameTarget"
    Initialize-WasmGameAssets -ProjectDir $paths.ProjectDir -WasmDir $paths.WasmDir `
        -SourceGameDir $gameTarget -DestinationGameDir (Join-Path $paths.BuildDir 'kys\game') `
        -ManifestPath $manifest
}

Invoke-WasmConfigureBuild -WasmDir $paths.WasmDir -BuildDir $paths.BuildDir -DepsDir $DepsDir -Development:$Development
New-WasmLauncher $paths $paths.BuildDir

Write-Host ''
Write-Host '=== Build complete ==='
Write-Host "Output: $(Join-Path $paths.BuildDir (Get-WasmMainHtmlFileName))"
Write-Host ''
Write-Host 'To test locally:'
Write-Host "  Set-Location '$($paths.BuildDir)'"
Write-Host '  python -m http.server 8080'
Write-Host "  Open http://localhost:8080/$(Get-WasmMainHtmlFileName)"
