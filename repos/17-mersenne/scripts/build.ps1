param(
    [string]$BuildDir = "build",
    [string]$BuildType = "Release",
    [string]$VcpkgRoot = $env:VCPKG_ROOT
)

$ErrorActionPreference = "Stop"

$RepoRoot = Split-Path -Parent $PSScriptRoot
$ToolchainRel = Join-Path "scripts" (Join-Path "buildsystems" "vcpkg.cmake")

function Resolve-VcpkgRoot {
    param([string]$Hint)

    $candidates = @()
    if (-not [string]::IsNullOrWhiteSpace($Hint)) {
        $candidates += $Hint
    }
    $vcpkgCmd = Get-Command vcpkg -ErrorAction SilentlyContinue
    if ($vcpkgCmd) {
        $candidates += (Split-Path -Parent $vcpkgCmd.Source)
    }
    $candidates += @(
        "C:\vcpkg",
        "C:\tools\vcpkg",
        (Join-Path $env:USERPROFILE "vcpkg")
    )

    foreach ($dir in $candidates) {
        if (-not [string]::IsNullOrWhiteSpace($dir)) {
            $tc = Join-Path $dir $ToolchainRel
            if (Test-Path $tc) {
                return $dir
            }
        }
    }
    return $null
}

$ResolvedVcpkg = Resolve-VcpkgRoot -Hint $VcpkgRoot
if (-not $ResolvedVcpkg) {
    Write-Error (
        "Could not locate vcpkg toolchain ($ToolchainRel). " +
        "Set VCPKG_ROOT, add vcpkg to PATH, or pass -VcpkgRoot <path>."
    )
    exit 1
}

$ToolchainFile = Join-Path $ResolvedVcpkg $ToolchainRel
$FullBuildDir = if ([System.IO.Path]::IsPathRooted($BuildDir)) {
    $BuildDir
} else {
    Join-Path $RepoRoot $BuildDir
}

Write-Host "Using vcpkg toolchain: $ToolchainFile"
cmake -S $RepoRoot -B $FullBuildDir `
    -DCMAKE_BUILD_TYPE=$BuildType `
    -DCMAKE_TOOLCHAIN_FILE="$ToolchainFile"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $FullBuildDir --config $BuildType --parallel
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
