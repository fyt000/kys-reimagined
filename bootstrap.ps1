<#
.SYNOPSIS
    Bootstraps a fresh checkout or git worktree of kys-reimagined with canonical game content.

.DESCRIPTION
    Assembles a self-contained runtime content directory (default: build/content/game) from:
      1. Tracked canonical configuration under config/
      2. Tracked approved custom assets under assets/
      3. Versioned external runtime asset packages declared in assets/external-runtime-assets.json,
         downloaded from the GitHub Release via authenticated `gh` (or copied from -LocalArchiveDir)
         into a reusable SHA256-verified local cache.

    Optionally synchronizes work/game-dev for local Debug/Release IDE launches while strictly
    preserving any existing player saves (save/*.json), save/setting.json, and config/release.ini.

.EXAMPLE
    .\bootstrap.ps1 -Profile headless
    .\bootstrap.ps1 -Profile full
    .\bootstrap.ps1 -Profile swarm
    .\bootstrap.ps1 -Profile release -ContentDir .\build\content\release-game
#>
[CmdletBinding()]
param(
    [ValidateSet('headless', 'full', 'release', 'swarm')]
    [string]$Profile = 'full',

    [string]$ContentDir = '',

    [string]$CacheDir = '',

    [string]$LocalArchiveDir = '',

    [switch]$SyncGameDev,

    [switch]$NoSyncGameDev,

    [switch]$Offline,

    [switch]$SkipDependencyCheck,

    # Native builds refresh existing full stages without downloading packages.
    [switch]$RefreshDesktop,

    [ValidateSet(1, 2)]
    [int]$WalkDensity = 2
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RepoRoot = $PSScriptRoot
$ManifestPath = Join-Path $RepoRoot 'assets/external-runtime-assets.json'
if (-not (Test-Path -LiteralPath $ManifestPath)) {
    throw "External runtime asset manifest not found: $ManifestPath"
}

$desktopDir = Join-Path $RepoRoot 'build/content/game'
$gameDevDir = Join-Path $RepoRoot 'work/game-dev'
$isSwarm = $Profile -eq 'swarm'
if ([string]::IsNullOrWhiteSpace($ContentDir)) {
    $ContentDir = if ($isSwarm) { Join-Path $RepoRoot 'build/swarm/game' } else { $desktopDir }
}
$ContentDir = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath($ContentDir))
if ($isSwarm -and ($SyncGameDev -or $RefreshDesktop -or $ContentDir -in @($desktopDir, $gameDevDir))) {
    throw 'SWARM needs a separate content directory. Use bootstrap.ps1 -Profile swarm.'
}

if ([string]::IsNullOrWhiteSpace($CacheDir)) {
    if (-not [string]::IsNullOrWhiteSpace($env:KYS_ASSET_CACHE)) {
        $CacheDir = $env:KYS_ASSET_CACHE
    } elseif (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
        $CacheDir = Join-Path $env:LOCALAPPDATA 'kys-reimagined/asset-cache'
    } else {
        $CacheDir = Join-Path $HOME '.cache/kys-reimagined/asset-cache'
    }
}
$CacheDir = [IO.Path]::GetFullPath($CacheDir)

$shouldSyncGameDev = ($Profile -eq 'full' -and -not $NoSyncGameDev) -or $SyncGameDev
$stampPath = Join-Path $ContentDir '.bootstrap-stamp.json'
$previous = if (Test-Path -LiteralPath $stampPath -PathType Leaf) {
    Get-Content -LiteralPath $stampPath -Raw -Encoding UTF8 | ConvertFrom-Json
}
if ($RefreshDesktop) {
    if (!$previous -or $previous.profile -ne 'full') { return }
    $Offline = $true
    if ($previous.PSObject.Properties['walkDensity']) { $WalkDensity = $previous.walkDensity }
}

function Test-ToolDependency {
    param([string]$Name, [string]$Hint, [switch]$Required)
    $cmd = Get-Command $Name -ErrorAction SilentlyContinue
    if (-not $cmd) {
        if ($Required) {
            throw "Missing required dependency '$Name'. $Hint"
        }
        Write-Warning "Optional dependency '$Name' not found. $Hint"
        return $false
    }
    return $true
}

if (-not $SkipDependencyCheck) {
    Test-ToolDependency -Name 'git' -Hint 'Install Git for Windows.' -Required | Out-Null
    if ($Profile -ne 'headless' -and -not $Offline -and [string]::IsNullOrWhiteSpace($LocalArchiveDir)) {
        Test-ToolDependency -Name 'gh' -Hint 'Install GitHub CLI and authenticate with `gh auth login` to download runtime assets, or pass -LocalArchiveDir.' | Out-Null
    }
}

function Get-FileSha256Lower {
    param([string]$Path)
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash.ToLowerInvariant()
}

function Ensure-VerifiedExternalPackage {
    param(
        [psobject]$Manifest,
        [psobject]$Package,
        [string]$CacheRoot,
        [string]$LocalDir,
        [bool]$IsOffline
    )

    # Different checkouts may populate a cold cache at the same time.
    $mutex = [Threading.Mutex]::new($false, "kys-asset-$($Package.sha256)")
    try {
        try { $mutex.WaitOne() | Out-Null }
        catch [Threading.AbandonedMutexException] { } # This process now owns the lock.
        try {
            return Install-VerifiedExternalPackage @PSBoundParameters
        } finally {
            $mutex.ReleaseMutex()
        }
    } finally {
        $mutex.Dispose()
    }
}

function Install-VerifiedExternalPackage {
    param($Manifest, $Package, $CacheRoot, $LocalDir, $IsOffline)
    $tagDir = Join-Path $CacheRoot $Manifest.releaseTag
    New-Item -ItemType Directory -Path $tagDir -Force | Out-Null
    $cachedZip = Join-Path $tagDir $Package.file
    $expectedHash = $Package.sha256.ToLowerInvariant()

    if (Test-Path -LiteralPath $cachedZip) {
        $actualHash = Get-FileSha256Lower -Path $cachedZip
        if ($actualHash -eq $expectedHash) {
            Write-Host "[cache] Verified $($Package.file) ($($actualHash.Substring(0, 12))...)"
            return $cachedZip
        }
        Write-Warning "Cached archive $($Package.file) failed SHA256 check (got $actualHash, expected $expectedHash); replacing."
        Remove-Item -LiteralPath $cachedZip
    }

    $tempZip = "$cachedZip.$([guid]::NewGuid()).tmp"
    try {
        if (-not [string]::IsNullOrWhiteSpace($LocalDir)) {
            Copy-Item -LiteralPath (Join-Path $LocalDir $Package.file) -Destination $tempZip
        } elseif ($IsOffline) {
            throw "Offline mode: required archive '$($Package.file)' is missing from $tagDir"
        } else {
            Write-Host "[download] Fetching $($Package.file) from $($Manifest.repository)@$($Manifest.releaseTag)..."
            & gh release download $Manifest.releaseTag --repo $Manifest.repository --pattern $Package.file --output $tempZip
            if ($LASTEXITCODE -ne 0) {
                throw "Download failed for $($Package.file). Check gh auth status and access to $($Manifest.repository)."
            }
        }
        $downloadedHash = Get-FileSha256Lower -Path $tempZip
        if ($downloadedHash -ne $expectedHash) {
            throw "SHA256 mismatch for $($Package.file) (got $downloadedHash, expected $expectedHash)"
        }
        Move-Item -LiteralPath $tempZip -Destination $cachedZip
    } finally {
        if (Test-Path -LiteralPath $tempZip) {
            Remove-Item -LiteralPath $tempZip
        }
    }
    Write-Host "[cache] Verified $($Package.file) ($($expectedHash.Substring(0, 12))...)"
    return $cachedZip
}

function Get-StagingPath {
    param([string]$RelativePath)
    $rel = $RelativePath.Replace('\', '/')
    if ($rel -match '(^/|:|(^|/)\.\.?(/|$))' -or $rel -eq 'config/release.ini' -or
        $rel -like 'save/*') {
        throw "Unexpected runtime asset path: $rel"
    }
    $stagedFiles.Add($rel) | Out-Null
    $target = Join-Path $ContentDir $rel
    [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
    return $target
}

function Get-TrackedAssets {
    param([string]$Folder)
    foreach ($file in Get-ChildItem -LiteralPath (Join-Path $assetsRoot $Folder) -Recurse -File) {
        $rel = $file.FullName.Substring($assetsRoot.Length + 1).Replace('\', '/')
        if (!$isSwarm -and $rel -like 'resource/swarm/*') { continue }
        # The renderer reads one walk archive and takes its density from the archive marker.
        if ($rel -eq 'resource/chess-walk@1x.zip') { continue }
        $source = $file
        if ($rel -like 'resource/fight/fight*.zip' -or $rel -like 'resource/battle_vfx/*.zip') {
            $source = Get-Item -LiteralPath (Join-Path $spriteStage $rel.Substring('resource/'.Length))
        }
        if ($rel -eq 'resource/chess-walk.zip' -and $WalkDensity -eq 1) {
            $source = Get-Item -LiteralPath (Join-Path $file.DirectoryName 'chess-walk@1x.zip')
        }
        [pscustomobject]@{ Path = $rel; Source = $source }
    }
}

$assetsRoot = Join-Path $RepoRoot 'assets'
$spriteSource = Join-Path $assetsRoot 'resource'
$spriteStage = Join-Path $RepoRoot 'build/baked-sprites'
if ($Profile -ne 'headless' -and (Test-Path -LiteralPath (Join-Path $RepoRoot 'config/chess_magics.yaml'))) {
    . (Join-Path $RepoRoot 'tools/GameConfigCommon.ps1')
    Invoke-ProjectPython -ProjectDir $RepoRoot -ArgumentList @((Join-Path $RepoRoot 'tools/content/skill_art.py'))
}
if ($Profile -ne 'headless' -and ((Test-Path "$spriteSource/fight") -or (Test-Path "$spriteSource/battle_vfx"))) {
    . (Join-Path $RepoRoot 'tools/GameConfigCommon.ps1')
    Invoke-ProjectPython -ProjectDir $RepoRoot -ArgumentList @(
        (Join-Path $RepoRoot 'tools/art/bake_sprites.py'),
        $spriteSource, (Join-Path $CacheDir 'baked-sprites'), $spriteStage
    )
}
$trackedAssets = @(
    Get-TrackedAssets 'cc'
    if ($Profile -ne 'headless') {
        Get-TrackedAssets 'resource'
        if ($isSwarm) {
            Invoke-ProjectPython -ProjectDir $RepoRoot -ArgumentList @(
                (Join-Path $RepoRoot 'tools/art/pack_swarm.py'),
                (Join-Path $spriteSource 'fight'), (Join-Path $spriteStage 'fight')
            )
            [pscustomobject]@{ Path = 'resource/fight/swarm.zip'; Source = Get-Item "$spriteStage/fight/swarm.zip" }
        }
    }
)

# Additions, removals and changes to external packages need the normal bootstrap
# below to update ownership and retire old files. In-place art edits do not.
$assetPaths = ($trackedAssets | ForEach-Object Path | Sort-Object) -join "`n"
$sourceConfigDir = Join-Path $RepoRoot 'config'
$roleSource = Join-Path $sourceConfigDir 'chess_roles.yaml'
$artCatalog = Join-Path $assetsRoot 'art-catalog.csv'
# Changing either the role owners or the source bindings can retire a legacy sprite.
if ($Profile -ne 'headless' -and (Test-Path -LiteralPath $roleSource)) {
    $assetPaths += "`n$(Get-FileSha256Lower $roleSource)"
    if (Test-Path -LiteralPath $artCatalog) { $assetPaths += "`n$(Get-FileSha256Lower $artCatalog)" }
}
$inventory = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData(
    [Text.Encoding]::UTF8.GetBytes("$(Get-FileSha256Lower $ManifestPath)`n$assetPaths")))
# A stage from before KROL needs one full sync to retire the YAML and update its stamp.
if ($RefreshDesktop -and $previous.PSObject.Properties['assetInventory'] -and $previous.assetInventory -eq $inventory -and
    $previous.files -notcontains 'config/chess_roles.yaml') {
    foreach ($asset in $trackedAssets) {
        foreach ($root in $ContentDir, $gameDevDir) {
            $copy = [IO.FileInfo]::new([IO.Path]::Combine($root, $asset.Path))
            # File.Copy preserves timestamps, including when switching to an older revision.
            if ($copy.Exists -and $copy.Length -eq $asset.Source.Length -and
                $copy.LastWriteTimeUtc -eq $asset.Source.LastWriteTimeUtc) { continue }
            Write-Host "[sync] Updating $($copy.FullName)"
            $copy.Directory.Create()
            [IO.File]::Copy($asset.Source.FullName, $copy.FullName, $true)
        }
    }
    return
}

$manifest = Get-Content -LiteralPath $ManifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
$packageProfile = if ($isSwarm) { 'full' } else { $Profile }
$selectedPackages = @($manifest.packages | Where-Object { $_.profiles -contains $packageProfile })

Write-Host "=== Bootstrapping kys-reimagined ==="
Write-Host "Profile    : $Profile"
Write-Host "ContentDir : $ContentDir"
Write-Host "CacheDir   : $CacheDir"
Write-Host "Packages   : $(($selectedPackages | ForEach-Object { $_.id }) -join ', ')"

New-Item -ItemType Directory -Path $ContentDir -Force | Out-Null
$stagedFiles = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)

$useLegacy = ($selectedPackages | ForEach-Object { $_.id }) -contains 'legacy-sprites'
if ($useLegacy -or (Test-Path -LiteralPath $roleSource)) {
    . (Join-Path $RepoRoot 'tools/GameConfigCommon.ps1')
    $legacyArt = if ($useLegacy) { $artCatalog }
    $legacyFiles = Invoke-CompileRoles -ProjectDir $RepoRoot -ConfigDir $sourceConfigDir `
        -OutputPath (Get-StagingPath 'config/chess_roles.bin') -LegacyArt $legacyArt | ConvertFrom-Json -AsHashtable
}

# 1. Extract verified external runtime packages first (so tracked custom assets in assets/ always take precedence)
Add-Type -AssemblyName System.IO.Compression.FileSystem
$verifiedSummary = @()
if (($selectedPackages | ForEach-Object { $_.id }) -contains 'audio') {
    . (Join-Path $RepoRoot 'tools/ChessMusic.ps1')
    $musicFiles = @(Get-ChessMusicFiles)
}
foreach ($pkg in $selectedPackages) {
    $zipPath = Ensure-VerifiedExternalPackage -Manifest $manifest -Package $pkg -CacheRoot $CacheDir -LocalDir $LocalArchiveDir -IsOffline $Offline.IsPresent
    $archive = [IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        foreach ($entry in $archive.Entries) {
            if ([string]::IsNullOrEmpty($entry.Name)) { continue }
            $relative = $entry.FullName.Replace('\', '/')
            # Standalone archives carry notices. Releases bundle them in LICENSES.txt.
            if ($relative -like 'licenses/*.txt') { continue }
            if ($pkg.id -eq 'audio' -and $relative -like 'music/*.mid' -and $relative -notin $musicFiles) { continue }
            # Git owns the complete item group, including its index. Don't restore retired icons.
            if ($pkg.id -eq 'legacy-sprites' -and $relative -like 'resource/item/*') { continue }
            if ($pkg.id -eq 'legacy-sprites' -and $relative -match '^resource/(head/\d+\.webp|fight/fight\d+\.zip)$') {
                if (!$legacyFiles.ContainsKey($relative)) { continue }
                $relative = $legacyFiles[$relative]
            }
            $destPath = Get-StagingPath $relative
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destPath, $true)
        }
    } finally {
        $archive.Dispose()
    }
    if ($pkg.id -eq 'audio') {
        foreach ($track in $musicFiles) {
            if (!$stagedFiles.Contains($track)) { throw "Missing chess music in audio archive: $track" }
        }
    }
    if ($pkg.id -eq 'legacy-sprites') {
        foreach ($path in $legacyFiles.Values) {
            if (!$stagedFiles.Contains($path)) { throw "Missing legacy artwork in sprite archive: $path" }
        }
    }
    $verifiedSummary += @{ id = $pkg.id; file = $pkg.file; sha256 = $pkg.sha256 }
}

# 2. Overlay tracked canonical assets (always authoritative over legacy packages)
foreach ($asset in $trackedAssets) {
    [IO.File]::Copy($asset.Source.FullName, (Get-StagingPath $asset.Path), $true)
}

# 3. Sync canonical configuration, compiled catalogs, and changelog
$compiledSources = @('chess_battlefields.yaml', 'chess_battle_maps.yaml', 'chess_roles.yaml')
foreach ($yaml in Get-ChildItem -LiteralPath $sourceConfigDir -Filter '*.yaml' -File) {
    if ($yaml.Name -notlike 'chess_*.yaml') { continue }
    if ($yaml.Name -in $compiledSources) { continue }
    [IO.File]::Copy($yaml.FullName, (Get-StagingPath "config/$($yaml.Name)"), $true)
}
if ($isSwarm) {
    [IO.File]::Copy((Join-Path $RepoRoot 'swarm/swarm_effects.yaml'), (Get-StagingPath 'config/swarm_effects.yaml'), $true)
    $swarmChangelog = Join-Path $RepoRoot 'swarm/changelog.md'
    if (Test-Path -LiteralPath $swarmChangelog) {
        [IO.File]::Copy($swarmChangelog, (Get-StagingPath 'config/swarm_changelog.md'), $true)
    }
}
if ((Test-Path -LiteralPath (Join-Path $sourceConfigDir 'chess_battlefields.yaml') -PathType Leaf) -and
    (Test-Path -LiteralPath (Join-Path $sourceConfigDir 'chess_battle_maps.yaml') -PathType Leaf)) {
    . (Join-Path $RepoRoot 'tools/GameConfigCommon.ps1')
    Invoke-CompileBattleMaps -ProjectDir $RepoRoot -ConfigDir $sourceConfigDir -OutputPath (Get-StagingPath 'config/chess_maps.bin') -IfStale
}
$changelogSrc = Join-Path $RepoRoot 'docs/更新日志.md'
if (Test-Path -LiteralPath $changelogSrc) {
    [IO.File]::Copy($changelogSrc, (Get-StagingPath 'config/changelog.md'), $true)
}

# Retire only files this checkout previously staged. Enumerate actual files so a
# malformed stamp cannot supply a deletion path outside the selected directory.
if ($previous) {
    if ($previous.PSObject.Properties['files'] -and $previous.repository -eq $manifest.repository) {
        $obsolete = [Collections.Generic.HashSet[string]]::new([string[]]$previous.files, [StringComparer]::OrdinalIgnoreCase)
        $obsolete.ExceptWith($stagedFiles)
        if ($obsolete.Count) {
            $prefix = (Get-Item -LiteralPath $ContentDir).FullName.TrimEnd('\', '/')
            foreach ($file in Get-ChildItem -LiteralPath $prefix -File -Recurse) {
                $rel = $file.FullName.Substring($prefix.Length + 1).Replace('\', '/')
                if ($obsolete.Contains($rel) -and $rel -match '^(cc|font|list|music|resource|sound)/|^config/(swarm_effects\.yaml|swarm_changelog\.md|chess_[^/]+\.yaml|chess_(maps|roles)\.bin|changelog\.md)$|^save/(allsin|alldef)\.grp\.zip$') {
                    # Retire local copies only when they still match the previous stage byte for byte.
                    if ($shouldSyncGameDev -and $Profile -eq 'full') {
                        $local = Join-Path $RepoRoot "work/game-dev/$rel"
                        if ((Test-Path -LiteralPath $local -PathType Leaf) -and
                            (Get-FileHash -LiteralPath $local).Hash -eq (Get-FileHash -LiteralPath $file.FullName).Hash) {
                            Remove-Item -LiteralPath $local
                        }
                    }
                    Remove-Item -LiteralPath $file.FullName
                }
            }
        }
    }
}

# 4. Write bootstrap stamp for diagnostics
$stamp = @{
    profile = $Profile
    walkDensity = $WalkDensity
    assetInventory = $inventory
    releaseTag = $manifest.releaseTag
    repository = $manifest.repository
    packages = $verifiedSummary
    files = @($stagedFiles | Sort-Object)
    timestampUtc = [DateTime]::UtcNow.ToString('o')
}
[IO.File]::WriteAllText(
    $stampPath,
    ($stamp | ConvertTo-Json -Depth 4) + "`n",
    [Text.UTF8Encoding]::new($false)
)

# 5. Optionally sync work/game-dev while preserving local player saves, setting.json, and release.ini
if ($shouldSyncGameDev) {
    Write-Host "[sync] Updating $gameDevDir (preserving user saves, setting.json, and release.ini)..."
    # Never propagate player files or leftovers from an earlier bootstrap.
    foreach ($rel in $stagedFiles) {
        $target = Join-Path $gameDevDir $rel
        [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target)) | Out-Null
        [IO.File]::Copy((Join-Path $ContentDir $rel), $target, $true)
    }
}

Write-Host "Bootstrap complete ($Profile): $ContentDir"
