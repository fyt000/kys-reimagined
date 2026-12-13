<#
.SYNOPSIS
    Bootstraps a fresh checkout or git worktree of kys-reimagined with canonical game content.

.DESCRIPTION
    Assembles a self-contained runtime content directory (default: build/content/game) from:
      1. Tracked canonical configuration under config/
      2. Tracked approved custom assets under assets/
      3. Versioned external runtime asset packages declared in assets/external-runtime-assets.json,
         downloaded from the private GitHub Release via authenticated `gh` (or copied from -LocalArchiveDir)
         into a reusable SHA256-verified local cache.

    Optionally synchronizes work/game-dev for local Debug/Release IDE launches while strictly
    preserving any existing player saves (save/*.json), save/setting.json, and config/release.ini.

.EXAMPLE
    .\bootstrap.ps1 -Profile headless
    .\bootstrap.ps1 -Profile full
    .\bootstrap.ps1 -Profile release -ContentDir .\build\content\release-game
#>
[CmdletBinding()]
param(
    [ValidateSet('headless', 'full', 'release')]
    [string]$Profile = 'full',

    [string]$ContentDir = '',

    [string]$CacheDir = '',

    [string]$LocalArchiveDir = '',

    [switch]$SyncGameDev,

    [switch]$NoSyncGameDev,

    [switch]$Offline,

    [switch]$SkipDependencyCheck
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$RepoRoot = $PSScriptRoot
$ManifestPath = Join-Path $RepoRoot 'assets\external-runtime-assets.json'
if (-not (Test-Path -LiteralPath $ManifestPath)) {
    throw "External runtime asset manifest not found: $ManifestPath"
}

if ([string]::IsNullOrWhiteSpace($ContentDir)) {
    $ContentDir = Join-Path $RepoRoot 'build\content\game'
}
$ContentDir = [IO.Path]::GetFullPath($ContentDir)

if ([string]::IsNullOrWhiteSpace($CacheDir)) {
    if (-not [string]::IsNullOrWhiteSpace($env:KYS_ASSET_CACHE)) {
        $CacheDir = $env:KYS_ASSET_CACHE
    } elseif (-not [string]::IsNullOrWhiteSpace($env:LOCALAPPDATA)) {
        $CacheDir = Join-Path $env:LOCALAPPDATA 'kys-reimagined\asset-cache'
    } else {
        $CacheDir = Join-Path $HOME '.cache\kys-reimagined\asset-cache'
    }
}
$CacheDir = [IO.Path]::GetFullPath($CacheDir)

$shouldSyncGameDev = ($Profile -eq 'full' -and -not $NoSyncGameDev) -or $SyncGameDev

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
    Test-ToolDependency -Name 'python' -Hint 'Install Python 3.11+ and run: python -m pip install -r requirements-test.txt' -Required | Out-Null
    Test-ToolDependency -Name 'git' -Hint 'Install Git for Windows.' -Required | Out-Null
    if (-not $Offline -and [string]::IsNullOrWhiteSpace($LocalArchiveDir)) {
        Test-ToolDependency -Name 'gh' -Hint 'Install GitHub CLI and authenticate with `gh auth login` to download private runtime assets, or pass -LocalArchiveDir.' | Out-Null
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

    if (-not [string]::IsNullOrWhiteSpace($LocalDir)) {
        $localCandidate = Join-Path $LocalDir $Package.file
        if (-not (Test-Path -LiteralPath $localCandidate)) {
            throw "External asset archive '$($Package.file)' not found in LocalArchiveDir: $LocalDir"
        }
        $localHash = Get-FileSha256Lower -Path $localCandidate
        if ($localHash -ne $expectedHash) {
            throw "SHA256 mismatch for $localCandidate (got $localHash, expected $expectedHash)"
        }
        Copy-Item -LiteralPath $localCandidate -Destination $cachedZip
        Write-Host "[local] Cached and verified $($Package.file)"
        return $cachedZip
    }

    if ($IsOffline) {
        throw "Offline mode: required external asset archive '$($Package.file)' (sha256=$expectedHash) is not present in cache: $tagDir"
    }

    $gh = Get-Command 'gh' -ErrorAction SilentlyContinue
    if (-not $gh) {
        throw "Cannot download private release asset '$($Package.file)': GitHub CLI ('gh') not found. Install gh and run 'gh auth login', or supply -LocalArchiveDir."
    }

    Write-Host "[download] Fetching $($Package.file) from $($Manifest.repository)@$($Manifest.releaseTag)..."
    $tempZip = "$cachedZip.download.$PID"
    try {
        & $gh.Source release download $Manifest.releaseTag --repo $Manifest.repository --pattern $Package.file --output $tempZip --clobber
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path -LiteralPath $tempZip)) {
            throw "gh release download failed for $($Package.file) (exit code $LASTEXITCODE). Ensure 'gh auth status' has access to $($Manifest.repository)."
        }
        $downloadedHash = Get-FileSha256Lower -Path $tempZip
        if ($downloadedHash -ne $expectedHash) {
            throw "SHA256 mismatch for downloaded $($Package.file) (got $downloadedHash, expected $expectedHash)"
        }
        Move-Item -LiteralPath $tempZip -Destination $cachedZip
    } finally {
        if (Test-Path -LiteralPath $tempZip) {
            Remove-Item -LiteralPath $tempZip
        }
    }
    Write-Host "[download] Verified $($Package.file) ($($expectedHash.Substring(0, 12))...)"
    return $cachedZip
}

function Copy-TreePreserveDestination {
    param(
        [string]$SourceDir,
        [string]$DestDir,
        [string[]]$SkipRelativePaths = @()
    )
    if (-not (Test-Path -LiteralPath $SourceDir)) { return }
    $sourceRoot = [IO.Path]::GetFullPath($SourceDir).TrimEnd('\', '/')
    New-Item -ItemType Directory -Path $DestDir -Force | Out-Null

    foreach ($file in Get-ChildItem -LiteralPath $sourceRoot -Recurse -File) {
        $rel = $file.FullName.Substring($sourceRoot.Length + 1).Replace('\', '/')
        if ($SkipRelativePaths -contains $rel) { continue }
        $target = Join-Path $DestDir $rel
        $targetParent = Split-Path -Parent $target
        if (-not (Test-Path -LiteralPath $targetParent)) {
            New-Item -ItemType Directory -Path $targetParent -Force | Out-Null
        }
        Copy-Item -LiteralPath $file.FullName -Destination $target -Force
    }
}

$manifest = Get-Content -LiteralPath $ManifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
$selectedPackages = @($manifest.packages | Where-Object { $_.profiles -contains $Profile })

Write-Host "=== Bootstrapping kys-reimagined ==="
Write-Host "Profile    : $Profile"
Write-Host "ContentDir : $ContentDir"
Write-Host "CacheDir   : $CacheDir"
Write-Host "Packages   : $(($selectedPackages | ForEach-Object { $_.id }) -join ', ')"

New-Item -ItemType Directory -Path $ContentDir -Force | Out-Null

# 1. Extract verified external runtime packages first (so tracked custom assets in assets/ always take precedence)
Add-Type -AssemblyName System.IO.Compression.FileSystem
$verifiedSummary = @()
foreach ($pkg in $selectedPackages) {
    $zipPath = Ensure-VerifiedExternalPackage -Manifest $manifest -Package $pkg -CacheRoot $CacheDir -LocalDir $LocalArchiveDir -IsOffline $Offline.IsPresent
    $archive = [IO.Compression.ZipFile]::OpenRead($zipPath)
    try {
        foreach ($entry in $archive.Entries) {
            if ([string]::IsNullOrEmpty($entry.Name)) { continue }
            $destPath = Join-Path $ContentDir $entry.FullName
            $destParent = Split-Path -Parent $destPath
            if (-not (Test-Path -LiteralPath $destParent)) {
                New-Item -ItemType Directory -Path $destParent -Force | Out-Null
            }
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destPath, $true)
        }
    } finally {
        $archive.Dispose()
    }
    $verifiedSummary += @{ id = $pkg.id; file = $pkg.file; sha256 = $pkg.sha256 }
}

# 2. Overlay tracked canonical assets (always authoritative over legacy packages)
$assetsRoot = Join-Path $RepoRoot 'assets'
Copy-TreePreserveDestination -SourceDir (Join-Path $assetsRoot 'cc') -DestDir (Join-Path $ContentDir 'cc')
if ($Profile -ne 'headless') {
    Copy-TreePreserveDestination -SourceDir (Join-Path $assetsRoot 'resource') -DestDir (Join-Path $ContentDir 'resource')
}

# 3. Sync canonical YAML configuration + changelog
$destConfigDir = Join-Path $ContentDir 'config'
New-Item -ItemType Directory -Path $destConfigDir -Force | Out-Null
foreach ($yaml in Get-ChildItem -LiteralPath (Join-Path $RepoRoot 'config') -Filter 'chess_*.yaml' -File) {
    Copy-Item -LiteralPath $yaml.FullName -Destination (Join-Path $destConfigDir $yaml.Name) -Force
}
$changelogSrc = Join-Path $RepoRoot 'docs\更新日志.md'
if (Test-Path -LiteralPath $changelogSrc) {
    Copy-Item -LiteralPath $changelogSrc -Destination (Join-Path $destConfigDir 'changelog.md') -Force
}

# 4. Write bootstrap stamp for diagnostics
$stamp = @{
    profile = $Profile
    releaseTag = $manifest.releaseTag
    repository = $manifest.repository
    packages = $verifiedSummary
    timestampUtc = [DateTime]::UtcNow.ToString('o')
}
[IO.File]::WriteAllText(
    (Join-Path $ContentDir '.bootstrap-stamp.json'),
    ($stamp | ConvertTo-Json -Depth 4) + "`n",
    [Text.UTF8Encoding]::new($false)
)

# 5. Optionally sync work/game-dev while preserving local player saves, setting.json, and release.ini
if ($shouldSyncGameDev) {
    $gameDevDir = Join-Path $RepoRoot 'work\game-dev'
    Write-Host "[sync] Updating $gameDevDir (preserving user saves, setting.json, and release.ini)..."
    Copy-TreePreserveDestination -SourceDir $ContentDir -DestDir $gameDevDir -SkipRelativePaths @('.bootstrap-stamp.json', 'config/release.ini', 'save/setting.json')
}

Write-Host "Bootstrap complete ($Profile): $ContentDir"
