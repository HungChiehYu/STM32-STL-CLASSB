<#
.SYNOPSIS
  BL post-build single pipeline (R-05/R-14), invoked from BL/.cproject.
.DESCRIPTION
  Order is mandatory and any failure fails the build (non-zero exit):
    1. objcopy ELF -> <name>.bin (code only, NO STL CRC; NOT flashable
       as a delivery image on its own)
    2. STM32_Programmer_CLI.exe -sl <name>.elf
       0x08000000 0x08080000 0x400   (exclusive end; injects BL CRC)
    3. objcopy the CRC-injected ELF to a temporary full-bank bin and
       stl_crc.py verify the BL subset; failure = build fail
  The BL deliverable is the -sl-processed ELF (input to
  tools/merge_flash_image.py). Never flash BL then AP (or AP then BL)
  as separate operations: both CRC slots share one 2 KB page (R-14,
  inference pending hardware measurement) - flash the merged image.
#>
param(
    [Parameter(Mandatory = $true)][string]$Elf,
    [Parameter(Mandatory = $true)][ValidateSet("Debug", "Release")][string]$Config
)
$ErrorActionPreference = "Stop"
$toolsDir = Split-Path -Parent $MyInvocation.MyCommand.Path
$elfPath = [IO.Path]::GetFullPath($Elf)
if (-not (Test-Path -LiteralPath $elfPath)) { throw "ELF not found: $elfPath" }
$dir = Split-Path -Parent $elfPath
$base = [IO.Path]::GetFileNameWithoutExtension($elfPath)
$rawBin = Join-Path $dir "$base.bin"
$verifyBin = Join-Path $dir "${base}_verify_full.bin"

function Invoke-Step([string]$Name, [scriptblock]$Body) {
    Write-Output "== postbuild_bl: $Name"
    & $Body
    if ($LASTEXITCODE -ne 0) { throw "$Name failed with exit code $LASTEXITCODE" }
}
function Get-RequiredCommand([string[]]$Names, [string]$Hint) {
    foreach ($n in $Names) {
        $c = Get-Command $n -ErrorAction SilentlyContinue
        if ($null -ne $c) { return $c.Source }
    }
    throw "$($Names -join ' / ') not found on PATH. $Hint"
}

$objcopy = Get-RequiredCommand @("arm-none-eabi-objcopy.exe", "arm-none-eabi-objcopy") `
    "Build inside STM32CubeIDE so its toolchain is on PATH."
$size = Get-RequiredCommand @("arm-none-eabi-size.exe", "arm-none-eabi-size") `
    "Build inside STM32CubeIDE so its toolchain is on PATH."
$cli = Get-RequiredCommand @("STM32_Programmer_CLI.exe", "STM32_Programmer_CLI") `
    "Install STM32CubeProgrammer and add its bin folder to PATH (verify with: where STM32_Programmer_CLI.exe)."
$python = Get-RequiredCommand @("python.exe", "python", "py.exe", "py") `
    "Install Python 3 and add it to PATH (verify with: where python)."

Invoke-Step "objcopy (code only)" { & $objcopy -O binary $elfPath $rawBin }
Invoke-Step "size" { & $size $elfPath }
$codeLen = (Get-Item -LiteralPath $rawBin).Length
if ($codeLen -le 0 -or $codeLen -gt 98304) {
    throw "BL code bin length $codeLen outside (0, 96 KB]"
}
Invoke-Step "CubeProgrammer -sl (ELF)" {
    & $cli -sl $elfPath 0x08000000 0x08080000 0x400
}
try {
    Invoke-Step "objcopy verify image" { & $objcopy -O binary $elfPath $verifyBin }
    $blEnd = $codeLen - 1
    $subset = "0x08000000:0x{0:X8}" -f (0x08000000 + $blEnd)
    Invoke-Step "stl_crc.py verify $subset" {
        & $python (Join-Path $toolsDir "stl_crc.py") verify `
            --bin $verifyBin --base 0x08000000 `
            --rom-start 0x08000000 --rom-end 0x0807FFFF --subsets $subset
    }
} finally {
    if (Test-Path -LiteralPath $verifyBin) {
        Remove-Item -LiteralPath $verifyBin -Force
    }
}
Write-Output "postbuild_bl OK: $elfPath (config=$Config, code $codeLen B, CRC injected)"
Write-Output "BL deliverable is this ELF for tools/merge_flash_image.py; $rawBin has no STL CRC and is not flashable alone."
