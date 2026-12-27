function Invoke-NativeCommand
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$FilePath,

        [string[]]$ArgumentList = @()
    )

    & $FilePath @ArgumentList
    if ($LASTEXITCODE -ne 0)
    {
        throw "Command failed with exit code ${LASTEXITCODE}: $FilePath $($ArgumentList -join ' ')"
    }
}

function Invoke-ProjectPython
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir,

        [Parameter(Mandatory = $true)]
        [string[]]$ArgumentList
    )

    $venvPython = Join-Path $ProjectDir '.venv\Scripts\python.exe'
    if (Test-Path $venvPython)
    {
        Invoke-NativeCommand -FilePath $venvPython -ArgumentList $ArgumentList
        return
    }

    $python = Get-Command python -ErrorAction SilentlyContinue
    if ($null -ne $python)
    {
        Invoke-NativeCommand -FilePath $python.Source -ArgumentList $ArgumentList
        return
    }

    $py = Get-Command py -ErrorAction SilentlyContinue
    if ($null -ne $py)
    {
        Invoke-NativeCommand -FilePath $py.Source -ArgumentList (@('-3') + $ArgumentList)
        return
    }

    throw 'Python was not found. Install Python or create .venv before running this script.'
}

function Invoke-CompileBattleMaps
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir,
        [string]$ConfigDir = (Join-Path $ProjectDir 'config'),
        [string]$OutputPath = (Join-Path $ConfigDir 'chess_maps.bin'),
        [switch]$IfStale
    )
    $arguments = @(
        (Join-Path $ProjectDir 'tools/maps/compile_battle_maps.py'),
        '--config-dir', $ConfigDir,
        '--output', $OutputPath
    )
    if ($IfStale) { $arguments += '--if-stale' }
    Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList $arguments
}

function Invoke-CompileRoles
{
    param(
        [Parameter(Mandatory = $true)][string]$ProjectDir,
        [string]$ConfigDir = (Join-Path $ProjectDir 'config'),
        [string]$OutputPath = (Join-Path $ConfigDir 'chess_roles.bin'),
        [string]$LegacyArt
    )
    $arguments = @(
        (Join-Path $ProjectDir 'tools/content/compile_roles.py'),
        '--config-dir', $ConfigDir, '--output', $OutputPath, '--if-stale'
    )
    if ($LegacyArt) { $arguments += '--legacy-art', $LegacyArt }
    Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList $arguments
}

function Update-GameCatalogs
{
    param([Parameter(Mandatory)][string]$ProjectDir)
    Invoke-CompileBattleMaps -ProjectDir $ProjectDir -IfStale
    Invoke-CompileRoles -ProjectDir $ProjectDir
}

function Copy-GameConfigFile
{
    param([string]$Source, [string]$Destination)
    # Compare bytes so a checkout with older timestamps still stages correctly.
    if ([IO.File]::Exists($Destination) -and
        [Linq.Enumerable]::SequenceEqual[byte](
            [IO.File]::ReadAllBytes($Source), [IO.File]::ReadAllBytes($Destination))) { return }
    [IO.File]::Copy($Source, $Destination, $true)
}

function Sync-GameConfig
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir,
        [Parameter(Mandatory = $true)]
        [string]$GameDir,
        [switch]$Development
    )

    $source = Join-Path $ProjectDir 'config'
    $destination = Join-Path $GameDir 'config'
    [void][IO.Directory]::CreateDirectory($destination)

    $compiledSources = @('chess_battlefields.yaml', 'chess_battle_maps.yaml', 'chess_roles.yaml')
    foreach ($item in Get-ChildItem -LiteralPath $source)
    {
        if ($Development -and $item.Name -notlike 'chess_*.yaml' -and $item.Name -notin @('chess_maps.bin', 'chess_roles.bin', 'swarm_effects.yaml')) { continue }
        if ($item.Name -in $compiledSources) { continue }
        if ($Development)
        {
            Copy-GameConfigFile $item.FullName (Join-Path $destination $item.Name)
        }
        else
        {
            Copy-Item -LiteralPath $item.FullName -Destination $destination -Recurse -Force
        }
    }
    # Bootstrap owns retirement of old development copies, preserving local edits.
    if (!$Development)
    {
        foreach ($name in $compiledSources)
        {
            $retired = Join-Path $destination $name
            if (Test-Path -LiteralPath $retired -PathType Leaf) { Remove-Item -LiteralPath $retired }
        }
    }
    $changelog = Join-Path $ProjectDir 'docs/更新日志.md'
    if (Test-Path -LiteralPath $changelog)
    {
        Copy-GameConfigFile $changelog (Join-Path $destination 'changelog.md')
    }
}
