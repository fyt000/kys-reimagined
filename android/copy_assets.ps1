param(
    [string]$GameDir = (Join-Path $PSScriptRoot "..\build\content\game"),
    [string]$Version
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot '..\tools\ReleasePackagingCommon.ps1')

$dest = Join-Path $PSScriptRoot 'app\src\main\assets\game'

Write-Host "Copying Android assets from $GameDir to $dest"
Copy-ReleaseGameAssets -SourceGameDir $GameDir -DestinationGameDir $dest -Version $Version
Write-ReleaseNotices -DestinationDir (Split-Path $dest) -ManifestDir $PSScriptRoot -TripletDir (Join-Path $PSScriptRoot 'vcpkg_installed\arm64-android')
Write-Host 'Assets copied successfully.'
