# STM32L496RG HASH 實機暫存器直測

## 目的

調查 STM32L496RG 晶片裡到底有沒有**可用的硬體 HASH**。

已知的證據（HAL / header 層）：

- `stm32l496xx.h` 沒有 `HASH_TypeDef` / `HASH_BASE`，`RCC_AHB2ENR`
  也沒有 `HASHEN` / `AESEN` 定義（只有 `RNGEN` bit18）。
- CubeMX 6.19.0 能在 L496RGTx 上勾選 HASH、產生程式碼，但產生的
  程式碼編不過（`HASH_HandleTypeDef` 未定義），HAL hash 模組在 L496
  下編譯成 0 個函式。詳見 `~/workspace/tools/cubemx/hash_test/HASH_TEST_REPORT.md`。
- ST 社群官方回覆：AES/HASH 只有 L4A6 有，datasheet / RM0351 寫錯，
  已開內部 ticket 115669。

但以上都還不能 100% 證明「晶片裡的暫存器不存在」。本程式繞過 HAL，
依 L4A6 的暫存器位址直接讀寫 HASH 周邊，並用 L496 確實有的 RNG
當對照組，燒到實機跑一次就能定案。

## 檔案

| 檔案 | 說明 |
|---|---|
| `hash_silicon_test.h` | 結果全域變數、stage / verdict 列舉、入口函式宣告 |
| `hash_silicon_test.c` | 測試本體（直接位址存取，不依賴 HAL_HASH） |
| `README.md` | 本說明 |

## 測試內容（依序執行）

1. **對照組 RNG**（`0x50060800`，L496 確實有）
   開 `RCC_AHB2ENR.RNGEN`，寫 `RNG_CR.RNGEN` 後讀回，等 `DRDY`，
   讀兩次 `RNG_DR`。這組若都不對，先懷疑測試方法或 48 MHz 時鐘
   （RNG 需要 HSI48 或 PLLQ 48 MHz；沒開的話 `DRDY` 可能不來、
   `RNG_SR` 出現 `CECS`，但 `g_rng_regs_respond` 仍可判讀）。
2. **HASH 時鐘**：嘗試設定 `RCC_AHB2ENR` bit17（L4A6 的 `HASHEN`，
   L496 header 未定義），讀回看該 bit 黏不黏得住。
3. **HASH 暫存器讀寫**：讀 `HASH_CR`（`0x50060400`）/ `HASH_SR`
   （`0x50060424`）初始值；寫入 `DATATYPE=8-bit | ALGO=SHA256`
   後讀回，遮罩比對寫入是否生效。
4. **SHA256 實算**：`INIT` → `NBLW=24` → `DIN=0x00636261`（"abc"，
   8-bit 模式 byte-swap）→ `DCAL` → 等 `DCIS`（有 timeout）→
   讀 `HR[0..4]` + `HASH_DIGEST HR[5..7]`（`0x50060710`），
   byte-reverse 後與已知摘要比對：
   `SHA256("abc") = ba7816bf 8f01cfea 414140de 5dae2223
                     b00361a3 96177a9c b410ff61 f20015ad`
5. **SHA1 實算**（可選，`HASH_TEST_ENABLE_SHA1` 預設開啟）：
   期望 `a9993e36 4706816a ba3e2571 7850c26c 9cd0d89d`。

存取不存在的周邊可能讀到 0、寫入被忽略，也可能觸發 BusFault。
程式會暫時開啟 BusFault 並關閉 write buffer（讓 fault 變成 precise），
預期內的 probe 存取若 fault，會記錄 `CFSR/BFAR/PC`、跳過該指令、
繼續後續階段，不會卡死在 fault handler 裡。非預期的 fault 會記錄
`g_hash_unexpected_fault=1` 後停在 handler，除錯器一看就知道。

## 怎麼加進專案

> ⚠️ 先備份。**不要直接在正式 BL 上測**，請用測試專案、或 AP 的
> 測試模式，確認沒問題再決定要不要動 BL。

### 方法 A：塞進現有專案（建議）

1. 把 `hash_silicon_test.c` / `hash_silicon_test.h` 複製到測試專案
   （例如 AP 專案的 `Core/Src` / `Core/Inc`），在 CubeIDE 裡確認
   `.c` 有被編譯（在 Source 列表裡）。
2. 在 `main.c` 的 USER CODE 區呼叫：
   ```c
   #include "hash_silicon_test.h"
   /* ... 系統時鐘設定完成後 ... */
   HashSiliconTest_Run();
   for (;;) { }   /* 或下中斷點在這行，看 g_hash_* 變數 */
   ```
3. **BusFault handler 衝突**：本程式預設提供 `BusFault_Handler`。
   若專案的 `stm32l4xx_it.c` 已有同名函式，連結會報 duplicate symbol，
   請擇一處理：
   - （建議）測試期間註解掉 `it.c` 裡的 `BusFault_Handler`，用本程式的；或
   - 編譯定義 `HASH_TEST_PROVIDE_BUSFAULT_HANDLER=0`，並自行把 `it.c`
     的 handler 改成攔截邏輯。注意：若不改 `it.c` 又關掉本程式的
     handler，存取不存在的周邊一旦 fault，程式會卡在 `it.c` 的
     `while(1)`，測試進行不下去。

### 方法 B：standalone main 範例

編譯定義 `HASH_TEST_STANDALONE_MAIN`，程式會提供 `main()` 自動呼叫
`HashSiliconTest_Run()` 後無限迴圈。注意：仍需要專案的 startup /
linker script，這不是裸機映像；若專案已有 `main()`，不要定義這個 macro。

## 燒錄後看哪些變數

在 CubeIDE 除錯器用 Live Expressions / Watch 加入以下變數，
等 `g_hash_test_done == 1` 後判讀（或在 `HashSiliconTest_Run()`
回傳後下中斷點）：

| 變數 | 意義 |
|---|---|
| `g_hash_present_verdict` | **結論**，見下方對照表 |
| `g_hash_test_stage` | 進度：6 = DONE，7 = 非預期 fault 停住 |
| `g_hash_test_done` | 1 = 已跑完 |
| `g_rng_ok` / `g_rng_regs_respond` | 對照組 RNG 是否正常 |
| `g_rng_cr_before` / `g_rng_cr_after_write` / `g_rng_sr` / `g_rng_dr_first` / `g_rng_dr_second` | RNG 原始值 |
| `g_hash_rcc_ahb2enr_before` / `g_hash_rcc_ahb2enr_after` | HASHEN 寫入前後的 RCC 值 |
| `g_hash_clock_bit_sticks` | 1 = HASHEN bit17 讀回為 1 |
| `g_hash_cr_before` / `g_hash_sr_before` | HASH_CR / SR 初始值 |
| `g_hash_cr_written` / `g_hash_cr_after_write` / `g_hash_cr_write_sticks` | CR 寫入值 / 讀回值 / 是否生效 |
| `g_hash_sr` | 最後一次 HASH_SR（bit1 = DCIS，bit3 = BUSY） |
| `g_hash_digest[0..7]` | SHA256 摘要（byte-reverse 後，可直接與已知值比對） |
| `g_hash_digest_raw[0..7]` | HR 原始值 |
| `g_hash_sha256_match` / `g_hash_sha256_dcis_timeout` / `g_hash_sha256_wait_loops` | SHA256 是否正確 / 是否超時 / 等待迴圈數 |
| `g_hash_sha1_digest[0..4]` / `g_hash_sha1_match` / `g_hash_sha1_dcis_timeout` | SHA1 結果 |
| `g_hash_fault_count` / `g_hash_fault_last_bfar` / `g_hash_fault_last_cfsr` / `g_hash_fault_last_pc` / `g_hash_fault_last_stage` | BusFault 紀錄 |
| `g_hash_unexpected_fault` | 1 = 非預期 fault，程式停在 handler |

## verdict 對照表

| `g_hash_present_verdict` | 意義 | 下一步 |
|---|---|---|
| 0 | 未測 / 還沒跑完 | 確認 `HashSiliconTest_Run()` 有被呼叫、`g_hash_test_done` |
| 1 | **暫存器無回應**：存取 fault、或 HASHEN 黏不住且 CR 寫入不生效、或 CR/SR 全為 0 且等不到 DCIS | 晶片沒有可用的 HASH，維持 BL 軟體 SHA256，不要換 |
| 2 | 暫存器有回應，但摘要錯誤或 DCIS timeout | 先把原始數字回報，不要只看 verdict；可能是餵法/時鐘問題，也可能是周邊被部分關閉，需再查 |
| 3 | **SHA256("abc") 正確**，HASH 真的存在且可用 | 見下方「若 HASH 真的存在」 |

注意：`g_hash_clock_bit_sticks=1` 單獨一項不算證據（保留 bit 在某些
晶片上可能讀回 1）；要以 CR 寫入生效 + 摘要正確為準。

## 若 HASH 真的存在（verdict = 3）

不要直接把 BL 的軟體 SHA256 換掉，至少要先：

1. 用更大的輸入（例如 413.5 KB AP 映像、跨多個 64-byte block、
   非 4 倍數長度）重測，確認多 block 與尾段處理正確。
2. 確認 HAL 層怎麼接：L496 的 header/HAL 沒有 HASH 定義，
   要嘛自己寫暫存器驅動（比照本程式的餵法，含 DMA 或 polling、
   timeout、IWDG 餵狗），要嘛改用 L4A6 的 header 定義並承擔
   ST 不支援的風險。Class B 認證文件也要能交代這顆周邊的來源。
3. 量測硬體 SHA256 對 413.5 KB 的實際時間，與軟體版估算
   80–160 ms（80 MHz）比較，確認真的有幫助再換。
4. 保留軟體 SHA256 當 fallback / 交叉比對，直到實機長期驗證完成。

## 若 HASH 不存在（verdict = 1，預期結果）

維持現狀：BL 用軟體 SHA256（`BL_VerifyApSha256()`），
不要把 HASH 相關程式碼留在正式專案裡。本測試程式只留作紀錄，
或從專案移除，避免 CubeMX 重新產生時被洗掉/混淆。

## 本機編譯驗證（2026-12-11）

- CubeIDE 2.3.0 內建 GNU Tools for STM32 14.3.rel1（gcc 14.3.1）：
  `-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
   -DSTM32L496xx -Wall -Wextra -Werror`，`-O0` / `-O2` 皆編譯通過。
- Arm GNU Toolchain 13.3.Rel1：同上，`-O0` / `-O2` 皆通過。
- Standalone 連結測試（最小 linker script + nosys specs）通過：
  text 1880、data 0、bss 236。
- 尚未實機驗證；本機結果不代表晶片有 HASH，實機數字才是證據。

## 實機跑完請回報這些數字

```
g_hash_present_verdict =
g_hash_test_stage / g_hash_test_done =
g_rng_ok / g_rng_regs_respond / g_rng_sr =
g_rng_dr_first / g_rng_dr_second =
g_hash_rcc_ahb2enr_before / after =
g_hash_clock_bit_sticks =
g_hash_cr_before / g_hash_sr_before =
g_hash_cr_written / g_hash_cr_after_write / g_hash_cr_write_sticks =
g_hash_sr =
g_hash_digest[0..7] =
g_hash_sha256_match / g_hash_sha256_dcis_timeout / g_hash_sha256_wait_loops =
g_hash_sha1_digest[0..4] / g_hash_sha1_match =
g_hash_fault_count / g_hash_fault_last_bfar / g_hash_fault_last_cfsr =
MCU 型號 / 封裝 / SYSCLK / 是否開 HSI48 =
```
