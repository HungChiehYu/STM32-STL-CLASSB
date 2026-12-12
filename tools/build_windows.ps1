<#
.SYNOPSIS
  Windows environment check + optional CubeIDE headless build + merge.
.DESCRIPTION
  Does not hard-code any user machine path. CubeIDE location comes
  from -CubeIdePath or env CUBEIDE_PATH (folder containing
  stm32cubeidec.exe / stm32cubeide.exe); without it, this script only
  checks the environment and merges/verifies existing artifacts,
  printing the manual CubeIDE steps (see WINDOWS_BUILD_GUIDE.md).
  Workspace: -Workspace or env CUBEIDE_WORKSPACE, default a sibling
  "cubeide_workspace" folder next to L496RG_ClassB (created by CubeIDE).
.EXAMPLE
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_windows.ps1 -Config Release
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_windows.ps1 -Config Debug -SkipBuild
#>
param(
    [ValidateSet("Debug", "Release")][string]$Config = "Release",
    [string]$CubeIdePath = $env:CUBEIDE_PATH,
    [string]$Workspace = $env:CUBEIDE_WORKSPACE,
    [switch]$SkipBuild,
    [switch]$SkipMerge
)
$ErrorActionPreference = "Stop"
$toolsDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$root = Split-Path -Parent $toolsDir
if ([string]::IsNullOrEmpty($Workspace)) {
    $Workspace = Join-Path (Split-Path -Parent $root) "cubeide_workspace"
}

function Check-Command([string[]]$Names, [string]$Hint) {
    foreach ($n in $Names) {
        $c = Get-Command $n -ErrorAction SilentlyContinue
        if ($null -ne $c) { Write-Output "OK   $n -> $($c.Source)"; return $c.Source }
    }
    throw "$($Names -join ' / ') not found on PATH. $Hint"
}

Write-Output "== environment check (Config=$Config)"
$cli = Check-Command @("STM32_Programmer_CLI.exe") `
    "Install STM32CubeProgrammer, add its bin folder to PATH, verify: where STM32_Programmer_CLI.exe"
$python = Check-Command @("python.exe", "py.exe") `
    "Install Python 3, add to PATH, verify: where python"
& $cli --version
if ($LASTEXITCODE -ne 0) { throw "STM32_Programmer_CLI --version failed" }
& $python --version
if ($LASTEXITCODE -ne 0) { throw "python --version failed" }
# STL only phase (2026-12-11): SHA256/ECDSA removed, Debug/Release
# identical, no signing tool/key check.
Write-Output "OK   STL only phase: no signing tool/key required (Config=$Config)"

if (-not $SkipBuild) {
    if ([string]::IsNullOrEmpty($CubeIdePath)) {
        throw "CubeIDE path unknown: pass -CubeIdePath <folder with stm32cubeidec.exe> or set env CUBEIDE_PATH, or build BL/AP in the CubeIDE GUI then re-run with -SkipBuild. See WINDOWS_BUILD_GUIDE.md."
    }
    $idec = Join-Path $CubeIdePath "stm32cubeidec.exe"
    if (-not (Test-Path -LiteralPath $idec)) { $idec = Join-Path $CubeIdePath "stm32cubeide.exe" }
    if (-not (Test-Path -LiteralPath $idec)) {
        throw "stm32cubeidec.exe / stm32cubeide.exe not found under $CubeIdePath"
    }
    foreach ($proj in @("BL", "AP")) {
        Write-Output "== CubeIDE headless build $proj/$Config (workspace $Workspace)"
        & $idec --launcher.suppressErrors -nosplash `
            -application org.eclipse.cdt.managedbuilder.core.headlessbuild `
            -data $Workspace `
            -import (Join-Path $root $proj) `
            -cleanBuild "$proj/$Config"
        if ($LASTEXITCODE -ne 0) { throw "CubeIDE build $proj/$Config failed ($LASTEXITCODE)" }
    }
}

& $python (Join-Path $toolsDir "check_cubemx_regen.py") --root $root
if ($LASTEXITCODE -ne 0) { throw "check_cubemx_regen.py failed" }

if (-not $SkipMerge) {
    $blElf = Join-Path $root "BL\$Config\BL.elf"
    $apBin = Join-Path $root "AP\$Config\AP_with_crc.bin"
    $merged = Join-Path $root "merged_bank1_$($Config.ToLower()).bin"
    foreach ($f in @($blElf, $apBin)) {
        if (-not (Test-Path -LiteralPath $f)) {
            throw "artifact missing: $f (build BL and AP $Config first; post-build must have succeeded)"
        }
    }
    & $python (Join-Path $toolsDir "merge_flash_image.py") `
        --bl-elf $blElf --ap-bin $apBin --out $merged
    if ($LASTEXITCODE -ne 0) { throw "merge_flash_image.py failed" }
    Write-Output "Merged image: $merged (flash once at 0x08000000; see WINDOWS_BUILD_GUIDE.md)"
}
Write-Output "build_windows OK (Config=$Config). This does not prove hardware/certification behavior."
