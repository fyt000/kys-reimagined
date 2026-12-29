# Called by build-command.ps1 while holding the native build lock.
param(
    [Parameter(Mandatory)][string]$MSBuild,
    [Parameter(Mandatory)][ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9._-]*$')][string]$Version
)

. (Join-Path $PSScriptRoot 'ReleasePackagingCommon.ps1')
$root = Split-Path -Parent $PSScriptRoot
$name = "kys-swarm-$Version-win-x64"
$package = Join-Path $root "output/swarm/$name"
if ((Test-Path -LiteralPath $package) -or (Test-Path -LiteralPath "$package.zip")) {
    throw "Package already exists. Choose a new -Version for $name."
}

$properties = & $MSBuild (Join-Path $root 'swarm/kys_swarm.vcxproj') -nologo /p:Configuration=Release /p:Platform=x64 `
    '-getProperty:_ZVcpkgCurrentInstalledDir,VCInstallDir,VCToolsVersion'
if ($LASTEXITCODE) { throw 'Unable to resolve the SWARM Release dependencies.' }
$props = ($properties | ConvertFrom-Json).Properties
$triplet = $props._ZVcpkgCurrentInstalledDir
$crt = Join-Path $props.VCInstallDir "Redist/MSVC/$($props.VCToolsVersion)/x64/Microsoft.VC*.CRT"

New-Item -ItemType Directory -Path $package | Out-Null
Copy-Item -LiteralPath (Join-Path $root 'build/swarm/Release/kys_swarm.exe') -Destination $package
# Use the same set of runtime libraries as CopyKysRuntimeLibraries, plus the app-local x64 CRT.
foreach ($folder in @((Join-Path $triplet 'bin'), $crt)) {
    $libraries = Get-ChildItem -Path (Join-Path $folder '*.dll') -File
    if (!$libraries) { throw "Missing runtime libraries in $folder" }
    $libraries | Copy-Item -Destination $package
}
Write-ReleaseNotices -DestinationDir $package -ManifestDir $root -TripletDir $triplet
Push-Location $root
try {
    Invoke-ProjectPython -ProjectDir $root -ArgumentList @('-m', 'wasm.swarm_assets', 'windows', $package)
} finally {
    Pop-Location
}
Set-Utf8NoBomFileContent -Path "$package/game/config/release.ini" -Content (Get-ReleaseVersionConfigContent -Version $Version)
Set-Utf8NoBomFileContent -Path "$package/game/save/setting.json" -Content (Get-DefaultReleaseSettingsJson)
New-ZipFromDirectory -SourceDir $package -ZipPath "$package.zip"
Write-Host "SWARM Windows release: $package.zip"
