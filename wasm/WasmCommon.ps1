Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot '..\tools\ReleasePackagingCommon.ps1')

if ($PSVersionTable.PSVersion.Major -ge 7)
{
    $PSNativeCommandUseErrorActionPreference = $true
}

function Get-WasmPaths
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$WasmDir,

        [string]$VcpkgRoot = $env:VCPKG_ROOT,
        [string]$EmsdkRoot = $env:EMSDK,
        [string]$VcpkgWasm
    )

    if ([string]::IsNullOrWhiteSpace($VcpkgRoot))
    {
        $VcpkgRoot = 'D:\projects\vcpkg'
    }

    if ([string]::IsNullOrWhiteSpace($EmsdkRoot))
    {
        $EmsdkRoot = 'D:\projects\emsdk'
    }

    $projectDir = Split-Path -Parent $WasmDir
    $buildDir = Join-Path $WasmDir 'build'
    $vcpkgManifestRoot = $WasmDir
    $vcpkgInstallRoot = Join-Path $WasmDir 'vcpkg_installed'

    if ([string]::IsNullOrWhiteSpace($VcpkgWasm))
    {
        $VcpkgWasm = Join-Path $vcpkgInstallRoot 'wasm32-emscripten'
    }

    [pscustomobject]@{
        WasmDir = $WasmDir
        ProjectDir = $projectDir
        BuildDir = $buildDir
        VcpkgRoot = $VcpkgRoot
        EmsdkRoot = $EmsdkRoot
        VcpkgManifestRoot = $vcpkgManifestRoot
        VcpkgInstallRoot = $vcpkgInstallRoot
        VcpkgWasm = $VcpkgWasm
        CMakeDir = Join-Path $VcpkgRoot 'downloads\tools\cmake-3.31.10-windows\cmake-3.31.10-windows-x86_64\bin'
        NinjaDir = Join-Path $VcpkgRoot 'downloads\tools\ninja-1.13.2-windows'
        EmsdkEnv = Join-Path $EmsdkRoot 'emsdk_env.ps1'
    }
}

function Install-WasmDependencies
{
    param(
        [Parameter(Mandatory = $true)]
        [pscustomobject]$Paths
    )

    $vcpkgExe = Join-Path $Paths.VcpkgRoot 'vcpkg.exe'
    Ensure-PathExists -Path $vcpkgExe -Message "vcpkg.exe not found at $vcpkgExe"

    $manifestFile = Join-Path $Paths.VcpkgManifestRoot 'vcpkg.json'
    Ensure-PathExists -Path $manifestFile -Message "WASM vcpkg manifest not found at $manifestFile"

    $overlayTriplets = Join-Path $Paths.WasmDir 'triplets'

    Write-Host '=== Installing WASM dependencies ==='
    New-Item -ItemType Directory -Force -Path $Paths.VcpkgInstallRoot | Out-Null

    $arguments = @(
        'install',
        '--x-wait-for-lock',
        "--x-manifest-root=$($Paths.VcpkgManifestRoot)",
        "--x-install-root=$($Paths.VcpkgInstallRoot)",
        '--triplet=wasm32-emscripten',
        "--overlay-triplets=$overlayTriplets"
    )

    Invoke-NativeCommand -FilePath $vcpkgExe -ArgumentList $arguments
}

function Add-PathEntry
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$PathEntry
    )

    if (-not (Test-Path $PathEntry))
    {
        return
    }

    $separator = [IO.Path]::PathSeparator
    $entries = @($env:PATH -split [regex]::Escape($separator))
    if ($entries -notcontains $PathEntry)
    {
        $env:PATH = "$PathEntry$separator$env:PATH"
    }
}

function Set-EmscriptenEnvironment
{
    param(
        [Parameter(Mandatory = $true)]
        [pscustomobject]$Paths
    )

    if (-not (Test-Path $Paths.EmsdkEnv))
    {
        throw "emsdk_env.ps1 not found at $($Paths.EmsdkEnv)"
    }

    & $Paths.EmsdkEnv | Out-Null

    $env:EMSDK = $Paths.EmsdkRoot
    $env:EMSCRIPTEN_ROOT = Join-Path $Paths.EmsdkRoot 'upstream\emscripten'
    $env:EM_CONFIG = Join-Path $Paths.EmsdkRoot '.emscripten'

    Add-PathEntry -PathEntry $Paths.CMakeDir
    Add-PathEntry -PathEntry $Paths.NinjaDir
}

function Build-WasmPromoPage
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir,

        [Parameter(Mandatory = $true)]
        [string]$GameDir,

        [Parameter(Mandatory = $true)]
        [string]$OutputPath
    )

    Write-Host '=== Building promo page ==='
    $cli = Join-Path $ProjectDir 'x64\Release\kys_chess_cli.exe'
    if (-not (Test-Path -LiteralPath $cli)) { $cli = Join-Path $ProjectDir 'x64\Debug\kys_chess_cli.exe' }
    Ensure-PathExists -Path $cli -Message 'Build kys_chess_cli in this checkout before building the WASM guide.'
    Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList @(
        (Join-Path $ProjectDir 'tools\promo\build_page.py'),
        '--cli', $cli,
        '--game-dir',
        $GameDir,
        '--config-dir',
        (Join-Path $ProjectDir 'config'),
        '--output',
        $OutputPath,
        '--play-url',
        (Get-WasmMainHtmlFileName)
    )
}

function Invoke-WasmConfigureBuild
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$WasmDir,

        [Parameter(Mandatory = $true)]
        [string]$BuildDir,

        [Parameter(Mandatory = $true)]
        [string]$DepsDir,

        [switch]$Development,
        [switch]$Swarm
    )

    $deps = (Resolve-Path -LiteralPath $DepsDir).Path
    New-Item -ItemType Directory -Force -Path $BuildDir | Out-Null

    Push-Location $BuildDir
    try
    {
        $buildType = if ($Development) { 'Development' } else { 'Release' }
        $app = if ($Swarm) { 'swarm' } else { 'kyschess' }
        $signature = "$buildType|$deps|$env:EMSCRIPTEN_ROOT|$app"
        $stamp = Join-Path $BuildDir 'configure.inputs'
        # Ninja tracks changes to the CMake source files itself.
        if (!(Test-Path 'build.ninja') -or !(Test-Path $stamp) -or
            [IO.File]::ReadAllText($stamp) -ne $signature) {
            Invoke-NativeCommand -FilePath 'emcmake' -ArgumentList @(
                'cmake', '--fresh', $WasmDir, "-DCMAKE_BUILD_TYPE=$buildType",
                "-DWASM_DEPS_DIR=$deps", "-DCMAKE_PREFIX_PATH=$deps", "-DKYS_SWARM_APP=$([bool]$Swarm)", '-G', 'Ninja'
            )
            [IO.File]::WriteAllText($stamp, $signature)
        }
        # Wrap Clang inside emcc so ccache sees the actual compiler and its flags.
        $cacheEnv = @{}
        try {
            if ($Development -and !$env:EM_COMPILER_WRAPPER -and (Get-Command ccache -ErrorAction SilentlyContinue)) {
                $settings = @{
                    EM_COMPILER_WRAPPER = 'ccache'
                    CCACHE_BASEDIR = (Split-Path -Parent $WasmDir)
                    CCACHE_NAMESPACE = 'kys-wasm-dev'
                    CCACHE_STATSLOG = (Join-Path $BuildDir 'ccache.stats')
                }
                foreach ($name in $settings.Keys) {
                    $cacheEnv[$name] = [Environment]::GetEnvironmentVariable($name)
                    [Environment]::SetEnvironmentVariable($name, $settings[$name])
                }
            }
            Invoke-NativeCommand -FilePath 'emmake' -ArgumentList @('ninja')
        } finally {
            foreach ($name in $cacheEnv.Keys) {
                [Environment]::SetEnvironmentVariable($name, $cacheEnv[$name])
            }
        }
        $binary = Get-Item -LiteralPath (Join-Path $BuildDir "$app.wasm")
        $compressor = Get-Item -LiteralPath (Join-Path $WasmDir 'compress_wasm.py')
        $gzip = Get-Item -LiteralPath "$($binary.FullName).gz" -ErrorAction SilentlyContinue
        if (!$gzip -or $gzip.LastWriteTimeUtc -lt $binary.LastWriteTimeUtc -or
            $gzip.LastWriteTimeUtc -lt $compressor.LastWriteTimeUtc) {
            $level = if ($Development) { 1 } else { 9 }
            Invoke-ProjectPython -ProjectDir (Split-Path -Parent $WasmDir) -ArgumentList @(
                $compressor.FullName, $binary.FullName, '--level', $level
            )
        }
    }
    finally
    {
        Pop-Location
    }
}

function New-WasmLauncher($Paths, $SiteDir, [switch]$Hosted)
{
    Invoke-ProjectPython -ProjectDir $Paths.ProjectDir -ArgumentList @(
        (Join-Path $Paths.WasmDir 'offline.py'), $SiteDir
        if ($Hosted) { '--hosted' }
    )
}

function New-WasmAssetPack($ZipPath, $Version)
{
    $name = if ($Version) { "KYSChess-$Version-assets.zip" } else { 'KYSChess-assets.zip' }
    $archive = (Resolve-Path -LiteralPath $ZipPath).Path
    Invoke-ProjectPython -ProjectDir (Split-Path -Parent $PSScriptRoot) -ArgumentList @(
        (Join-Path $PSScriptRoot 'offline.py'), $archive, (Join-Path (Split-Path -Parent $archive) $name)
    )
}

function Get-WasmMainHtmlFileName
{
    'kyschess.html'
}

function Get-WasmManifestFileName
{
    'kys_manifest.js'
}

function Initialize-WasmGameAssets
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectDir,

        [Parameter(Mandatory = $true)]
        [string]$WasmDir,

        [Parameter(Mandatory = $true)]
        [string]$SourceGameDir,

        [Parameter(Mandatory = $true)]
        [string]$DestinationGameDir,

        [Parameter(Mandatory = $true)]
        [string]$ManifestPath,

        [string]$Version
    )

    # Older builds linked this directory to the source assets. Delete only the link.
    $destination = Get-Item -LiteralPath $DestinationGameDir -ErrorAction SilentlyContinue
    if ($null -ne $destination -and ($destination.Attributes -band [IO.FileAttributes]::ReparsePoint))
    {
        [IO.Directory]::Delete($destination.FullName)
    }

    Copy-ReleaseGameAssets -SourceGameDir $SourceGameDir -DestinationGameDir $DestinationGameDir -Version $Version
    Compress-ReleaseGameAssets -StagedGameDir $DestinationGameDir -Target Wasm

    foreach ($requiredAsset in Get-WasmRequiredGameAssetNames)
    {
        $requiredPath = Join-Path $DestinationGameDir $requiredAsset
        Ensure-PathExists -Path $requiredPath -Message "Required WASM game asset missing: $requiredPath"
    }

    $musicDir = (Resolve-Path -LiteralPath (Join-Path $DestinationGameDir 'music')).Path
    Push-Location $ProjectDir
    try {
        Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList @('-m', 'wasm.music_banks', $musicDir)
    } finally {
        Pop-Location
    }
    foreach ($assetName in Get-WasmExcludedGameAssetNames)
    {
        # Fresh bootstrap already omits the retired battle files.
        $assetPath = Join-Path $DestinationGameDir $assetName
        if (Test-Path -LiteralPath $assetPath -PathType Leaf) {
            Remove-Item -LiteralPath $assetPath
        }
    }

    Write-Host '=== Generating manifest ==='
    Invoke-ProjectPython -ProjectDir $ProjectDir -ArgumentList @(
        (Join-Path $WasmDir 'gen_manifest.py'),
        $DestinationGameDir,
        $ManifestPath
    )
}

function Get-WasmBuildArtifactNames
{
    @(
        (Get-WasmMainHtmlFileName)
        'kyschess.js'
        'music-worker.js'
        'sprite-worker.js'
        (Get-WasmManifestFileName)
        'kyschess.wasm'
    )
}

function Get-WasmSiteAssetNames
{
    @(
        'offline.js'
        'saves.js'
        'wasm-loader.js'
        'music-loader.js'
        'sprite-loader.js'
        'favicon.png'
        'apple-touch-icon.png'
        'icon-192.png'
        'icon-512.png'
        'site.webmanifest'
    )
}

function Get-WasmRequiredGameAssetNames
{
    Get-ReleaseTextureFolders | ForEach-Object { "$_.zip" }
    @(
        'resource/chess-walk.zip'
        'resource/kit-palace-estate.zip'
        'resource/kit-shared-nature.zip'
        'resource/kit-mountain-sect.zip'
        'resource/kit-snow-mountain.zip'
        'resource/kit-mountain-cave.zip'
        'resource/kit-riverside.zip'
        'resource/kit-chess-hubs.zip'
    )
}

function Get-WasmDeploymentArtifactNames
{
    'index.html'
    'kys-sw.js'
    'kys-version.json'
    'LICENSES.txt'
    Get-WasmBuildArtifactNames | ForEach-Object {
        if ($_ -eq 'kyschess.wasm') { "$_.gz" } else { $_ }
    }
    Get-WasmSiteAssetNames
    'kys/game/music/banks/16.bin'
    'kys/game/font/wasm/chinese.ttf'
    'kys/game/font/wasm/chinese.ttf.gz'
    'kys/game/font/wasm/english.ttf'
    'kys/game/font/wasm/english.ttf.gz'
    'kys/game/config/chess_roles.bin'
    'kys/game/config/chess_magics.yaml'
    'kys/game/config/chess_items.yaml'
    'kys/game/config/chess_submaps.yaml'
    'kys/game/config/chess_maps.bin'
    Get-WasmRequiredGameAssetNames | ForEach-Object { "kys/game/$_" }
}

function Get-WasmRequiredManifestGameAssetNames
{
    Get-WasmDeploymentArtifactNames | Where-Object {
        $_.StartsWith('kys/game/', [System.StringComparison]::Ordinal) -and -not $_.EndsWith('.gz', [System.StringComparison]::Ordinal)
    } | ForEach-Object {
        $_.Substring('kys/game/'.Length)
    }
}

function Get-WasmExcludedGameAssetNames
{
    Get-ReleaseTextureFolders
    Get-SwarmOnlyAssets
    'config/chess_battle_maps.yaml'
    'config/chess_battlefields.yaml'
    'config/chess_roles.yaml'
    'resource/war.sta'
    'resource/warfld.idx'
    'resource/warfld.grp'
    'music/mid.sf2'
    'music/mid.sf3'
    'music/mid.sf3.gz'
    'font/chinese.ttf'
    'font/english.ttf'
}

function Get-WasmBuildArtifactPaths
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$BuildDir
    )

    foreach ($artifactName in Get-WasmBuildArtifactNames)
    {
        Join-Path $BuildDir $artifactName
    }
}

function Get-WasmDeploymentArtifactPaths
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$DistDir
    )

    foreach ($artifactName in Get-WasmDeploymentArtifactNames)
    {
        Join-Path $DistDir $artifactName
    }
}

function Test-WasmManifestIncludedGameAsset
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$RelativePath
    )

    $normalized = $RelativePath.Replace('\', '/')
    if ($normalized.EndsWith('.gz', [System.StringComparison]::Ordinal) -or
        $normalized.EndsWith('.br', [System.StringComparison]::Ordinal))
    {
        return $false
    }
    $excludedAssets = [System.Collections.Generic.HashSet[string]]::new(
        [string[]](Get-WasmExcludedGameAssetNames),
        [System.StringComparer]::Ordinal
    )
    return -not $excludedAssets.Contains($normalized)
}

function Get-WasmAssetHash([System.IO.Stream]$Stream)
{
    try {
        [Convert]::ToBase64String([System.Security.Cryptography.SHA256]::HashData($Stream))
    } finally {
        $Stream.Dispose()
    }
}

function Assert-WasmManifestContent
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$Content,

        [Parameter(Mandatory = $true)]
        [string]$Source,

        [System.Collections.Generic.IDictionary[string, long]]$ExpectedGameFileSizes,
        [System.Collections.Generic.IDictionary[string, string]]$ExpectedGameFileHashes
    )

    $pattern = '\A(?:[ \t]*//[^\r\n]*\r?\n)*var KYS_MANIFEST = \{\r?\n  dirs: (\[[^\r\n]*\]),\r?\n  files: (\[[^\r\n]*\]),\r?\n  sizes: (\[[^\r\n]*\]),\r?\n  hashes: (\[[^\r\n]*\])\r?\n\};\r?\n?\z'
    $match = [regex]::Match($Content, $pattern)
    if (-not $match.Success)
    {
        throw "WASM asset manifest does not match the generated KYS_MANIFEST format: $Source"
    }

    $manifestJson = '{"dirs":' + $match.Groups[1].Value + ',"files":' + $match.Groups[2].Value + ',"sizes":' + $match.Groups[3].Value + ',"hashes":' + $match.Groups[4].Value + '}'
    $manifest = ConvertFrom-Json -InputObject $manifestJson
    if ($manifest.dirs -isnot [System.Array] -or $manifest.files -isnot [System.Array] -or $manifest.sizes -isnot [System.Array])
    {
        throw "WASM asset manifest dirs, files, and sizes must be arrays: $Source"
    }
    if ($manifest.hashes -isnot [System.Array] -or $manifest.hashes.Count -ne $manifest.files.Count)
    {
        throw "WASM asset manifest requires one SHA-256 hash per file: $Source"
    }
    if ($manifest.sizes.Count -ne $manifest.files.Count)
    {
        throw "WASM asset manifest sizes count ($($manifest.sizes.Count)) does not match files count ($($manifest.files.Count)): $Source"
    }

    $canonicalDirPattern = '\A/game(?:/[^/\0\\]+)*\z'
    $canonicalFilePattern = '\A/game(?:/[^/\0\\]+)+\z'
    $hasDotSegment = {
        param([string]$PathValue)
        foreach ($segment in ($PathValue -split '/'))
        {
            if ($segment -eq '.' -or $segment -eq '..')
            {
                return $true
            }
        }
        return $false
    }

    $createdDirs = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::Ordinal)
    for ($i = 0; $i -lt $manifest.dirs.Count; $i++)
    {
        $entry = $manifest.dirs[$i]
        if ($entry -isnot [string] -or $entry -cnotmatch $canonicalDirPattern -or (& $hasDotSegment $entry))
        {
            throw "WASM asset manifest dirs contains a noncanonical entry at index ${i}: $Source"
        }
        $slashIndex = $entry.LastIndexOf('/')
        if ($slashIndex -le 0 -or $createdDirs.Contains($entry.Substring(0, $slashIndex)))
        {
            [void]$createdDirs.Add($entry)
        }
    }

    $fileSizes = [System.Collections.Generic.Dictionary[string, long]]::new([System.StringComparer]::Ordinal)
    for ($i = 0; $i -lt $manifest.files.Count; $i++)
    {
        $fileEntry = $manifest.files[$i]
        $sizeEntry = $manifest.sizes[$i]
        if ($fileEntry -isnot [string] -or $fileEntry -cnotmatch $canonicalFilePattern -or (& $hasDotSegment $fileEntry))
        {
            throw "WASM asset manifest files contains a noncanonical entry at index ${i}: $Source"
        }
        if (($sizeEntry -isnot [int] -and $sizeEntry -isnot [long]) -or $sizeEntry -lt 0)
        {
            throw "WASM asset manifest sizes contains an invalid size at index ${i}: $Source"
        }
        if ($fileSizes.ContainsKey($fileEntry))
        {
            throw "WASM asset manifest files contains duplicate entry '$fileEntry': $Source"
        }
        $fileSizes[$fileEntry] = [long]$sizeEntry
        if ($manifest.hashes[$i] -isnot [string] -or -not $ExpectedGameFileHashes.ContainsKey($fileEntry) -or
            $manifest.hashes[$i] -cne $ExpectedGameFileHashes[$fileEntry])
        {
            throw "WASM asset manifest hash mismatch for '$fileEntry': $Source"
        }
    }

    $validateEntry = {
        param([string]$ManifestEntry, [bool]$RequirePositiveSize, [Nullable[long]]$ExpectedSize)
        if (-not $fileSizes.ContainsKey($ManifestEntry))
        {
            throw "WASM asset manifest files array is missing required asset '$ManifestEntry': $Source"
        }
        if ($RequirePositiveSize -and $fileSizes[$ManifestEntry] -le 0)
        {
            throw "WASM asset manifest declares zero size for required asset '$ManifestEntry': $Source"
        }
        if ($null -ne $ExpectedSize -and $fileSizes[$ManifestEntry] -ne $ExpectedSize)
        {
            throw "WASM asset manifest size mismatch for '$ManifestEntry' (manifest=$($fileSizes[$ManifestEntry]), packaged=$ExpectedSize): $Source"
        }
        if ($createdDirs.Contains($ManifestEntry))
        {
            throw "WASM asset manifest dirs collides with file path '$ManifestEntry': $Source"
        }
        $parentDir = $ManifestEntry.Substring(0, $ManifestEntry.LastIndexOf('/'))
        if (-not $createdDirs.Contains($parentDir))
        {
            throw "WASM asset manifest dirs cannot create parent directory '$parentDir' in order for '$ManifestEntry': $Source"
        }
    }

    foreach ($requiredAsset in Get-WasmRequiredManifestGameAssetNames)
    {
        & $validateEntry "/game/$requiredAsset" $true $null
    }

    foreach ($path in $fileSizes.Keys)
    {
        if ($path -cmatch '^/game/music/([0-9]+)\.mid$')
        {
            & $validateEntry "/game/music/banks/$($Matches[1]).bin" $true $null
        }
        if ($path.StartsWith('/game/music/banks/') -and $fileSizes[$path] -le 0)
        {
            throw "Empty music asset '$path': $Source"
        }
    }

    if ($null -ne $ExpectedGameFileSizes)
    {
        foreach ($pair in $ExpectedGameFileSizes.GetEnumerator())
        {
            & $validateEntry $pair.Key $false $pair.Value
        }
        if ($fileSizes.Count -ne $ExpectedGameFileSizes.Count)
        {
            throw "WASM asset manifest files count ($($fileSizes.Count)) does not match packaged game asset count ($($ExpectedGameFileSizes.Count)): $Source"
        }
    }
}

function Assert-WasmPromoPageContent
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$Content,

        [Parameter(Mandatory = $true)]
        [string]$Source
    )

    $mainHtmlFileName = Get-WasmMainHtmlFileName
    if ($Content.IndexOf($mainHtmlFileName, [System.StringComparison]::Ordinal) -lt 0 -or
        $Content.IndexOf('http-equiv="refresh"', [System.StringComparison]::OrdinalIgnoreCase) -ge 0)
    {
        throw "WASM promo page is invalid: $Source"
    }
}

function Assert-WasmDeploymentDirectory
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$DistDir
    )

    Ensure-PathExists -Path (Join-Path $DistDir 'kys\game') -Message "Game assets not found in $DistDir. Run package.ps1 first."

    foreach ($artifactPath in Get-WasmDeploymentArtifactPaths -DistDir $DistDir)
    {
        Ensure-PathExists -Path $artifactPath -Message "WASM deployment artifact missing: $artifactPath"
        $item = Get-Item -LiteralPath $artifactPath
        if ($item.PSIsContainer -or $item.Length -eq 0)
        {
            throw "WASM deployment artifact must be a nonempty file: $artifactPath"
        }
    }

    foreach ($assetName in Get-WasmExcludedGameAssetNames)
    {
        if (Test-Path -LiteralPath (Join-Path $DistDir "kys/game/$assetName"))
        {
            throw "WASM deployment contains native-only asset: $assetName"
        }
    }

    if (Test-Path (Join-Path $DistDir 'kyschess.wasm'))
    {
        throw 'WASM deployment must contain only the gzip executable, not kyschess.wasm.'
    }
    if ((Get-Item (Join-Path $DistDir 'kyschess.wasm.gz')).Length -gt 25MB)
    {
        throw 'Compressed WASM exceeds the Cloudflare Pages 25 MiB asset limit.'
    }

    $indexPath = Join-Path $DistDir 'index.html'
    Assert-WasmPromoPageContent -Content (Get-Content -Raw $indexPath) -Source $indexPath

    $gameDir = (Get-Item -LiteralPath (Join-Path $DistDir 'kys\game')).FullName
    $expectedGameFileSizes = [System.Collections.Generic.Dictionary[string, long]]::new([System.StringComparer]::Ordinal)
    $expectedGameFileHashes = [System.Collections.Generic.Dictionary[string, string]]::new([System.StringComparer]::Ordinal)
    foreach ($filePath in [System.IO.Directory]::EnumerateFiles($gameDir, '*', [System.IO.SearchOption]::AllDirectories))
    {
        $relPath = $filePath.Substring($gameDir.Length + 1).Replace('\', '/')
        if (Test-WasmManifestIncludedGameAsset -RelativePath $relPath)
        {
            $expectedGameFileSizes["/game/$relPath"] = [long]([System.IO.FileInfo]::new($filePath)).Length
            $expectedGameFileHashes["/game/$relPath"] = Get-WasmAssetHash ([IO.File]::OpenRead($filePath))
        }
    }

    $manifestPath = Join-Path $DistDir (Get-WasmManifestFileName)
    Assert-WasmManifestContent -Content (Get-Content -Raw $manifestPath) -Source $manifestPath -ExpectedGameFileSizes $expectedGameFileSizes -ExpectedGameFileHashes $expectedGameFileHashes
}

function Assert-WasmDeploymentArchive
{
    param(
        [Parameter(Mandatory = $true)]
        [string]$PackagePath,
        [string]$ExpectedVersion
    )

    Ensure-PathExists -Path $PackagePath -Message "WASM package not found: $PackagePath"

    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [System.IO.Compression.ZipFile]::OpenRead($PackagePath)
    try
    {
        foreach ($artifactName in Get-WasmDeploymentArtifactNames)
        {
            $entry = $archive.GetEntry($artifactName)
            if ($null -eq $entry -or $entry.Length -eq 0)
            {
                throw "WASM package is missing deployment artifact: $artifactName"
            }
        }

        if ($archive.GetEntry('kyschess.wasm.gz').Length -gt 25MB)
        {
            throw 'Compressed WASM exceeds the Cloudflare Pages 25 MiB asset limit.'
        }

        $indexEntry = $archive.GetEntry('index.html')
        $reader = [System.IO.StreamReader]::new($indexEntry.Open())
        try
        {
            Assert-WasmPromoPageContent -Content $reader.ReadToEnd() -Source "$PackagePath/index.html"
        }
        finally
        {
            $reader.Dispose()
        }

        $seenArchiveFiles = [System.Collections.Generic.HashSet[string]]::new([System.StringComparer]::OrdinalIgnoreCase)
        $seenArchiveDirs = [System.Collections.Generic.Dictionary[string, string]]::new([System.StringComparer]::OrdinalIgnoreCase)
        $reservedDeviceNames = [System.Collections.Generic.HashSet[string]]::new(
            [string[]]@(
                'CON', 'PRN', 'AUX', 'NUL', 'CONIN$', 'CONOUT$', 'CLOCK$',
                'COM0', 'COM1', 'COM2', 'COM3', 'COM4', 'COM5', 'COM6', 'COM7', 'COM8', 'COM9',
                "COM$([char]0x00B9)", "COM$([char]0x00B2)", "COM$([char]0x00B3)",
                'LPT0', 'LPT1', 'LPT2', 'LPT3', 'LPT4', 'LPT5', 'LPT6', 'LPT7', 'LPT8', 'LPT9',
                "LPT$([char]0x00B9)", "LPT$([char]0x00B2)", "LPT$([char]0x00B3)"
            ),
            [System.StringComparer]::OrdinalIgnoreCase
        )
        $assertValidArchiveSegment = {
            param([string]$Segment, [string]$RawName)
            $stem = ($Segment -split '\.', 2)[0].TrimEnd(' ')
            if ([string]::IsNullOrEmpty($Segment) -or
                $Segment -eq '.' -or
                $Segment -eq '..' -or
                $Segment.Trim() -cne $Segment -or
                $Segment.EndsWith('.', [System.StringComparison]::Ordinal) -or
                $Segment -match '[<>:"|?*\x00-\x1F]' -or
                $reservedDeviceNames.Contains($stem))
            {
                throw "WASM package contains noncanonical archive entry: $RawName"
            }
        }
        $registerArchiveDir = {
            param([string]$DirPath, [string]$RawName)
            $segments = $DirPath -split '/'
            $prefix = ''
            foreach ($segment in $segments)
            {
                & $assertValidArchiveSegment $segment $RawName
                $prefix = if ($prefix) { "$prefix/$segment" } else { $segment }
                if ($seenArchiveFiles.Contains($prefix))
                {
                    throw "WASM package has file/directory path collision at: $prefix"
                }
                if ($seenArchiveDirs.ContainsKey($prefix))
                {
                    if (-not [string]::Equals($seenArchiveDirs[$prefix], $prefix, [System.StringComparison]::Ordinal))
                    {
                        throw "WASM package has case-colliding directory path: $prefix vs $($seenArchiveDirs[$prefix])"
                    }
                }
                else
                {
                    $seenArchiveDirs[$prefix] = $prefix
                }
            }
        }
        $expectedGameFileSizes = [System.Collections.Generic.Dictionary[string, long]]::new([System.StringComparer]::Ordinal)
        $expectedGameFileHashes = [System.Collections.Generic.Dictionary[string, string]]::new([System.StringComparer]::Ordinal)
        $hasGameAsset = $false
        foreach ($entry in $archive.Entries)
        {
            $entryPath = $entry.FullName.Replace('\', '/')
            if ($entryPath.EndsWith('/', [System.StringComparison]::Ordinal))
            {
                $dirPath = $entryPath.Substring(0, $entryPath.Length - 1)
                if ([string]::IsNullOrEmpty($dirPath))
                {
                    throw "WASM package contains noncanonical archive entry: $($entry.FullName)"
                }
                & $registerArchiveDir $dirPath $entry.FullName
                continue
            }
            $segments = $entryPath -split '/'
            foreach ($segment in $segments)
            {
                & $assertValidArchiveSegment $segment $entry.FullName
            }
            if ($segments.Count -gt 1)
            {
                & $registerArchiveDir ($entryPath.Substring(0, $entryPath.LastIndexOf('/'))) $entry.FullName
            }
            if ($seenArchiveDirs.ContainsKey($entryPath))
            {
                throw "WASM package has file/directory path collision at: $entryPath"
            }
            if (-not $seenArchiveFiles.Add($entryPath))
            {
                throw "WASM package contains duplicate archive entry: $entryPath"
            }
            if ($entryPath.StartsWith('kys/game/', [System.StringComparison]::Ordinal))
            {
                if ($entry.Length -gt 0)
                {
                    $hasGameAsset = $true
                }
                $relPath = $entryPath.Substring('kys/game/'.Length)
                if (Test-WasmManifestIncludedGameAsset -RelativePath $relPath)
                {
                    $expectedGameFileSizes["/game/$relPath"] = [long]$entry.Length
                    $expectedGameFileHashes["/game/$relPath"] = Get-WasmAssetHash ($entry.Open())
                }
            }
        }

        foreach ($assetName in Get-WasmExcludedGameAssetNames)
        {
            $excludedPath = "kys/game/$assetName"
            if ($seenArchiveFiles.Contains($excludedPath) -or $seenArchiveDirs.ContainsKey($excludedPath))
            {
                throw "WASM package contains native-only asset: $assetName"
            }
        }

        if ($seenArchiveFiles.Contains('kyschess.wasm') -or $seenArchiveDirs.ContainsKey('kyschess.wasm'))
        {
            throw 'WASM package must contain only the gzip executable, not kyschess.wasm.'
        }

        if (-not $hasGameAsset)
        {
            throw 'WASM package does not contain game assets under kys/game/.'
        }

        $manifestFileName = Get-WasmManifestFileName
        $manifestEntry = $archive.GetEntry($manifestFileName)
        $manifestReader = [System.IO.StreamReader]::new($manifestEntry.Open())
        try
        {
            Assert-WasmManifestContent -Content $manifestReader.ReadToEnd() -Source "$PackagePath/$manifestFileName" -ExpectedGameFileSizes $expectedGameFileSizes -ExpectedGameFileHashes $expectedGameFileHashes
        }
        finally
        {
            $manifestReader.Dispose()
        }

        if ($ExpectedVersion)
        {
            $versionEntry = $archive.GetEntry('kys/game/config/release.ini')
            if ($null -eq $versionEntry)
            {
                throw "WASM package is missing release.ini for version ${ExpectedVersion}: $PackagePath"
            }
            $versionReader = [System.IO.StreamReader]::new($versionEntry.Open())
            try
            {
                $packagedConfig = $versionReader.ReadToEnd().Replace("`r`n", "`n").TrimEnd()
                $expectedConfig = (Get-ReleaseVersionConfigContent -Version $ExpectedVersion).Replace("`r`n", "`n").TrimEnd()
                if ($packagedConfig -cne $expectedConfig)
                {
                    throw "WASM package release.ini does not match version ${ExpectedVersion}: $PackagePath"
                }
            }
            finally
            {
                $versionReader.Dispose()
            }
        }
    }
    finally
    {
        $archive.Dispose()
    }
}
