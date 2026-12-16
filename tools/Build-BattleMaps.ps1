[CmdletBinding()]
param(
    [string]$ProjectDir = (Split-Path -Parent $PSScriptRoot),
    [string]$ConfigDir,
    [string]$Output,
    [switch]$IfStale,
    [switch]$RolesOnly,
    [switch]$SyncGameDirs,
    [switch]$CatalogsReady
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'GameConfigCommon.ps1')

if ($SyncGameDirs)
{
    & (Join-Path $ProjectDir 'bootstrap.ps1') -RefreshDesktop
    # The native build has already checked both catalogs in kys_chess_core.
    if (!$CatalogsReady) { Update-GameCatalogs -ProjectDir $ProjectDir }
    foreach ($name in 'build/content/game', 'work/game-dev')
    {
        $dir = Join-Path $ProjectDir $name
        if (Test-Path -LiteralPath $dir -PathType Container)
        {
            Sync-GameConfig -ProjectDir $ProjectDir -GameDir $dir -Development
        }
    }
    exit 0
}

$resolvedConfigDir = if ([string]::IsNullOrWhiteSpace($ConfigDir)) { Join-Path $ProjectDir 'config' } else { $ConfigDir }
if ($RolesOnly)
{
    Invoke-CompileRoles -ProjectDir $ProjectDir -ConfigDir $resolvedConfigDir
    exit 0
}
$resolvedOutput = if ([string]::IsNullOrWhiteSpace($Output)) { Join-Path $resolvedConfigDir 'chess_maps.bin' } else { $Output }

Invoke-CompileBattleMaps -ProjectDir $ProjectDir -ConfigDir $resolvedConfigDir -OutputPath $resolvedOutput -IfStale:$IfStale
