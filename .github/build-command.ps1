<#
PowerShell build script for KYS Reimagined
Locates MSBuild using vswhere and invokes it on the solution with sensible defaults.
Usage:
  pwsh -File .\.github\build-command.ps1
  or from PowerShell 7: .\.github\build-command.ps1 -Configuration Release -Platform x64
  defaults to the whole solution; pass -Target kys to build only the game
  pass -Target kys -Profile to enable the MSVC profiler linker option for the game
  pass -Timing for elapsed time and the MSBuild performance summary
  pass -BinaryLog to write build/native.binlog (may include environment variables)
  pass -CMakeDebugGame to run the VS Code F5 build
  pass -PackageSwarm to stage and package the independent Windows x64 Release
#>

[CmdletBinding(DefaultParameterSetName = 'Solution')]
param(
    [Parameter(ParameterSetName = 'Solution')]
    [string]$Solution = (Join-Path (Split-Path -Parent $PSScriptRoot) 'kys.sln'),
    [Parameter(ParameterSetName = 'Solution')]
    [string]$Configuration = 'Debug',
    [Parameter(ParameterSetName = 'Solution')]
    [string]$Platform = 'x64',
    [Parameter(ParameterSetName = 'Solution')]
    [string[]]$Target = @('Build'),
    [Parameter(ParameterSetName = 'Solution')]
    [string]$Verbosity = 'minimal',
    [Parameter(ParameterSetName = 'Solution')]
    [switch]$NoLogo,
    [Parameter(ParameterSetName = 'Solution')]
    [switch]$Profile,
    [Parameter(ParameterSetName = 'Solution')]
    [switch]$Timing,
    [Parameter(ParameterSetName = 'Solution')]
    [switch]$BinaryLog,
    [Parameter(ParameterSetName = 'CMake', Mandatory)]
    [switch]$CMakeDebugGame,
    [Parameter(ParameterSetName = 'Swarm', Mandatory)]
    [switch]$PackageSwarm,
    [Parameter(ParameterSetName = 'Swarm')]
    [ValidatePattern('^[a-zA-Z0-9][a-zA-Z0-9._-]*$')]
    [string]$Version = (Get-Date -Format 'yyyyMMdd-HHmmss')
)

# VS Code can pass both PATH and Path. MSBuild's CL task rejects duplicate
# environment keys. Keep the effective Windows search path as a single entry.
$searchPath = $env:Path
Remove-Item Env:Path
$env:Path = $searchPath

. (Join-Path $PSScriptRoot '..\tools\NativeBuildLock.ps1')
if ($PackageSwarm) {
    $ErrorActionPreference = 'Stop'
    $Configuration = 'Swarm'
    & (Join-Path $PSScriptRoot '../bootstrap.ps1') -Profile swarm
}
if ($CMakeDebugGame) {
    $ErrorActionPreference = 'Stop'
    $gate = Enter-NativeBuildLock
    Push-Location (Split-Path -Parent $PSScriptRoot)
    try {
        # F5 must also work before CMake Tools has selected a preset.
        $preset = 'windows-msvc-x64-debug'
        $stamp = Get-Item "build/$preset/src/CMakeFiles/generate.stamp" -ErrorAction SilentlyContinue
        if (-not $stamp -or (Get-Item CMakePresets.json).LastWriteTimeUtc -gt $stamp.LastWriteTimeUtc) {
            cmake --fresh --preset $preset
            if ($LASTEXITCODE) { exit $LASTEXITCODE }
        }
        cmake --build --preset "$preset-kys"
        exit $LASTEXITCODE
    } finally {
        $gate.Dispose()
        Pop-Location
    }
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'

Write-Host "[build-command.ps1] Solution: $Solution"
Write-Host "[build-command.ps1] Configuration: $Configuration | Platform: $Platform | Target(s): $($Target -join ', ')"

$msbuild = $null
if (Test-Path $vswhere) {
    Write-Host "Locating MSBuild via vswhere..."
    try {
        $instancesJson = & "$vswhere" -products * -requires Microsoft.Component.MSBuild Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -format json
        $instances = $instancesJson | ConvertFrom-Json
        $instance = $instances | Sort-Object { [version]$_.installationVersion } -Descending | Select-Object -First 1
        if ($instance) {
            $candidate = Join-Path $instance.installationPath 'MSBuild\Current\Bin\MSBuild.exe'
            if (Test-Path $candidate) {
                $msbuild = $candidate
            }
        }
    } catch {
        Write-Warning "vswhere invocation failed: $_"
    }
} else {
    Write-Host "vswhere not found at $vswhere"
}

if (-not $msbuild) {
    Write-Host "Falling back to 'msbuild.exe' (must be on PATH)."
    $msbuild = 'msbuild.exe'
}

# Verify msbuild exists or is callable
$msbuildPath = $null
if (Test-Path $msbuild) { $msbuildPath = $msbuild } else {
    $cmd = Get-Command $msbuild -ErrorAction SilentlyContinue
    if ($cmd) { $msbuildPath = $cmd.Source }
}

if (-not $msbuildPath) {
    Write-Error "MSBuild not found. Install Visual Studio with MSBuild or ensure msbuild.exe is on PATH."
    exit 2
}

$gate = Enter-NativeBuildLock
try {
    $msbuildArgs = @(
        $Solution
        "/p:Configuration=$Configuration"
        "/p:Platform=$Platform"
        "/m"
        "/t:$($Target -join ';')"
        "/verbosity:$Verbosity"
    )
    if (-not $NoLogo) { $msbuildArgs += "/nologo" }
    if ($Profile) { $msbuildArgs += "/p:KysProfile=true" }
    if ($Timing) { $msbuildArgs += '/clp:PerformanceSummary' }
    if ($BinaryLog) { $msbuildArgs += "/bl:$([IO.Path]::GetDirectoryName($gate.Name))\native.binlog" }

    Write-Host "Invoking MSBuild: $msbuildPath"
    Write-Host "Arguments: $($msbuildArgs -join ' ')"
    $timer = [Diagnostics.Stopwatch]::StartNew()
    & $msbuildPath @msbuildArgs
    $exitCode = $LASTEXITCODE
    if ($Timing) { Write-Host ('MSBuild elapsed: {0:F2} s' -f $timer.Elapsed.TotalSeconds) }
    if ($PackageSwarm -and !$exitCode) {
        & (Join-Path $PSScriptRoot '../tools/PackageSwarmWindows.ps1') -MSBuild $msbuildPath -Version $Version
    }
} finally {
    $gate.Dispose()
}

Write-Host "Build exited with code $exitCode"
exit $exitCode
