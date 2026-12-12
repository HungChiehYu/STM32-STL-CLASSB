# 建置與燒錄順序（L496RG Class B）

> Windows 操作細節見根目錄 `WINDOWS_BUILD_GUIDE.md`。本文件只定順序與
> 不可違反的規則。**本階段 STL only（2026-12-11）**：SHA256/ECDSA
> 已移除，Debug/Release 行為一致；交付/實機驗證以 Release 為準。

## 1. 前置需求

- STM32CubeIDE（釘版見 `WINDOWS_BUILD_GUIDE.md`）、STM32CubeProgrammer
  （`STM32_Programmer_CLI.exe` 必須在 PATH，`where STM32_Programmer_CLI.exe`
  驗證）、Python 3（`where python` 驗證）。
- 本階段不需要簽章工具/私鑰；header 的 sig_algo/SHA256/簽章欄位
  填 0、不檢查，佈局保留供未來階段加回。

## 2. 建置順序與單一流水線（R-05）

先建 BL、再建 AP（獨立專案，順序可換）。post-build 已寫入
BL/AP `.cproject` 四組態（Debug/Release 一致），任一步失敗即 build fail：

- **BL**（`tools/postbuild_bl.ps1`）：objcopy（code-only `.bin`，無 CRC，
  不可單獨燒錄交付）→ `STM32_Programmer_CLI.exe -sl BL.elf
  0x08000000 0x08080000 0x400`（結束位址 exclusive）→
  `tools/stl_crc.py verify` BL subset。
- **AP**（`tools/postbuild_ap.ps1`）：objcopy → `tools/patch_ap_header.ps1`
  回填 header（`fw_size` +76、CRC32 +68、payload/header CRC16；
  sig_algo/SHA256/簽章欄位填 0；
  `c_app_header` 定義在 `AP/Core/Src/app_header.c`，512 B @ `0x08018000`）
  匯出 `AP_patched.bin` → 對 **patched bin** 跑
  `STM32_Programmer_CLI.exe -sl AP_with_crc.bin 0x08018000 0x08080000 0x400`
  → `tools/stl_crc.py verify` AP subset（終點 = `0x08018000+512+fw_size-1`）。
  **CRC 一定要在 header patch 之後**；不可對未 patch 的 ELF/bin 跑 `-sl`，
  CRC 跑完後不可再改 header。

每次建置後檢查 `.map`：`backup_buffer_section` @ `0x20000000`（32 B）、
`.noinit_bms_sram` @ `0x10000000`（256 B）、AP `.fw_header` @ `0x08018000`
（512 B）；linker ASSERT 會擋下位址/大小錯誤（R-26）。

## 3. 燒錄：合併映像一次燒錄（R-14）

BL CRC slot（`0x0807F800–0x0807F97F`）與 AP CRC slot
（`0x0807F980–0x0807FFFF`）共用同一個 2 KB Flash page。分開燒錄時，
第二次燒錄若擦除該 page，會擦掉先燒的 slot（**推論，待實機量測**
programmer 的 page erase 行為；在此之前一律視為會互擦）。

工廠/整機燒錄只用合併映像，一次燒錄：

```
python tools\merge_flash_image.py --bl-elf BL\Release\BL.elf ^
    --ap-bin AP\Release\AP_with_crc.bin --out merged_bank1_release.bin
```

合併工具會驗證 AP header、兩邊 CRC subset 與重疊衝突，失敗不產出。
`merged_bank1_release.bin` 燒錄位址 `0x08000000`（512 KB，Bank 1 全域）。
整顆重燒先整片擦除（mass erase）。**不要**先燒 BL 再燒 AP bin、
也不要反序分開燒；單獨燒 AP bin 會把 CRC page 內的 BL slot 寫成 `0xFF`。

## 4. OTA（Bank 2，未來階段）— 驗證順序不可顛倒（R-06）

> 本階段 STL only，OTA 未接線、SHA256/ECDSA 已移除；以下為未來
> OTA 階段的設計順序，屆時須先加回映像驗證才可生成 CRC。

OTA 映像：Bank 2 header `0x08098000`、FW `0x08098200`；AP CRC slot 在
**`0x080FF980` 起**（section 96 對應位置，上限隨 fwSize，
fwSize 最大 423,424 B 時到 `0x080FFFF4`），不是整個
`0x080FF800–0x080FFFFF`。Bank 2 前段保留區
（`0x08080000–0x08097FFF`）不可寫入 OTA 映像或納入 STL 測試。

完整順序以 `OTA_STL_CRC_DESIGN.md` §2 為準，六步缺一不可：

1. BL STL 全測通過。
2. OTA 映像寫入 Bank 2（header 最後寫；含 CRC page 擦除回 `0xFF`）。
3. **SHA256 驗證通過，且 ECDSA 驗簽通過**（驗簽尚未實作，見設計文件；
   在此之前不得宣稱真實性已驗證）。
4. 才生成 STL CRC（`BL_StlCrcGen_ForApImage()`，寫入 `0x080FF980` 起）。
   對未驗證映像先生成 CRC 會讓自測變成套套邏輯，禁止。
5. STL Flash subset 測試新映像通過。
6. 才標記有效 / 切換 bank（旗標與切換方式未定，見設計文件 §7）。

任一步失敗都不得標記有效；斷電分析見 `OTA_STL_CRC_DESIGN.md` §2。
OTA 流程目前**未接線、未實機驗證**。
