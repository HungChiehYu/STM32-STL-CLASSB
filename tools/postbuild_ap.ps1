<#
.SYNOPSIS
  AP post-build single pipeline (R-05), invoked from AP/.cproject.
.DESCRIPTION
  Order is mandatory and any failure fails the build (non-zero exit):
    1. objcopy ELF -> <name>.bin (code+header, unpatched; NOT flashable)
    2. patch_ap_header.ps1 patches the ELF in place and exports
       <name>_patched.bin (header+FW, fw_size/CRC32; SHA fields zero)
    3. STM32_Programmer_CLI.exe -sl <name>_with_crc.bin
       0x08018000 0x08080000 0x400   (exclusive end; CRC on patched bin)
    4. stl_crc.py verify on <name>_with_crc.bin; failure = build fail
  STL only phase (2026-12-11): SHA256/ECDSA removed; Debug and
  Release behave identically, no signing tool/key required.
  Never flash <name>.bin or <name>_patched.bin alone after BL: the
  CRC page is shared with BL (R-14) - use tools/merge_flash_image.py.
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
$patchedBin = Join-Path $dir "${base}_patched.bin"
$withCrcBin = Join-Path $dir "${base}_with_crc.bin"

function Invoke-Step([string]$Name, [scriptblock]$Body) {
    Write-Output "== postbuild_ap: $Name"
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

Invoke-Step "objcopy" { & $objcopy -O binary $elfPath $rawBin }
Invoke-Step "size" { & $size $elfPath }

$patchArgs = @("-NoProfile", "-ExecutionPolicy", "Bypass",
               "-File", (Join-Path $toolsDir "patch_ap_header.ps1"),
               "-Elf", $elfPath, "-BinOut", $patchedBin)
if ($env:AP_SECURITY_COUNTER) {
    $patchArgs += @("-SecurityCounter", $env:AP_SECURITY_COUNTER)
}
Invoke-Step "patch_ap_header ($Config)" {
    & powershell.exe @patchArgs
}

# Read fw_size (header+76) from patched bin. sig_algo/SHA256/signature
# are zero and unchecked in this STL-only phase.
$patched = [IO.File]::ReadAllBytes($patchedBin)
if ($patched.Length -lt 512) { throw "patched bin too small: $($patched.Length)" }
$fwSize = [BitConverter]::ToUInt32($patched, 76)
if ($fwSize -eq 0) { throw "fw_size is 0 after patch (unpatched header)" }
# Remove stale marker from the former signing flow, if present.
$staleMarker = Join-Path $dir "UNSIGNED_DEV.txt"
if (Test-Path -LiteralPath $staleMarker) { Remove-Item -LiteralPath $staleMarker -Force }

Copy-Item -LiteralPath $patchedBin -Destination $withCrcBin -Force
Invoke-Step "CubeProgrammer -sl (patched bin)" {
    & $cli -sl $withCrcBin 0x08018000 0x08080000 0x400
}
$apEnd = 0x08018000 + 512 + $fwSize - 1
$subset = "0x08018000:0x{0:X8}" -f $apEnd
Invoke-Step "stl_crc.py verify $subset" {
    & $python (Join-Path $toolsDir "stl_crc.py") verify `
        --bin $withCrcBin --base 0x08018000 `
        --rom-start 0x08000000 --rom-end 0x0807FFFF --subsets $subset
}
Write-Output "postbuild_ap OK: $withCrcBin (fw_size=$fwSize config=$Config, STL only)"
Write-Output "Flash via merged image only (tools/merge_flash_image.py); do not flash AP bin alone after BL (shared CRC page, R-14)."
