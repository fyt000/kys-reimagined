#Requires -Version 7.4
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+$')][string]$Version,
    [ValidateRange(1, 2147483647)][int]$BuildNumber = 1,
    [string]$VcpkgRoot = (Join-Path $PSScriptRoot '../build/vcpkg')
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
if (!$IsMacOS) { throw 'The device build requires macOS and Xcode.' }
$root = Split-Path $PSScriptRoot
$build = Join-Path $root 'build/ios'
$game = Join-Path $root 'build/ios-game'
. (Join-Path $root 'tools/ReleasePackagingCommon.ps1')

$env:VCPKG_ROOT = (Resolve-Path -LiteralPath $VcpkgRoot).Path
# setup-python exports Python3_ROOT_DIR, which can take precedence over uv's venv.
$python = python -c 'import sys, yaml; print(sys.executable)'
$options = @(
    '-S', $root, '-B', $build, '-G', 'Xcode',
    "-DPython3_EXECUTABLE:FILEPATH=$python",
    "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake",
    "-DVCPKG_OVERLAY_TRIPLETS=$PSScriptRoot/triplets",
    '-DVCPKG_TARGET_TRIPLET=arm64-ios',
    '-DVCPKG_MANIFEST_NO_DEFAULT_FEATURES=ON', '-DVCPKG_MANIFEST_FEATURES=graphics',
    '-DVCPKG_INSTALL_OPTIONS=--clean-after-build',
    '-DCMAKE_SYSTEM_NAME=iOS', '-DCMAKE_OSX_SYSROOT=iphoneos', '-DCMAKE_OSX_ARCHITECTURES=arm64',
    '-DCMAKE_OSX_DEPLOYMENT_TARGET=17.0', '-DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO',
    '-DCMAKE_CONFIGURATION_TYPES=Release', '-DBUILD_TESTING=OFF', '-DKYS_BUILD_CHESS_CLI=OFF',
    "-DKYS_IOS_VERSION=$Version", "-DKYS_IOS_BUILD=$BuildNumber"
)
try {
    cmake @options
} catch {
    # vcpkg reports local log paths which disappear when the runner is recycled.
    Get-ChildItem "$env:VCPKG_ROOT/buildtrees" -File -Recurse -Filter '*.log' -ErrorAction SilentlyContinue |
        Where-Object { $_.Length -and $_.Name -match '-(out|err)\.log$' } |
        Sort-Object LastWriteTimeUtc -Descending | Select-Object -First 4 |
        ForEach-Object {
            Write-Host $_.FullName
            Get-Content -LiteralPath $_.FullName -Tail 40
        }
    throw
}
cmake --build $build --config Release --target kys --parallel 3

$app = (Get-Content -Raw -LiteralPath "$build/app-Release.txt").Trim()
$binary = Join-Path $app 'KYSChess'
xcrun lipo $binary -verify_arch arm64
if (!(xcrun vtool -show-build $binary | Select-String '^\s*platform\s+IOS\s*$')) {
    throw 'Expected an iOS device executable.'
}
if (xcrun otool -l $binary | Select-String 'cmd LC_CODE_SIGNATURE') {
    throw 'Unexpected code signature in device executable.'
}
foreach ($line in (xcrun otool -L $binary | Select-Object -Skip 1)) {
    if ($line.TrimStart() -notmatch '^(/System/Library/|/usr/lib/)') { throw "Unbundled runtime dependency: $line" }
}

Write-ReleaseNotices -DestinationDir $build -TripletDir "$build/vcpkg_installed/arm64-ios" -ManifestDir $root
Set-Utf8NoBomFileContent -Path "$build/default-setting.json" -Content (Get-DefaultReleaseSettingsJson)
Set-Utf8NoBomFileContent -Path "$build/release.ini" -Content (Get-ReleaseVersionConfigContent -Version $Version)
& $python "$PSScriptRoot/package.py" $app $game $build
