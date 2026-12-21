[CmdletBinding()]
param(
    [string]$VcpkgRoot = $env:VCPKG_ROOT,
    [string]$EmsdkRoot = $env:EMSDK,
  [string]$VcpkgWasm,
  [string]$GameDir,
  [switch]$Standalone
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'WasmCommon.ps1')

$paths = Get-WasmPaths -WasmDir $PSScriptRoot -VcpkgRoot $VcpkgRoot -EmsdkRoot $EmsdkRoot -VcpkgWasm $VcpkgWasm
Set-EmscriptenEnvironment -Paths $paths


Install-WasmDependencies -Paths $paths

$gameTarget = $GameDir
if ([string]::IsNullOrWhiteSpace($gameTarget))
{
  $gameTarget = Join-Path $paths.ProjectDir 'build\content\game'
}
Ensure-PathExists -Path $gameTarget -Message "Game assets not found at $gameTarget"
Initialize-WasmGameAssets `
    -ProjectDir $paths.ProjectDir `
    -WasmDir $paths.WasmDir `
    -SourceGameDir $gameTarget `
    -DestinationGameDir (Join-Path $paths.BuildDir 'kys\game') `
    -ManifestPath (Join-Path $paths.BuildDir (Get-WasmManifestFileName))

Invoke-WasmConfigureBuild -WasmDir $paths.WasmDir -BuildDir $paths.BuildDir -DepsDir $paths.VcpkgWasm
New-WasmLauncher $paths $paths.BuildDir

Copy-Item -Force (Join-Path $paths.WasmDir 'serve.py') (Join-Path $paths.BuildDir 'serve.py')

Write-ReleaseNotices -DestinationDir $paths.BuildDir -ManifestDir $PSScriptRoot -TripletDir $paths.VcpkgWasm
if ($Standalone) {
    Invoke-ProjectPython -ProjectDir $paths.ProjectDir -ArgumentList @(
        (Join-Path $paths.WasmDir 'standalone.py'), $paths.BuildDir,
        (Join-Path $paths.WasmDir 'kyschess-standalone.html')
    )
    return
}
$indexPath = Join-Path $paths.BuildDir 'index.html'
Build-WasmPromoPage -ProjectDir $paths.ProjectDir -GameDir (Join-Path $paths.BuildDir 'kys\game') -OutputPath $indexPath

$headersPath = Join-Path $paths.BuildDir '_headers'
Set-Content -Path $headersPath -NoNewline -Value @'
/*
  Cache-Control: public, max-age=0, must-revalidate
'@
