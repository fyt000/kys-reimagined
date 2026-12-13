<#
PowerShell build script for KYS Reimagined
Locates MSBuild using vswhere and invokes it on the solution with sensible defaults.
Usage:
  powershell -ExecutionPolicy Bypass -File .\.github\build-command.ps1
  or from PowerShell: .\.github\build-command.ps1 -Configuration Release -Platform x64
  defaults to building kys, kys_tests, and kys_chess_cli; pass -Target kys to build only one target
  pass -Target kys -Profile to enable the MSVC profiler linker option for the game
  pass -CMakeDebugGame to run the VS Code F5 build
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
    [string[]]$Target = @('kys', 'kys_tests', 'kys_chess_cli'),
    [Parameter(ParameterSetName = 'Solution')]
    [string]$Verbosity = 'minimal',
    [Parameter(ParameterSetName = 'Solution')]
    [switch]$NoLogo,
    [Parameter(ParameterSetName = 'Solution')]
    [switch]$Profile,
    [Parameter(ParameterSetName = 'CMake', Mandatory)]
    [switch]$CMakeDebugGame
)

# VS Code can pass both PATH and Path. MSBuild's CL task rejects duplicate
# environment keys. Keep the effective Windows search path as a single entry.
$searchPath = $env:Path
Remove-Item Env:Path
$env:Path = $searchPath

if ($CMakeDebugGame) {
    $ErrorActionPreference = 'Stop'
    Push-Location (Split-Path -Parent $PSScriptRoot)
    try {
        # F5 must also work before CMake Tools has selected a preset.
        $preset = 'windows-msvc-x64-debug'
        $stamp = Get-Item "build/$preset/src/CMakeFiles/generate.stamp" -ErrorAction SilentlyContinue
        if (-not $stamp -or (Get-Item CMakePresets.json).LastWriteTimeUtc -gt $stamp.LastWriteTimeUtc) {
            cmake --preset $preset
            if ($LASTEXITCODE) { exit $LASTEXITCODE }
        }
        cmake --build --preset "$preset-kys"
        exit $LASTEXITCODE
    } finally {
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

$exitCode = 0
foreach ($targetName in $Target) {
    $msbuildArgs = @(
        "$Solution",
        "/p:Configuration=$Configuration",
        "/p:Platform=$Platform",
        "/m",
        "/t:$targetName",
        "/verbosity:$Verbosity"
    )
    if (-not $NoLogo) { $msbuildArgs += "/nologo" }
    if ($Profile) { $msbuildArgs += "/p:KysProfile=true" }

    Write-Host "Invoking MSBuild: $msbuildPath"
    Write-Host "Arguments: $($msbuildArgs -join ' ')"

    # Invoke MSBuild directly so callers track a single process and receive the
    # actual completion/exit code even for long-running builds.
    & $msbuildPath @msbuildArgs
    $targetExitCode = $LASTEXITCODE
    Write-Host "MSBuild target '$targetName' exited with code $targetExitCode"

    if ($targetExitCode -ne 0 -and $exitCode -eq 0) {
        $exitCode = $targetExitCode
    }
}

if ($exitCode -eq 0 -and $Target -contains 'kys_tests') {
    $repositoryRoot = Split-Path -Parent $PSScriptRoot
    $python = Join-Path $repositoryRoot '.venv\Scripts\python.exe'
    if (-not (Test-Path -LiteralPath $python -PathType Leaf)) {
        $python = (Get-Command python -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source
    }
    if (-not $python) {
        Write-Error "Python not found. Install Python and dependencies from requirements-test.txt."
        $exitCode = 3
    } else {
        Push-Location $repositoryRoot
        try {
            foreach ($pattern in 'test_chess_effect_schemas.py', 'test_biome_kit*.py') {
                Write-Host "Running Python tests matching $pattern..."
                & $python -m unittest discover -s tests -p $pattern -v
                if ($LASTEXITCODE -ne 0) {
                    $exitCode = $LASTEXITCODE
                    Write-Error "Tests matching $pattern failed with code $exitCode. Install dependencies with: python -m pip install -r requirements-test.txt"
                    break
                }
            }
        } finally {
            Pop-Location
        }
    }
}

Write-Host "Build verification exited with code $exitCode"
exit $exitCode
