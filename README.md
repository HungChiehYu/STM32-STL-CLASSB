# STM32L496RG Class B STL（BL + AP）

STM32L496RG（64-pin、雙 Bank）BMS 韌體的 IEC 60730-1 / 60335-1
Class B 自測整合，使用 ST **X-CUBE-CLASSB-L4 STL V4.0.1**
（UM3166 Rev 2）。Bootloader（BL）與 Application（AP）是兩個獨立的
STM32CubeIDE 專案，STL 都已移植進去。

> **目前階段：STL only。** SHA256 / ECDSA 驗證已於 2026-12-11 移除，
> 先把 STL 做穩再往下。AP header 的 512 B 佈局保留，SHA / 簽章欄位
> 填 0、不檢查；OTA 模組存在但未啟用。
>
> **驗證狀態（誠實標示）：** Linux 本機與 CubeIDE 2.3.0 headless
> 建置、CubeProgrammer `-sl` CRC 注入與離線驗證已通過；**Windows
> CubeIDE 建置、PowerShell post-build、實機上電自測都還沒驗證**，
> 不要把 Linux 結果當 Windows / 實機證據。本文件不構成 Class B
> 認證通過的宣稱，UM3166 §4.4 Test 1 / Test 2 故障注入仍須實機執行。

## 1. 架構與分工

| | BL | AP |
|---|---|---|
| 位置 | Bank 1 前 96 KB，`0x08000000` | header `0x08018000`（512 B）、FW `0x08018200` |
| SYSCLK | 80 MHz（開機全測盡快完成） | 16 MHz |
| STL | 開機一次 `STL_RunFullTest`，通過才跳 AP，不返回 | 開機全測 + 主迴圈週期 `STL_RunStep` |
| 失敗 | 進 FailSafe，不跳 AP | 進 FailSafe |

- **BL 開機流程：** HAL 初始化 → 80 MHz → IWDG → STL 初始化 →
  STL 全測（CPU TM1L / TM7 MSP+PSP / TMCB、BL+AP Flash 硬體 CRC、
  SRAM1+SRAM2 RAM March C、TIM16+LSI 時鐘交叉量測）→ AP header
  基本檢查 → 向量表檢查 → 跳 AP（VTOR = `0x08018200`）。
- **AP 流程：** STL 全測（在周邊初始化之前）→ 周邊初始化 →
  主迴圈週期測試（分段 Flash、RAM 滑動視窗）。
- **量測架構：** TI BQ76952 AFE（I2C + CRC）量多串電芯電壓 / 電流 /
  溫度，MCU ADC 量 pack 總電壓與部分溫度做交叉檢查。串數、I2C
  速度、分壓比、NTC 型號等未定參數保持可設定，見
  `bms_config_template.h`，不要寫死。

## 2. Flash / RAM 佈局

| 區域 | 位址 | 說明 |
|---|---|---|
| BL | `0x08000000`–`0x08017FFF` | 96 KB |
| AP header | `0x08018000`–`0x080181FF` | 512 B，欄位偏移見 §3 |
| AP FW | `0x08018200`–`0x0807F7FF` | 上限 413.5 KB |
| STL CRC 區 | `0x0807F800`–`0x0807FFFF` | BL / AP 共用 Bank 1 尾端 2 KB |
| Bank 2 | `0x08080000`–`0x080FFFFF` | OTA 保留（未來階段） |

- STL CRC 區位置由公式決定（`ROM_START=0x08000000`、
  `ROM_END=0x0807FFFF`），固定在 ROM 尾端，**不能搬移**；
  BL slot `0x0807F800`–`0x0807F97F`、AP slot
  `0x0807F980`–`0x0807FFFF`，共用同一個 2 KB page。
- RAM2 有 256 B `.noinit` BMS 保留區 `g_bms_record[256]`，
  跨軟重設 / IWDG 保存，STL RAM 測試與 backup buffer 都必須避開。
- L496RG **沒有可用的硬體 HASH**（CubeMX 能勾選是資料庫錯誤，
  ST 已確認）；未來若加回 SHA256 必須用軟體實作。

## 3. AP header（512 B @ `0x08018000`）

偏移以 `tools/patch_ap_header.ps1` 為準（SPEC 表格的
LENGTH / VERSION 曾寫反，已定案）：

| 偏移 | 欄位 | 備註 |
|---|---|---|
| +64 | MAGIC `"APPH"` | |
| +72 | version | 僅顯示，不參與跳轉決策 |
| +76 | fw_size / LENGTH | BL 以此決定 AP 測試範圍 |
| +148 | security_counter | 本階段不檢查 |
| +152 | sig_algo | 本階段不檢查、填 0 |
| +156 | SHA256（32 B） | 本階段填 0，佈局保留 |
| +188 | ECDSA 簽章 | 未來階段 |

AP 的 `.fw_header` 定義在 `AP/Core/Src/app_header.c`，偏移由
`_Static_assert` 鎖定，linker 有 512 B ASSERT。

## 4. STL 注意事項

- STL 只涵蓋 CPU、Flash CRC、RAM March C；其他應用層測試
  （時鐘、通訊、量測合理性等）是應用程式的責任。
- STL 是黑箱 `STL_Lib.a`，與 HAL/LL 無關、polling、不可重入；
  CPU TM7 / RAM 測試需要特權等級，TM7 還需要 thread mode。
- **TMCB / GE bits：** ES0647 §3.1 指出 xPSR GE bits 非 0 時
  TMCB 會誤報失敗。V4.0.1 release notes 寫 erratum 已移除，
  但 ST 未明指 ES0647 §3.1，屬強烈暗示、非官方確認。
  呼叫 TMCB 前清 GE bits 的 workaround（`APSR_nzcvqg`）
  **保留到實機 TMCB 通過為止**，不要先拿掉。
- 呼叫順序 Init → Configure → Run / Reset / DeInit；先確認
  STL 回傳狀態再看測試結果；FailSafe 不可重試到通過為止。
- 中斷遮罩、DMA 不得碰測試中的 RAM；診斷間隔須小於 FTTI。

## 5. Windows 建置

工具鏈釘版：CubeIDE 1.10.0（使用者 Windows 現行版）、
CubeProgrammer 2.24.0（助理環境驗證 `-sl` 的版本，Windows 請記錄
實際版本）、Python 3、PowerShell 5.1。Debug（`-O0`）與
Release（`-Os`）產物不同，交付 / 實機驗證以 Release 為準。

1. 安裝 CubeIDE、CubeProgrammer、Python 3，把 CubeProgrammer 的
   `bin` 加入系統 PATH（post-build 直接呼叫
   `STM32_Programmer_CLI.exe`）。新開終端機驗證
   `where STM32_Programmer_CLI.exe` 與 `where python`；
   改完 PATH 要重開 CubeIDE。
2. CubeIDE 分別匯入 `BL/` 與 `AP/` 兩個專案（不要把整個根目錄
   當單一專案）。確認 Debug / Release 的 sourceEntries 含
   `Core`、`Drivers`、`Middlewares`（AP 另含
   `SMBus_PMBus_Stack`）；缺 `Middlewares` 會出現 STL 未定義
   符號連結錯誤。linker script 必須是
   `STM32L496RGTX_FLASH.ld`，不是 RAM 版。
3. 先建 BL、再建 AP。post-build 已設在 `.cproject`，任一步失敗
   即 build fail（script 以相對路徑 `..\..\tools\` 引用，
   `BL/`、`AP/`、`tools/` 必須同層）：
   - BL：objcopy → `-sl BL.elf 0x08000000 0x08080000 0x400` →
     CRC verify。
   - AP：objcopy → `patch_ap_header.ps1` 回填 header 產出
     `AP_patched.bin` → `-sl AP_with_crc.bin 0x08018000
     0x08080000 0x400` → CRC verify。
   - `-sl` 結束位址是 exclusive 的 `0x08080000`，寫成
     `0x0807FFFF` 會報 slice size invalid；
     `STL_ROM_END_ADDR=0x0807FFFF` 不要跟著改。
4. 命令列建置（可選）：`tools\build_windows.bat Release`，
   需設 `CUBEIDE_PATH` 或傳 `-CubeIdePath`；未設時只做環境檢查。

產物意義：

| 檔案 | 意義 | 可否燒錄 |
|---|---|---|
| `BL\Release\BL.elf` | BL code + STL CRC | 合併工具輸入 |
| `BL\Release\BL.bin` | BL code only，無 CRC | 不可單獨燒錄 |
| `AP\Release\AP.bin` | header+FW，未 patch | 不可 |
| `AP\Release\AP_patched.bin` | header 已回填，無 STL CRC | OTA 候選；不可單獨燒 Bank 1 |
| `AP\Release\AP_with_crc.bin` | patched + STL CRC | 合併工具輸入 |
| `merged_bank1_release.bin` | BL+AP+CRC 合併映像 | **工廠燒錄用 @ `0x08000000`** |

## 6. 合併與燒錄

BL / AP 的 CRC slot 共用同一個 2 KB page，分開燒錄可能互擦
（推論，待實機量測；量測前一律合併一次燒錄）：

```
python tools\merge_flash_image.py --bl-elf BL\Release\BL.elf ^
    --ap-bin AP\Release\AP_with_crc.bin --out merged_bank1_release.bin
```

合併工具會驗證 header、兩邊 CRC 與重疊，失敗不產出檔案。
燒錄：CubeProgrammer 連接目標 → mass erase → 開啟合併映像、
位址 `0x08000000` → Download → Verify。不要先燒 BL 再燒 AP，
不要單獨燒 `AP_with_crc.bin`（會把 BL slot 寫成 `0xFF`）。
Option Bytes / RDP / BFB2 變更不在本文件範圍，執行前須另行確認。

離線驗證工具：

```
python tools\stl_crc.py verify --bin merged_bank1_release.bin ^
    --base 0x08000000 --rom-start 0x08000000 --rom-end 0x0807FFFF ^
    --subsets 0x08000000:<BL code end> 0x08018000:<0x08018000+512+fw_size-1>
python tools\check_cubemx_regen.py
```

subset 終點必須是實際 binary 終點，不是 CRC 區終點。

## 7. 首次上機判讀

上電前確認：

- FailSafe 的 FET 關斷極性（CFETOFF / DFETOFF）**仍未確認**，
  `STL_FailSafe_BoardAction()` 目前為空、預設不寫 GPIO；
  極性未確認前不要假設 FailSafe 時輸出是安全狀態。
  若 RESET 方向是導通，這項是 P0。
- 燒的是合併映像，不是分開燒或無 CRC 的 bin。
- post-build verify 通過，`-sl` 結束位址是 `0x08080000`。

正常順序：BL 全測 → 跳 AP → AP 全測 → 主迴圈週期測試持續跑，
沒有反覆重置、沒有停在 FailSafe。

Debugger 變數（BL / AP 各有一份同名變數，分清楚停在哪個映像）：

| 變數 | 正常預期 | 異常代表 |
|---|---|---|
| `g_stl_fail_code` | 0 | 最後一次 FailSafe 原因碼，見下表 |
| `g_stl_fault_latch_code` | 0 | RAM2 鎖存故障碼，跨 IWDG / 軟重設保存 |
| `g_stl_fault_latch_count` | 0 且不增加 | 一直增加 = 重置循環 |
| `g_ap_fw_size`（BL） | header+76 的合理值 | 0 或異常大 = header 未 patch / 偏移錯 |
| `SCB->VTOR`（AP 內） | `0x08018200` | 不對 = 向量表設定被洗掉或跳轉有問題 |

故障碼：小於 100 是測試失敗；大於等於 100 是防禦性編程錯誤
（原碼 +100，先查設定 / 呼叫順序，不要先懷疑硬體）。

| 碼 | 來源 | 先查什麼 |
|---|---|---|
| 1 / 101 | SCH | STL 初始化 / Configure 順序 |
| 2 / 102 | CXM 時鐘量測 | TIM16 + LSI 設定、LSI 是否振盪 |
| 10 / 110 | TM1L CPU | — |
| 11 / 111 | TM7 CPU | 特權 + thread mode 是否正確 |
| 12 / 112 | TMCB CPU | GE workaround 是否生效，不要直接判定 erratum 未修 |
| 13 / 113 | TMF Flash / header / 向量表 | 最常見：燒錯映像、互擦 CRC page、header 未 patch |
| 14 / 114 | TMR RAM | 是否誤測 `.noinit` 保留區或 backup buffer |
| 15 / 115 | CLK 時鐘交叉量測 | BL 80 MHz、AP 16 MHz、LSI 容差 |
| 16 | Error_Handler | HAL 初始化失敗，不是 STL 失敗 |

症狀判讀：約每 4 秒重置一次 = 進 FailSafe 且不餵 IWDG，
先讀 latch code / count，不要先改程式；進 AP 但主迴圈不跑，
查中斷是否重開與 SMBus / I2C1 初始化順序。

**這一步通過的定義：** BL 全測通過 → 跳 AP → AP 全測通過 →
週期測試持續跑、`g_stl_fault_latch_count` 不增加。
達成後再往下一步（UM3166 §4.4 故障注入是之後的認證工作）。

## 8. CubeMX 再生護欄

`.ioc` 模型不含：Middlewares sourceEntries、STL include / lib、
post-build、客製 linker、`USER_VECT_TAB_ADDRESS` /
`VECT_TAB_OFFSET=0x18200` defines、AP header 定義；TIM16 不在
`.ioc`（STL 自行設定）。再生流程固定為：

1. 再生前備份整個專案（或先 commit）。
2. 再生後立刻跑 `python tools\check_cubemx_regen.py`，
   全部 OK 才可建置 / commit；FAIL 逐項人工還原。
3. 重新建置 BL / AP 並確認 post-build verify 通過。

不要為了「修好」而亂改 `.ioc` 產生器模型。

## 9. 常見錯誤

| 症狀 | 原因 / 處置 |
|---|---|
| `Error: The slice size is invalid` | `-sl` 結束位址寫成 `0x0807FFFF`；必須是 `0x08080000` |
| `'STM32_Programmer_CLI.exe' is not recognized` | CubeProgrammer `bin` 不在 PATH；設定後重開 CubeIDE |
| `undefined reference to STL_UTIL_*` 等 | sourceEntries 缺 `Middlewares`；補回並跑檢查 script |
| `.fw_header size is not 512` | header 定義被移除 / 再生洗掉；確認 `app_header.c` 在建置內 |
| 燒錄後 STL Flash 測試失敗 | 分開燒錄互擦 CRC page，或燒了無 CRC 的 bin；改用合併映像 |
| post-build 找不到 `..\..\tools\...` | 專案被搬離 `tools/` 旁；保持三者同層 |

RWX LOAD segment 警告是 IAR 建置的 `STL_Lib.a` 造成，無害。

## 10. 未來階段（未啟用，勿當現行行為）

- **SHA256 / ECDSA：** 佈局保留、欄位填 0。加回時驗證順序
  不可顛倒：先驗證映像（hash / 簽章 / anti-rollback / header
  邊界），才可生成 STL CRC 或標記有效；對未驗證映像生成 CRC
  是同義反覆，認證會挑戰。金鑰不得進 repo。
- **OTA（Bank 2）：** `BL/Core/Src/bl_stl_crc_gen.c` 是 BL 自行
  生成 STL CRC 的模組（使用者選定方案），目前未接線。bank 切換
  方式（BFB2 或固定跳轉）、有效旗標位置、OTA 接收協定未定。
- **未定參數：** BMS 串數 / 電壓範圍、I2C 速度、ADC 分壓比、
  NTC 型號、交叉檢查容差、FET 極性、AP 版本號政策。
  全部保持可設定，不寫死、不自行定案。

## 11. 專案結構

```
BL/                 Bootloader CubeIDE 專案（80 MHz、開機全測）
AP/                 Application CubeIDE 專案（16 MHz、週期測試）
tools/              post-build、header patch、合併、CRC 驗證工具
bms_config_template.h   BMS / BQ76952 可設定參數表（未定值為 TBD）
BL_AP_STL_Architecture.drawio   系統架構 / 流程 / 時序圖（5 頁）
README.md           本文件
.gitignore          Git 忽略規則
```

`tools/hash_silicon_test/` 是已結案的 HASH 實機探測程式，
不參與建置，保留備查。`Drivers/CMSIS/.../License.md` 是
第三方授權文件，必須保留。

上傳 Git 前注意：`.gitignore` 已排除建置產物（Debug / Release、
elf / bin / map 等）、合併映像與金鑰類檔案；`STL_Lib.a` 是
必要的預編譯函式庫，**不要**被 `*.a` 規則誤排除（已加例外）。
首次 commit 前請用 `git status` 人工確認清單。
