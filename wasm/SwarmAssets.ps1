# Independent SWARM helpers. The chess release and offline pack paths never call these.
function New-SwarmWasmShell
{
    param([string]$ProjectDir, [string]$BuildDir)

    Push-Location -LiteralPath $ProjectDir
    try {
        Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList @('-m', 'wasm.swarm_assets', 'shell', $BuildDir)
    } finally {
        Pop-Location
    }
}

function Initialize-SwarmWasmAssets
{
    param([string]$ProjectDir, [string]$BuildDir, [string]$Version)

    Push-Location -LiteralPath $ProjectDir
    try {
        Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList @('-m', 'wasm.swarm_assets', 'assets', $BuildDir)
        if ($Version) {
            Set-Utf8NoBomFileContent -Path "$BuildDir/kys/game/config/release.ini" -Content (Get-ReleaseVersionConfigContent -Version $Version)
        }
        Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList @(
            (Join-Path $PSScriptRoot 'gen_manifest.py'),
            (Join-Path $BuildDir 'kys/game'),
            (Join-Path $BuildDir 'kys_manifest.js')
        )
    } finally {
        Pop-Location
    }
}

function New-SwarmWasmPackage
{
    param([string]$ProjectDir, [string]$BuildDir, [string]$DepsDir, [string]$Version)

    $site = Join-Path $ProjectDir "output/swarm/kys-swarm-$Version-web"
    if ((Test-Path -LiteralPath $site) -or (Test-Path -LiteralPath "$site.zip")) {
        throw "SWARM web package already exists. Choose a new -Version for $site."
    }
    New-Item -ItemType Directory -Path "$site/kys" | Out-Null
    foreach ($name in 'swarm.js', 'swarm.wasm.gz', 'kys_manifest.js', 'music-worker.js', 'sprite-worker.js',
             'music-loader.js', 'sprite-loader.js', 'wasm-loader.js', 'saves.js', 'favicon.png', 'apple-touch-icon.png') {
        Copy-Item -LiteralPath (Join-Path $BuildDir $name) -Destination $site
    }
    Copy-Item -LiteralPath "$BuildDir/swarm.html" -Destination "$site/index.html"
    Copy-Item -LiteralPath "$BuildDir/kys/game" -Recurse -Destination "$site/kys/game"
    Set-Utf8NoBomFileContent -Path "$site/_headers" -Content "/*`n  Cache-Control: no-cache`n"
    Write-ReleaseNotices -DestinationDir $site -ManifestDir $PSScriptRoot -TripletDir $DepsDir
    New-ZipFromDirectory -SourceDir $site -ZipPath "$site.zip"
    Write-Host "SWARM hosted release: $site.zip"
}
