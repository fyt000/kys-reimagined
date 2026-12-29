[CmdletBinding(DefaultParameterSetName = 'Development')]
param(
    [string]$DepsDir,
    [Parameter(ParameterSetName = 'Development')][switch]$CodeOnly,
    [Parameter(ParameterSetName = 'Release', Mandatory)][switch]$Release,
    [Parameter(ParameterSetName = 'Release')]
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9._-]*$')]
    [string]$Version = (Get-Date -Format 'yyyyMMdd-HHmmss')
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'WasmCommon.ps1')
. (Join-Path $PSScriptRoot 'SwarmAssets.ps1')

$paths = Get-WasmPaths -WasmDir $PSScriptRoot
$projectDir = $paths.ProjectDir
$buildDir = Join-Path $projectDir $(if ($Release) { 'build/swarm/web-release' } else { 'build/swarm/web' })
$manifest = Join-Path $buildDir (Get-WasmManifestFileName)

if ($Release) {
    & (Join-Path $projectDir 'bootstrap.ps1') -Profile swarm
} elseif ($CodeOnly) {
    Ensure-PathExists -Path $manifest -Message 'Run wasm/swarm.ps1 without -CodeOnly once to prepare the private assets.'
} else {
    $stage = Join-Path $projectDir 'build/swarm/game/config/swarm_effects.yaml'
    Ensure-PathExists -Path $stage -Message 'Run .\bootstrap.ps1 -Profile swarm to prepare the private SWARM stage.'
}

Set-EmscriptenEnvironment -Paths $paths
if (!$DepsDir) {
    $DepsDir = $paths.VcpkgWasm
    if ($Release -or !(Test-Path -LiteralPath (Join-Path $DepsDir 'include/tinysoundfont/tsf.h'))) {
        Install-WasmDependencies -Paths $paths
    }
}
Ensure-PathExists -Path (Join-Path $DepsDir 'lib') -Message "WASM dependencies not found at $DepsDir."

if (!$CodeOnly) {
    Initialize-SwarmWasmAssets -ProjectDir $projectDir -BuildDir $buildDir -Version $(if ($Release) { $Version })
}
New-SwarmWasmShell -ProjectDir $projectDir -BuildDir $buildDir
Invoke-WasmConfigureBuild -WasmDir $PSScriptRoot -BuildDir $buildDir -DepsDir $DepsDir -Development:(!$Release) -Swarm

if ($Release) {
    New-SwarmWasmPackage -ProjectDir $projectDir -BuildDir $buildDir -DepsDir $DepsDir -Version $Version
    return
}

Write-Host "Private SWARM playtest built in $buildDir"
Write-Host "Serve that directory locally and open /swarm.html."
