# Private build helpers. The chess release and offline pack paths never call these.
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
    param([string]$ProjectDir, [string]$BuildDir)

    Push-Location -LiteralPath $ProjectDir
    try {
        Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList @('-m', 'wasm.swarm_assets', 'assets', $BuildDir)
        Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList @(
            (Join-Path $PSScriptRoot 'gen_manifest.py'),
            (Join-Path $BuildDir 'kys/game'),
            (Join-Path $BuildDir 'kys_manifest.js')
        )
    } finally {
        Pop-Location
    }
}
