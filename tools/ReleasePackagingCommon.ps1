Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'GameConfigCommon.ps1')

Add-Type -AssemblyName System.IO.Compression.FileSystem

$script:utf8NoBomEncoding = [System.Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = $script:utf8NoBomEncoding
$OutputEncoding = $script:utf8NoBomEncoding

function Write-ReleaseNotices
{
    param(
        [Parameter(Mandatory)][string]$DestinationDir,
        [Parameter(Mandatory)][string]$TripletDir,
        [Parameter(Mandatory)][string]$ManifestDir
    )

    $root = Split-Path $PSScriptRoot
    $share = Join-Path $TripletDir 'share'
    $notices = [ordered]@{ 'KYS Reimagined' = Join-Path $root 'LICENSE' }
    foreach ($name in 'Upstream', 'Cocos2dx', 'OpenCC-Apache-2.0', 'Apache-2.0', 'LXGW-ZhenKai-OFL', 'CascadiaMono-OFL', 'FluidR3-MIT', 'stb_vorbis', 'RuntimeAssets') {
        $notices[$name] = Join-Path $root "licenses/$name.txt"
    }

    # Include transitive dependencies from the target installation.
    foreach ($file in Get-ChildItem -LiteralPath $share -Recurse -File -Filter copyright | Sort-Object FullName) {
        $notices["vcpkg / $($file.Directory.Name)"] = $file.FullName
    }
    foreach ($metadata in Get-ChildItem -LiteralPath $share -Recurse -File -Filter vcpkg.spdx.json) {
        $port = $metadata.Directory.Name
        # boost-uninstall contains only vcpkg bookkeeping.
        if ($port -ne 'boost-uninstall' -and !$notices.Contains("vcpkg / $port")) {
            throw "Missing $port copyright in $share"
        }
    }
    $manifest = Get-Content -LiteralPath (Join-Path $ManifestDir 'vcpkg.json') -Raw | ConvertFrom-Json
    foreach ($dependency in $manifest.dependencies) {
        $port = if ($dependency -is [string]) { $dependency } else { $dependency.name }
        if (!$notices.Contains("vcpkg / $port")) {
            throw "Missing $port copyright in $share"
        }
    }

    $sections = foreach ($entry in $notices.GetEnumerator()) {
        $body = [IO.File]::ReadAllText($entry.Value).TrimEnd()
        if (!$body) { throw "Empty license notice: $($entry.Value)" }
        "=== $($entry.Key) ===`n`n$body`n"
    }
    $outputPath = Join-Path (Resolve-Path -LiteralPath $DestinationDir).Path 'LICENSES.txt'
    [IO.File]::WriteAllText($outputPath, ($sections -join "`n"), $script:utf8NoBomEncoding)
}

function Ensure-PathExists
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path,

        [Parameter(Mandatory = $true)]
        [string]$Message
    )

    if (-not (Test-Path $Path))
    {
        throw $Message
    }
}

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

function Invoke-RobocopyMirror
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$Source,

        [Parameter(Mandatory = $true)]
        [string]$Destination,

        [string[]]$ExcludeDirectories = @(),

        [string[]]$ExcludeFiles = @()
    )

    New-Item -ItemType Directory -Force -Path $Destination | Out-Null

    $arguments = @(
        $Source,
        $Destination,
        '/MIR',
        '/NFL',
        '/NDL',
        '/NJH',
        '/NJS',
        '/NC',
        '/NS',
        '/NP'
    )

    if ($ExcludeDirectories.Count -gt 0)
    {
        $arguments += '/XD'
        $arguments += $ExcludeDirectories
    }

    if ($ExcludeFiles.Count -gt 0)
    {
        $arguments += '/XF'
        $arguments += $ExcludeFiles
    }

    $previousNativeErrorPreference = $null
    $hasNativeErrorPreference = $PSVersionTable.PSVersion.Major -ge 7 -and (Get-Variable -Name PSNativeCommandUseErrorActionPreference -ErrorAction SilentlyContinue)
    if ($hasNativeErrorPreference)
    {
        $previousNativeErrorPreference = $PSNativeCommandUseErrorActionPreference
        $PSNativeCommandUseErrorActionPreference = $false
    }

    try
    {
        & robocopy @arguments
    }
    finally
    {
        if ($hasNativeErrorPreference)
        {
            $PSNativeCommandUseErrorActionPreference = $previousNativeErrorPreference
        }
    }

    if ($LASTEXITCODE -gt 7)
    {
        throw "robocopy failed with exit code $LASTEXITCODE"
    }
}

function Get-DefaultReleaseSettingsJson
{
    @'
{
   "positionSwapEnabled": false,
   "musicVolume": 31,
   "soundVolume": 14,
   "manualCamera": false,
   "battleSpeed": 1,
   "simplifiedChinese": false,
   "showBattleLog": false,
   "debugLatencyLog": false
}
'@
}

function Get-ReleaseVersionConfigContent
{
    param(
        [string]$Version
    )

    @"
[release]
version = $Version
"@
}

function Set-Utf8NoBomFileContent
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$Path,

        [Parameter(Mandatory = $true)]
        [string]$Content
    )

    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Path) | Out-Null
    [System.IO.File]::WriteAllText($Path, $Content, [System.Text.UTF8Encoding]::new($false))
}

function Copy-ReleaseGameAssets
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$SourceGameDir,

        [Parameter(Mandatory = $true)]
        [string]$DestinationGameDir,

        [string]$Version
    )

    Ensure-PathExists -Path $SourceGameDir -Message "Game directory not found: $SourceGameDir"
    $stampPath = Join-Path $SourceGameDir '.bootstrap-stamp.json'
    if (Test-Path -LiteralPath $stampPath)
    {
        $stamp = Get-Content -Raw -Encoding UTF8 -LiteralPath $stampPath | ConvertFrom-Json
        if ($stamp.profile -notin @('full', 'release') -or !$stamp.PSObject.Properties['files'])
        {
            throw 'Run bootstrap.ps1 -Profile release before packaging.'
        }
        $expected = [Collections.Generic.HashSet[string]]::new([string[]]$stamp.files, [StringComparer]::OrdinalIgnoreCase)
        $prefix = (Get-Item -LiteralPath $SourceGameDir).FullName.TrimEnd('\', '/')
        foreach ($file in Get-ChildItem -LiteralPath $prefix -File -Recurse)
        {
            $relative = $file.FullName.Substring($prefix.Length + 1).Replace('\', '/')
            if (!$expected.Remove($relative) -and $relative -notlike 'save/*' -and
                $relative -notin @('.bootstrap-stamp.json', 'config/release.ini'))
            {
                throw "Unexpected file in staged game: $relative. Bootstrap to an empty -ContentDir."
            }
        }
        if ($expected.Count) { throw "Missing staged assets: $($expected -join ', ')" }
    }

    $sourceSaveDir = Join-Path $SourceGameDir 'save'
    Ensure-PathExists -Path (Join-Path $sourceSaveDir 'allsin.grp.zip') -Message "Required map archive missing: $(Join-Path $sourceSaveDir 'allsin.grp.zip')"
    Ensure-PathExists -Path (Join-Path $sourceSaveDir 'alldef.grp.zip') -Message "Required map archive missing: $(Join-Path $sourceSaveDir 'alldef.grp.zip')"

    Invoke-RobocopyMirror -Source $SourceGameDir -Destination $DestinationGameDir `
        -ExcludeDirectories @('save', (Join-Path $SourceGameDir 'font\wasm')) `
        -ExcludeFiles @((Join-Path $SourceGameDir 'music\mid.sf3'), '*.gz', '*.br', '.bootstrap-stamp.json', 'release.ini')

    # Robocopy leaves excluded destination entries in place, including old WASM outputs.
    $wasmFontDir = Join-Path ([IO.Path]::GetFullPath($DestinationGameDir)) 'font\wasm'
    if (Test-Path -LiteralPath $wasmFontDir)
    {
        Remove-Item -LiteralPath $wasmFontDir -Recurse
    }
    # Cached pre-playlist stages may still contain the complete legacy collection.
    . (Join-Path $PSScriptRoot 'ChessMusic.ps1')
    $musicFiles = @(Get-ChessMusicFiles)
    $musicDir = Join-Path $DestinationGameDir 'music'
    if (Test-Path -LiteralPath $musicDir) {
        foreach ($file in Get-ChildItem -LiteralPath $musicDir -File -Filter '*.mid') {
            if ("music/$($file.Name)" -notin $musicFiles) { Remove-Item -LiteralPath $file.FullName }
        }
        foreach ($track in $musicFiles) {
            Ensure-PathExists -Path (Join-Path $DestinationGameDir $track) -Message "Missing chess music: $track"
        }
    }
    $wasmSoundFont = Join-Path $DestinationGameDir 'music\mid.sf3'
    if (Test-Path -LiteralPath $wasmSoundFont)
    {
        Remove-Item -LiteralPath $wasmSoundFont
    }
    Get-ChildItem -LiteralPath $DestinationGameDir -Recurse -File |
        Where-Object { $_.Extension -in @('.gz', '.br') } |
        ForEach-Object { Remove-Item -LiteralPath $_.FullName }

    Sync-GameConfig -ProjectDir (Split-Path -Parent $PSScriptRoot) -GameDir $DestinationGameDir

    $destSaveDir = Join-Path $DestinationGameDir 'save'
    if (Test-Path $destSaveDir)
    {
        Remove-Item -Recurse -LiteralPath $destSaveDir
    }
    New-Item -ItemType Directory -Force -Path $destSaveDir | Out-Null

    foreach ($archive in Get-ChildItem -Path $sourceSaveDir -Filter '*.grp.zip' -File -ErrorAction SilentlyContinue)
    {
        Copy-Item $archive.FullName $destSaveDir -Force
    }

    Set-Utf8NoBomFileContent -Path (Join-Path $destSaveDir 'setting.json') -Content (Get-DefaultReleaseSettingsJson)

    if (-not [string]::IsNullOrWhiteSpace($Version))
    {
        Set-Utf8NoBomFileContent -Path (Join-Path $DestinationGameDir 'config\release.ini') -Content (Get-ReleaseVersionConfigContent -Version $Version)
    }
}

function New-ZipFromDirectory
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$SourceDir,

        [Parameter(Mandatory = $true)]
        [string]$ZipPath
    )

    Ensure-PathExists -Path $SourceDir -Message "Source directory not found: $SourceDir"

    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $ZipPath) | Out-Null
    if (Test-Path $ZipPath)
    {
        Remove-Item -LiteralPath $ZipPath
    }

    [System.IO.Compression.ZipFile]::CreateFromDirectory($SourceDir, $ZipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)
}

function Format-FileSize
{
    param(
        [Parameter(Mandatory = $true)]
        [long]$Bytes
    )

    if ($Bytes -ge 1GB)
    {
        return '{0:N2} GB' -f ($Bytes / 1GB)
    }

    if ($Bytes -ge 1MB)
    {
        return '{0:N2} MB' -f ($Bytes / 1MB)
    }

    if ($Bytes -ge 1KB)
    {
        return '{0:N2} KB' -f ($Bytes / 1KB)
    }

    "$Bytes B"
}

function Get-VersionedReleasePath
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$BasePath,

        [Parameter(Mandatory = $true)]
        [string]$Version
    )

    $trimmedBasePath = $BasePath.TrimEnd('\', '/')
    $parent = Split-Path -Parent $trimmedBasePath
    $leaf = Split-Path -Leaf $trimmedBasePath
    if ([string]::IsNullOrWhiteSpace($leaf))
    {
        throw "Base path must include a directory name: $BasePath"
    }

    if ([string]::IsNullOrWhiteSpace($parent))
    {
        return "$leaf+$Version"
    }

    Join-Path $parent "$leaf+$Version"
}

function Convert-VersionToAndroidVersionCode
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$Version
    )

    $match = [regex]::Match($Version, '^(\d+)\.(\d+)\.(\d+)$')
    if (-not $match.Success)
    {
        throw "Version must use major.minor.patch format for Android versionCode: $Version"
    }

    $major = [int]$match.Groups[1].Value
    $minor = [int]$match.Groups[2].Value
    $patch = [int]$match.Groups[3].Value
    return $major * 10000 + $minor * 100 + $patch
}
