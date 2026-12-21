#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)]
    [string]$ReleasePath,

    [Parameter(Mandatory = $true)]
    [string]$Version,

    [string]$GameDir,

    [string]$JavaHome = $env:JAVA_HOME,
    [string]$WasmPackagePath
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

if ([string]::IsNullOrWhiteSpace($GameDir))
{
    $GameDir = Join-Path $PSScriptRoot 'build\content\game'
}

. (Join-Path $PSScriptRoot 'tools\ReleasePackagingCommon.ps1')

$outputDir = Get-VersionedReleasePath -BasePath $ReleasePath -Version $Version
$artifactBaseName = Split-Path -Leaf $outputDir
$stageRoot = Join-Path $PSScriptRoot 'build\release-staging'
$stageDir = Join-Path $stageRoot $artifactBaseName
$preparedGameDir = Join-Path $stageDir 'game'
$windowsPackageDir = Join-Path $stageDir 'windows'
$windowsZipPath = Join-Path $outputDir "$artifactBaseName.zip"
$wasmZipPath = Join-Path $outputDir 'dist.zip'
$standalonePath = Join-Path $outputDir "$artifactBaseName.html"
$stagedWasmZipPath = Join-Path $stageDir 'dist.zip'
$apkOutputPath = Join-Path $outputDir "$artifactBaseName.apk"
$androidVersionCode = Convert-VersionToAndroidVersionCode -Version $Version
$androidDir = Join-Path $PSScriptRoot 'android'
$apkSourcePath = Join-Path $androidDir 'app\build\outputs\apk\release\app-release.apk'

if (Test-Path $outputDir)
{
    throw "Output directory already exists: $outputDir"
}

Write-Host "========================================"
Write-Host "Building All Release Artifacts"
Write-Host "Version: $Version"
Write-Host "Output:  $outputDir"
Write-Host "========================================"

Write-Host '[1/5] Preparing shared game assets...'
if (Test-Path $stageDir)
{
    Remove-Item -Recurse -LiteralPath $stageDir
}
if ($WasmPackagePath)
{
    New-Item -ItemType Directory -Path $stageDir | Out-Null
    try
    {
        Copy-Item -LiteralPath $WasmPackagePath -Destination $stagedWasmZipPath
        & {
            . (Join-Path $PSScriptRoot 'wasm/WasmCommon.ps1')
            Assert-WasmDeploymentArchive -PackagePath $stagedWasmZipPath -ExpectedVersion $Version
        }
    }
    catch
    {
        if (Test-Path -LiteralPath $stagedWasmZipPath -PathType Leaf)
        {
            Remove-Item -LiteralPath $stagedWasmZipPath
        }
        throw
    }
}
Copy-ReleaseGameAssets -SourceGameDir $GameDir -DestinationGameDir $preparedGameDir -Version $Version

New-Item -ItemType Directory -Force -Path $outputDir | Out-Null

Write-Host '[2/5] Packaging Windows release...'
& (Join-Path $PSScriptRoot 'package_release.ps1') -PkgDir $windowsPackageDir -GameDir $preparedGameDir -Version $Version

if ($WasmPackagePath)
{
    Write-Host '[3/5] Reusing WASM release archive...'
    Move-Item -LiteralPath $stagedWasmZipPath -Destination $wasmZipPath
}
else
{
    Write-Host '[3/5] Building and packaging WASM release...'
    & (Join-Path $PSScriptRoot 'wasm\rebuild.ps1') -GameDir $preparedGameDir
    & (Join-Path $PSScriptRoot 'wasm\package.ps1') -GameDir $preparedGameDir -Version $Version -ZipPath $wasmZipPath -SiteOnly
}

Write-Host 'Packaging one Windows and offline web ZIP...'
Invoke-ProjectPython -ProjectDir $PSScriptRoot -ArgumentList @(
    (Join-Path $PSScriptRoot 'wasm/offline.py'), $wasmZipPath, $windowsZipPath, '--windows', $windowsPackageDir
)

Write-Host 'Bundling standalone HTML from the versioned WASM archive...'
Invoke-ProjectPython -ProjectDir $PSScriptRoot -ArgumentList @(
    (Join-Path $PSScriptRoot 'wasm/standalone.py'), $wasmZipPath, $standalonePath
)

Write-Host '[4/5] Building Android release...'
if (-not [string]::IsNullOrWhiteSpace($JavaHome))
{
    $env:JAVA_HOME = $JavaHome
    $env:PATH = "$env:JAVA_HOME\bin;$env:PATH"
}

Push-Location $androidDir
try
{
    Invoke-NativeCommand -FilePath (Join-Path $androidDir 'gradlew.bat') -ArgumentList @(
        'assembleRelease',
        "-PgameDir=$preparedGameDir",
        "-PreleaseVersionName=$Version",
        "-PreleaseVersionCode=$androidVersionCode"
    )
}
finally
{
    Pop-Location
}

Ensure-PathExists -Path $apkSourcePath -Message "APK not found after Android build: $apkSourcePath"
Copy-Item $apkSourcePath $apkOutputPath -Force

Write-Host '[5/5] Finalizing output...'
if (Test-Path $windowsPackageDir)
{
    Remove-Item -Recurse -LiteralPath $windowsPackageDir
}
if (Test-Path $preparedGameDir)
{
    Remove-Item -Recurse -LiteralPath $preparedGameDir
}

$windowsZipInfo = Get-Item $windowsZipPath
$wasmZipInfo = Get-Item $wasmZipPath
$standaloneInfo = Get-Item -LiteralPath $standalonePath
$apkInfo = Get-Item $apkOutputPath

Write-Host ''
Write-Host 'Artifacts:'
Write-Host "  Windows + offline web: $windowsZipPath ($(Format-FileSize -Bytes $windowsZipInfo.Length))"
Write-Host "  WASM:    $wasmZipPath ($(Format-FileSize -Bytes $wasmZipInfo.Length))"
Write-Host "  Offline: $standalonePath ($(Format-FileSize -Bytes $standaloneInfo.Length))"
Write-Host "  Android: $apkOutputPath ($(Format-FileSize -Bytes $apkInfo.Length))"
Write-Host ''
Write-Host 'Deploy WASM with:'
Write-Host "  .\wasm\deploy.ps1 -ServerIp <server-ip> -PackagePath '$wasmZipPath'"
