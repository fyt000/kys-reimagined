function Resolve-KysPythonCommand
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir
    )

    $venvPython = Join-Path $ProjectDir '.venv\Scripts\python.exe'
    if (Test-Path -LiteralPath $venvPython)
    {
        return @($venvPython)
    }

    $python = Get-Command python -ErrorAction SilentlyContinue
    if ($null -ne $python)
    {
        return @($python.Source)
    }

    $py = Get-Command py -ErrorAction SilentlyContinue
    if ($null -ne $py)
    {
        return @($py.Source, '-3')
    }

    throw 'Python was not found. Install Python or create .venv before running this script.'
}

function Invoke-CompileBattleMaps
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir,

        [string]$ConfigDir = (Join-Path $ProjectDir 'config'),

        [string]$OutputPath = (Join-Path $ProjectDir 'config\chess_maps.bin'),

        [switch]$IfStale
    )

    $compiler = Join-Path $ProjectDir 'tools\maps\compile_battle_maps.py'
    if (-not (Test-Path -LiteralPath $compiler))
    {
        throw "Battle map compiler not found at $compiler"
    }

    $pythonCmd = @(Resolve-KysPythonCommand -ProjectDir $ProjectDir)
    $arguments = @()
    if ($pythonCmd.Count -gt 1)
    {
        $arguments += $pythonCmd[1..($pythonCmd.Count - 1)]
    }
    $arguments += @(
        $compiler,
        '--config-dir', $ConfigDir,
        '--output', $OutputPath
    )
    if ($IfStale)
    {
        $arguments += '--if-stale'
    }

    & $pythonCmd[0] @arguments
    if ($LASTEXITCODE -ne 0)
    {
        throw "Battle map compilation failed with exit code $LASTEXITCODE"
    }
}

function Sync-StagedRuntimeConfig
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir,

        [Parameter(Mandatory = $true)]
        [string[]]$ConfigDirs
    )

    $sourceConfigDir = Join-Path $ProjectDir 'config'
    $compiledMapsPath = Join-Path $sourceConfigDir 'chess_maps.bin'
    Invoke-CompileBattleMaps -ProjectDir $ProjectDir -ConfigDir $sourceConfigDir -OutputPath $compiledMapsPath -IfStale

    $excluded = @('chess_battlefields.yaml', 'chess_battle_maps.yaml')
    $changelog = Join-Path $ProjectDir 'docs\更新日志.md'

    foreach ($configDir in $ConfigDirs)
    {
        $parent = Split-Path -Parent $configDir
        if (-not (Test-Path -LiteralPath $parent))
        {
            continue
        }
        New-Item -ItemType Directory -Force -Path $configDir | Out-Null
        foreach ($yaml in Get-ChildItem -LiteralPath $sourceConfigDir -Filter 'chess_*.yaml' -File)
        {
            if ($yaml.Name -in $excluded) { continue }
            Copy-Item -LiteralPath $yaml.FullName -Destination (Join-Path $configDir $yaml.Name) -Force
        }
        Copy-Item -LiteralPath $compiledMapsPath -Destination (Join-Path $configDir 'chess_maps.bin') -Force
        foreach ($retired in $excluded)
        {
            $retiredPath = Join-Path $configDir $retired
            if (Test-Path -LiteralPath $retiredPath -PathType Leaf)
            {
                Remove-Item -LiteralPath $retiredPath -Force
            }
        }
        if (Test-Path -LiteralPath $changelog)
        {
            Copy-Item -LiteralPath $changelog -Destination (Join-Path $configDir 'changelog.md') -Force
        }
    }
}

function Sync-GameConfig
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir,

        [Parameter(Mandatory = $true)]
        [string]$GameDir
    )

    $sourceConfigDir = Join-Path $ProjectDir 'config'
    $destinationConfigDir = Join-Path $GameDir 'config'
    Ensure-PathExists -Path $sourceConfigDir -Message "Canonical config directory not found at $sourceConfigDir"

    Write-Host '=== Synchronizing game config ==='
    New-Item -ItemType Directory -Force -Path $destinationConfigDir | Out-Null

    $excluded = @('chess_battlefields.yaml', 'chess_battle_maps.yaml', 'chess_maps.bin')
    foreach ($item in Get-ChildItem -LiteralPath $sourceConfigDir)
    {
        if (-not $item.PSIsContainer -and $item.Name -in $excluded)
        {
            continue
        }
        Copy-Item -LiteralPath $item.FullName -Destination $destinationConfigDir -Recurse -Force
    }

    Invoke-CompileBattleMaps `
        -ProjectDir $ProjectDir `
        -ConfigDir $sourceConfigDir `
        -OutputPath (Join-Path $destinationConfigDir 'chess_maps.bin') `
        -IfStale

    foreach ($retired in @('chess_battlefields.yaml', 'chess_battle_maps.yaml'))
    {
        $retiredPath = Join-Path $destinationConfigDir $retired
        if (Test-Path -LiteralPath $retiredPath -PathType Leaf)
        {
            Remove-Item -LiteralPath $retiredPath -Force
        }
    }

    $changelog = Join-Path $ProjectDir 'docs\更新日志.md'
    if (Test-Path $changelog)
    {
        Copy-Item -Force $changelog (Join-Path $destinationConfigDir 'changelog.md')
    }
}
