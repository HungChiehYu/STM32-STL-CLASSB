<#
.SYNOPSIS
  L496RG_AP post-build：回填 .fw_header 的 fw_size / fw_crc，並匯出單一更新映像。
  （L496RG_AP post-build: fill .fw_header fw_size/fw_crc, export single update image.）
.DESCRIPTION
  為什麼需要這支工具：
  app_main.c 的 AP/Core/Src/app_header.c 的 c_app_header 在編譯時 fw_size / fw_crc 都是 0，
  BL 的 verify_bank 看到會直接判 INVALID，所以 link 完必須回填。
  (c_app_header bakes fw_size=fw_crc=0; BL verify_bank would reject it.
   This tool patches the real values after linking.)
  流程：
    1. 找到 .fw_header 節（應在 0x08018000，共 512 bytes），檢查 magic。
       (Locate .fw_header section at 0x08018000, 512 bytes, check magic.)
    2. fw_size = FLASH 區內 PROGBITS 節的最大尾端 − 0x08018200。
       空隙補 0xFF（模擬整片擦除態）。
       (fw_size = highest PROGBITS end in FLASH minus 0x08018200, gaps 0xFF-filled.)
    3. 對 [0x08018200, 尾端) 算 CRC32-IEEE（初值 FFFFFFFF、末 XOR，
       與 BL 的 crc32_calc 同演算法）。
       (CRC32-IEEE over FW range, same algorithm as BL crc32_calc.)
    4. 把 fw_size / fw_crc32 寫回 ELF。
       (Patch fw_size / fw_crc32 into the ELF in place.)
    5. 算 payload_size（= fw_size + 448）、payload CRC16、header CRC16，
       都是 CRC-16/CCITT-FALSE（poly 0x1021、初值 0xFFFF），依序寫回。
       (payload_size = fw_size + 448; then payload/header CRC16, CCITT-FALSE.)
    6. -BinOut 匯出連續映像 [header .. FW 尾]（空隙 0xFF）。
       (Export contiguous image [header .. FW end] with -BinOut.)
  單一映像契約：同一包 .bin 原樣燒 Bank1（0x08018000）或 Bank2（0x08098000）都有效。
  BL 用 header「位置」推導 Bank，fw_startaddr 烘焙值兩邊都是 0x08018200，不需 patch。
  (Single-image contract: same .bin works verbatim in both banks.)
  純 PowerShell 5.1 + .NET，無第三方依賴，470K 全映像約 2 秒。
  (Pure PowerShell 5.1 + .NET, no third-party modules.)
.EXAMPLE
  # CubeIDE post-build 步驟（加在既有命令之後）：
  # powershell -NoProfile -ExecutionPolicy Bypass -File "${workspace_loc:/${ProjName}/Tools/patch_ap_header.ps1}" -Elf "${workspace_loc:/${ProjName}/Debug/${ProjName}.elf}" -BinOut "${workspace_loc:/${ProjName}/Debug/${ProjName}_update.bin}"
  # 注意：post-build 欄位不支援巢狀變數，建議用相對路徑寫法：
  # powershell -NoProfile -ExecutionPolicy Bypass -File "..\Tools\patch_ap_header.ps1" -Elf "${ProjName}.elf" -BinOut "${ProjName}_update.bin"
  powershell -NoProfile -ExecutionPolicy Bypass -File Tools\patch_ap_header.ps1 -Elf Debug\L496RG_AP.elf -BinOut Debug\L496RG_AP_update.bin
.NOTES
  燒錄位址：Bank1 燒 0x08018000，Bank2 燒 0x08098000；header 擺最後寫。
  （header 跟 FW 同在 page48，建議整頁重建、header 最後寫。）
  (Flash at 0x08018000 (Bank1) or 0x08098000 (Bank2), header last.)
  變數命名注意：$ElfPath（路徑字串）跟 $bytes（檔案內容）故意取不同名字，
  因為 PowerShell 變數不分大小寫，$Elf / $elf 會被當成同一個。
  ($ElfPath vs $bytes are deliberately distinct: PowerShell is case-insensitive.)
#>
param(
    [Parameter(Mandatory = $true)][string]$Elf,   # 輸入 ELF 路徑（input ELF path）
    [string]$BinOut = "",                          # 選填：匯出的燒錄映像路徑（optional export image path）
    [uint32]$FwBase = 0x08018200,                  # FW 起點（須與 APP_JUMP_ADDR 一致，96KB BL 版）
    [uint32]$FwEndMax = 0x0807F7FF,                # FW 不可超過 Bank 尾（FW must stay inside bank）
    [uint32]$HeaderAddr = 0x08018000,              # header 位址（header address，96KB BL 版）
    [uint32]$MaxSize = 423424,                     # 413.5K: FW end must stay before STL CRC area 0x0807F800 (BL limit)
    [uint32]$SecurityCounter = 0                   # 選填：>0 時覆寫 header.security_counter（本階段不檢查，保留欄位）
    # 本階段 STL only（2026-12-11）：SHA256/ECDSA 已移除，不需要
    # sign_fw.py / 私鑰；sig_algo/SHA256/簽章欄位一律填 0，未來階段再加回。
)

$ErrorActionPreference = "Stop" # 任何錯誤直接丟出，不繼續往下跑
$ElfPath = $Elf

function Read-U32LE([byte[]]$b, [int]$off) {
    # 從位元組陣列讀一個 little-endian uint32（read one LE uint32）
    return [uint32]$b[$off] -bor ([uint32]$b[$off + 1] -shl 8) -bor `
           ([uint32]$b[$off + 2] -shl 16) -bor ([uint32]$b[$off + 3] -shl 24)
}
function Write-U32LE([byte[]]$b, [int]$off, [uint32]$v) {
    # 寫一個 little-endian uint32（write one LE uint32）
    $b[$off]     = [byte]($v -band 0xFF)
    $b[$off + 1] = [byte](($v -shr 8) -band 0xFF)
    $b[$off + 2] = [byte](($v -shr 16) -band 0xFF)
    $b[$off + 3] = [byte](($v -shr 24) -band 0xFF)
}
function Get-Crc16Table {
    # CRC-16/CCITT-FALSE 查表，MSB-first，poly 0x1021（與 BL 的 crc16_ccitt 同演算法）
    $t = New-Object uint16[] 256
    for ($i = 0; $i -lt 256; $i++) {
        $c = [uint16]($i -shl 8)
        for ($k = 0; $k -lt 8; $k++) {
            if ($c -band 0x8000) { $c = [uint16](($c -shl 1) -bxor 0x1021) } else { $c = [uint16]($c -shl 1) }
        }
        $t[$i] = $c
    }
    return $t
}
function Get-Crc32Table {
    # CRC32-IEEE 查表，LSB-first，poly 0xEDB88320（與 BL 的 crc32_calc 同演算法）
    $t = New-Object uint32[] 256
    for ($i = 0; $i -lt 256; $i++) {
        $c = [uint32]$i
        for ($k = 0; $k -lt 8; $k++) {
            if ($c -band 1) { $c = ($c -shr 1) -bxor 0xEDB88320 } else { $c = $c -shr 1 }
        }
        $t[$i] = $c
    }
    return $t
}

if (-not (Test-Path -LiteralPath $ElfPath)) { throw "ELF not found: $ElfPath" }
$bytes = [IO.File]::ReadAllBytes($ElfPath) # 讀進記憶體改，改完一次寫回

# --- ELF32 LE 基本校驗（檔頭不對就不是我們要的檔） ---
if ($bytes[0] -ne 0x7F -or $bytes[1] -ne 0x45 -or $bytes[2] -ne 0x4C -or $bytes[3] -ne 0x46) { throw "not an ELF file" }
if ($bytes[4] -ne 1) { throw "only ELF32 is supported" }   # 只吃 32-bit ELF
if ($bytes[5] -ne 1) { throw "only little-endian is supported" } # 只吃小端
$shoff     = Read-U32LE $bytes 32  # section header 表偏移
$shentsize = [uint16]$bytes[46] -bor ([uint16]$bytes[47] -shl 8) # 每筆 40 bytes
$shnum     = [uint16]$bytes[48] -bor ([uint16]$bytes[49] -shl 8) # 共幾筆
$shstrndx  = [uint16]$bytes[50] -bor ([uint16]$bytes[51] -shl 8) # 節名表是第幾筆
if ($shentsize -ne 40) { throw "unexpected section header size" }

# --- 讀 section headers＋節名（.fw_header 靠名字找） ---
$shstrOff = Read-U32LE $bytes ($shoff + $shstrndx * 40 + 16)
$sections = @()
for ($i = 0; $i -lt $shnum; $i++) {
    $o = $shoff + $i * 40
    $nameOff = Read-U32LE $bytes $o
    $sb = New-Object Text.StringBuilder
    $k = $shstrOff + $nameOff
    while ($k -lt $bytes.Length -and $bytes[$k] -ne 0) { [void]$sb.Append([char]$bytes[$k]); $k++ }
    $sections += [pscustomobject]@{
        Name = $sb.ToString()
        Type = Read-U32LE $bytes ($o + 4)   # 1 = PROGBITS（有實際內容的節）
        Addr = Read-U32LE $bytes ($o + 12)  # link 位址
        Off  = Read-U32LE $bytes ($o + 16)   # 在檔中的偏移
        Size = Read-U32LE $bytes ($o + 20)   # 大小
    }
}

$hdr = $sections | Where-Object { $_.Name -eq ".fw_header" } | Select-Object -First 1
if ($null -eq $hdr) { throw "no .fw_header section (is KEEP(*(.HeaderInfo)) active in the .ld?)" }
if ($hdr.Size -ne 512) { throw (".fw_header size is not 512: " + $hdr.Size) }
if ($hdr.Addr -ne $HeaderAddr) { throw ("fw_header at unexpected address 0x{0:X8}" -f $hdr.Addr) }

$fwmagic = Read-U32LE $bytes ($hdr.Off + 64) # fw_magic，應為 "APPH"
if ($fwmagic -ne 0x41505048) { throw ("fw magic mismatch: 0x{0:X8}" -f $fwmagic) }
$version   = Read-U32LE $bytes ($hdr.Off + 72) # fw_version，僅顯示用
$startaddr = Read-U32LE $bytes ($hdr.Off + 80) # fw_startaddr，必須是 Bank1 視角 FW 起點
if ($startaddr -ne $FwBase) { throw ("header fw_startaddr is 0x{0:X8}, expected 0x{1:X8}" -f $startaddr, $FwBase) }

# --- 讀 ELF32 Program Headers (PT_LOAD)，依 PhysAddr (LMA) 涵蓋全部 Flash 區段（含 .data 初值段、.ARM、.init_array、.fini_array） ---
$phoff     = Read-U32LE $bytes 28  # program header 表偏移
$phentsize = [uint16]$bytes[42] -bor ([uint16]$bytes[43] -shl 8) # 每筆 32 bytes
$phnum     = [uint16]$bytes[44] -bor ([uint16]$bytes[45] -shl 8) # 共幾筆
if ($phentsize -ne 32) { throw "unexpected program header size: $phentsize" }

$fwSegs = @()
for ($i = 0; $i -lt $phnum; $i++) {
    $o = $phoff + $i * 32
    $pType   = Read-U32LE $bytes ($o + 0)   # 1 = PT_LOAD
    $pOff    = Read-U32LE $bytes ($o + 4)   # 檔內偏移
    $pVaddr  = Read-U32LE $bytes ($o + 8)   # VMA
    $pPaddr  = Read-U32LE $bytes ($o + 12)  # LMA (Flash 實體位址)
    $pFilesz = Read-U32LE $bytes ($o + 16)  # 需燒錄之有效檔案大小
    if ($pType -eq 1 -and $pFilesz -gt 0 -and $pPaddr -ge $FwBase -and $pPaddr -le $FwEndMax) {
        $segEnd = [uint64]$pPaddr + [uint64]$pFilesz
        if (($segEnd - 1) -gt $FwEndMax) {
            throw ("PT_LOAD segment exceeds FwEndMax: LMA=0x{0:X8} filesz=0x{1:X} end=0x{2:X8}" -f $pPaddr, $pFilesz, $segEnd)
        }
        $fwSegs += [pscustomobject]@{
            Off    = $pOff
            Vaddr  = $pVaddr
            Paddr  = $pPaddr
            Filesz = $pFilesz
        }
    }
}
if ($fwSegs.Count -eq 0) { throw "no PT_LOAD segments inside FLASH range" }
$hasVec = $fwSegs | Where-Object { $_.Paddr -eq $FwBase } | Select-Object -First 1
if ($null -eq $hasVec) { throw ("no PT_LOAD segment starts at 0x{0:X8} (is .isr_vector linked there?)" -f $FwBase) }
$maxEnd = [uint32](($fwSegs | ForEach-Object { ($_.Paddr + $_.Filesz) } | Measure-Object -Maximum).Maximum)
$fwSize = [uint32]($maxEnd - $FwBase)
if ($fwSize -le 0 -or $fwSize -gt $MaxSize) { throw ("abnormal fw_size {0} (limit {1})" -f $fwSize, $MaxSize) }
if (($fwSize % 4) -ne 0) { throw ("fw_size {0} is not a multiple of 4 (BL rejects it)" -f $fwSize) }

# --- 組 FW 映像（空隙補 0xFF，模擬整片擦除態，與 arm-none-eabi-objcopy -O binary --gap-fill 0xFF 語意一致）＋算 CRC32 ---
$img = New-Object byte[] $fwSize
for ($i = 0; $i -lt $fwSize; $i++) { $img[$i] = 0xFF }
foreach ($seg in $fwSegs) {
    [Array]::Copy($bytes, $seg.Off, $img, ($seg.Paddr - $FwBase), $seg.Filesz)
}
$tab = Get-Crc32Table
$crc = [uint32]::MaxValue
foreach ($b in $img) { $crc = ($crc -shr 8) -bxor $tab[($crc -bxor $b) -band 0xFF] }
$crc = $crc -bxor [uint32]::MaxValue

# --- 原地 patch：先寫 fw_size / fw_crc32 / security_counter，SHA 欄位清零 ---
Write-U32LE $bytes ($hdr.Off + 76) ([uint32]$fwSize)
Write-U32LE $bytes ($hdr.Off + 68) $crc

$secCnt = Read-U32LE $bytes ($hdr.Off + 148)
if ($SecurityCounter -gt 0) {
    $secCnt = $SecurityCounter
    Write-U32LE $bytes ($hdr.Off + 148) $secCnt
}
# 本階段 STL only：security_counter 不檢查（保留欄位，未來防回滾階段再啟用）。
# sig_algo (+152) / SHA256 (+156, 32B) / 簽章 (+188, 64B) 一律填 0，
# 明確清零使重跑舊映像也不殘留舊值；BL 本階段不檢查此三欄位。
Write-U32LE $bytes ($hdr.Off + 152) ([uint32]0)
for ($i = 0; $i -lt 32; $i++) { $bytes[$hdr.Off + 156 + $i] = 0 }
for ($i = 0; $i -lt 64; $i++) { $bytes[$hdr.Off + 188 + $i] = 0 }

# --- payload：[header+64, header+64+size)＝header 尾 448B＋FW 本體 ---
$payloadSize = [uint32]($fwSize + 448)
Write-U32LE $bytes ($hdr.Off + 24) $payloadSize
$pay = New-Object byte[] $payloadSize
for ($i = 0; $i -lt $payloadSize; $i++) { $pay[$i] = 0xFF }
[Array]::Copy($bytes, ($hdr.Off + 64), $pay, 0, 448) # header 尾（含剛 patch 的 fw 欄位）
[Array]::Copy($img, 0, $pay, 448, $fwSize)           # FW 映像
$tab16 = Get-Crc16Table
$pcrc = [uint16]0xFFFF
foreach ($b in $pay) { $pcrc = $tab16[(($pcrc -shr 8) -bxor $b) -band 0xFF] -bxor [uint16](($pcrc -shl 8) -band 0xFFFF) }
$bytes[$hdr.Off + 28] = [byte]($pcrc -band 0xFF)     # payload_crc16（LE 先低後高）
$bytes[$hdr.Off + 29] = [byte](($pcrc -shr 8) -band 0xFF)

# --- custom header CRC16：覆蓋 [header+0, header+36) ---
# 規約：[32,34) 是欄位自身，以 0xFFFF 佔位代入後算再存；驗證端（BL）遮罩同樣位置重算。
# 先遮罩：重跑工具在自己的輸出上結果必須不變（冪等），否則數值會漂移。
$bytes[$hdr.Off + 32] = 0xFF
$bytes[$hdr.Off + 33] = 0xFF
$hcrc = [uint16]0xFFFF
for ($i = 0; $i -lt 36; $i++) { $hcrc = $tab16[(($hcrc -shr 8) -bxor $bytes[$hdr.Off + $i]) -band 0xFF] -bxor [uint16](($hcrc -shl 8) -band 0xFFFF) }
$bytes[$hdr.Off + 32] = [byte]($hcrc -band 0xFF)
$bytes[$hdr.Off + 33] = [byte](($hcrc -shr 8) -band 0xFF)

[IO.File]::WriteAllBytes($ElfPath, $bytes) # 一次寫回 ELF

Write-Output ("patched: version={0} sec_cnt={1} startaddr=0x{2:X8} size={3} (0x{3:X}) crc32=0x{4:X8} fwend=0x{5:X8} payload={6} pcrc16=0x{7:X4} hcrc16=0x{8:X4} (STL only: sig_algo/SHA256/signature zeroed)" -f $version, $secCnt, $startaddr, $fwSize, $crc, $maxEnd, $payloadSize, $pcrc, $hcrc)

# --- custom header 欄位攤開（純顯示，供對照 BL 的 verify 檢查項） ---
$pat = ($bytes[($hdr.Off)..($hdr.Off + 15)] | ForEach-Object { $_.ToString("X2") }) -join " "
$cmagic = [char]$bytes[$hdr.Off + 16 + 0] + [char]$bytes[$hdr.Off + 16 + 1] + [char]$bytes[$hdr.Off + 16 + 2] + [char]$bytes[$hdr.Off + 16 + 3]
$cver = [uint16]$bytes[$hdr.Off + 20] -bor ([uint16]$bytes[$hdr.Off + 21] -shl 8)
$cpoff = [uint16]$bytes[$hdr.Off + 22] -bor ([uint16]$bytes[$hdr.Off + 23] -shl 8)
$cpres = [uint16]$bytes[$hdr.Off + 30] -bor ([uint16]$bytes[$hdr.Off + 31] -shl 8)
$chres = [uint16]$bytes[$hdr.Off + 34] -bor ([uint16]$bytes[$hdr.Off + 35] -shl 8)
Write-Output ("custom: pattern=[{0}] magic={1} ver={2} offset={3} size={4} crc16=0x{5:X4} reserved=0x{6:X4} hcrc16=0x{7:X4} hreserved=0x{8:X4}" -f $pat, $cmagic, $cver, $cpoff, $payloadSize, $pcrc, $cpres, $hcrc, $chres)

# --- 匯出燒錄映像：連續 [header .. FW 尾]，空隙 0xFF ---
# 單一映像：Bank1 燒 0x08018000，Bank2 燒 0x08098000，原樣通用。
if ($BinOut -ne "") {
    $len = [int]($fwSize + ($FwBase - $HeaderAddr)) # header 512B＋FW
    if ($len -le 0) { throw "abnormal image length" }
    $bin = New-Object byte[] $len
    for ($i = 0; $i -lt $len; $i++) { $bin[$i] = 0xFF }
    [Array]::Copy($bytes, $hdr.Off, $bin, 0, 512) # header（含剛 patch 的全部欄位）
    foreach ($seg in $fwSegs) {
        $dst = ($seg.Paddr - $FwBase) + ($FwBase - $HeaderAddr) # FW segment 在映像中的偏移 (LMA)
        [Array]::Copy($bytes, $seg.Off, $bin, $dst, $seg.Filesz)
    }
    [IO.File]::WriteAllBytes($BinOut, $bin)
    Write-Output ("exported: {0} bytes -> {1} (flash at 0x{2:X8} or 0x{3:X8})" -f $len, $BinOut, $HeaderAddr, ($HeaderAddr + 0x00080000))
}
