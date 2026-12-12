/* stl_config.h — Application (AP) STL configuration, STM32L496RG
 *
 * 專案：L496RG dual-bank，BL 96 KB @0x08000000，AP 512 B header @0x08018000
 * + code @0x08018200（linker FLASH 長度 0x67600，尾端 0x0807F800），
 * Bank 2 為 OTA（含 SPEC 保留區）。
 * 依據：UM3166 Rev 2（X-CUBE-CLASSB-L4 STL V4.0.1）、SPEC FLASH LAYOUT。
 * 詳見 L496RG_ClassB/CLASSB_INTEGRATION_REPORT.md §2-§4。
 *
 * 注意：ROM_START / ROM_END 兩專案共用（Bank 1），不可各自改。
 * STL_ENABLE_IT 未定義（關閉），STL_SW_CRC 未定義（硬體 CRC）。
 * STL_DISABLE_RAM_BCKUP_BUF 未定義（backup buffer 啟用，32 B）。
*/
#ifndef STL_CONFIG_H
#define STL_CONFIG_H

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 時鐘：AP 目前為 16 MHz（HSE 8 MHz、PLLN=8、PLLR DIV4、LATENCY_0）， */
/* 與 BL 的 80 MHz 不一致。此為.ioc / main.c 現況，整合時 */
/* 未更動。影響：STL 效能數據（UM3166 §4.2，80 MHz 基準）在 AP 會慢約 */
/* 5 倍（全 RAM 測試約 850 ms，見報告 §7）；時鐘交叉量測的期望值也以 */
/* 16 MHz 計算。若 AP 改為 80 MHz，須同步改.ioc、main.c 與下行。 */
/* ------------------------------------------------------------------ */
#define STL_SYSCLK_HZ (16000000UL) /* 待確認：見上 */
#define STL_LSI_HZ (32000UL)

/* ------------------------------------------------------------------ */
/* Flash ROM 範圍（共用）：Bank 1 全段。 */
/* CRC_START = ROM_END - 4*(ROM_END+1-ROM_START)/1024 + 1 = 0x0807F800 */
/* CRC 區 0x0807F800-0x0807FFFF（2048 B）。 */
/* BL section 0-95 -> slot 0x0807F800-0x0807F97F（384 B） */
/* AP section 96-511 -> slot 0x0807F980-0x0807FFFF（1664 B） */
/* Bank 2 絕對不在 ROM 範圍內（SPEC：Rollback / SEC AUDIT / CANopen */
/* NVM / DATA FLASH / OTA App 都在 Bank 2）。 */
/* ------------------------------------------------------------------ */
#define STL_ROM_START_ADDR (0x08000000UL)
#define STL_ROM_END_ADDR (0x0807FFFFUL)
#define STL_CRC_START_ADDR (0x0807F800UL)

#define STL_FLASH_SECTION_SIZE (1024U)
#define STL_RAM_SECTION_SIZE (128U)
#define STL_RAM_BLOCK_SIZE (16U)

/* AP 自身程式區：含 512 B header（0x08018000-0x080181FF）與 code。
終點用 linker 符號 _edata_load+3（flash 內容最後一個 byte，
ST 範例作法）。 */
#define STL_AP_FLASH_START (0x08018000UL)
extern void *_edata_load; /* linker script 提供 */
#define STL_AP_FLASH_END ((uint32_t)&_edata_load + 3U)
#define STL_AP_FLASH_END_MAX (0x0807F7FFUL) /* CRC 區之前最後一個 byte */

/* ------------------------------------------------------------------ */
/* RAM：SRAM1 256 KB（0x20000000-0x2003FFFF）、SRAM2/RAM2 64 KB */
/* （0x10000000-0x1000FFFF）。 */
/* - 32 B backup buffer 在 0x20000000-0x2000001F（linker */
/* backup_buffer_section），測試起點 0x20000020。 */
/* - RAM2 的 BMS noinit 256 B 在 0x10000000-0x100000FF，絕對排除。 */
/* - subset 起點須 32-bit 對齊，大小為 32 B 的倍數（UM3166 §4.1.4）。*/
/* ------------------------------------------------------------------ */
#define STL_RAM_BACKUP_BUF_SIZE (32U)
#define STL_RAM1_TEST_START (0x20000020UL)
#define STL_RAM1_TEST_END (0x2003FFFFUL)
#define STL_RAM2_TEST_START (0x10000100UL) /* 跳過 BMS noinit 256 B */
#define STL_RAM2_TEST_END (0x1000FFDFUL) /* 尾端 32 B 保留給故障鎖存，見下 */
#define STL_BMS_NOINIT_START (0x10000000UL)
#define STL_BMS_NOINIT_END (0x100000FFUL) /* g_bms_record[256] */

/* 週期性分段測試（runtime）：Flash 每次 4 個 section（4 KB），
RAM 每次 1 個 section（128 B），RAM 視窗 8 個 section（1 KB）滑動。
以主迴圈 10 ms 為例：Flash 一輪約 414/4*10 ms ≈ 1.0 s；
RAM 一輪約 2557 個視窗 * 10 ms ≈ 26 s。 */
#define STL_RT_FLASH_ATOMIC (4U)
#define STL_RT_RAM_ATOMIC (1U)
#define STL_RT_RAM_WINDOW_SECTIONS (8U)

/* AP 開機全測採 one-shot（NumSectionsAtomic = UINT32_MAX），一次測完。 */
#define STL_FULL_TEST_ATOMIC (0xFFFFFFFFUL)

/* ------------------------------------------------------------------ */
/* 時鐘交叉量測（TIM16 + LSI，ST 範例作法）：SYSCLK 與 LSI 比對， */
/* 視窗 +-25%（UM3166 範例；待依 LSI 全溫容差推導，見 STL_CLK_MEAS_TIMEOUT_MS 註解）。連續兩次量測至少間隔 8 個 LSI 週期。 */
/* ------------------------------------------------------------------ */
#define STL_CLK_LIMIT_HIGH(fcy) ((uint32_t)(((fcy) / STL_LSI_HZ) * 8u * 5u) / 4u)
#define STL_CLK_LIMIT_LOW(fcy) ((uint32_t)(((fcy) / STL_LSI_HZ) * 8u * 3u) / 4u)


/* ------------------------------------------------------------------ */
/* 故障鎖存保留區（R-12）：RAM2 尾端 32 B（0x1000FFE0-0x1000FFFF），   */
/* BL/AP 共用同一位址、皆排除於 STL RAM 測試（RAM2_TEST_END 已縮至   */
/* 0x1000FFDF；子集大小 65248 B 仍為 32 B 倍數，滑動視窗尾窗 736 B）。*/
/* 不使用 g_bms_record[256]（不可污染 BMS 保留區），也不新增 .noinit  */
/* 變數（.noinit_bms_sram ASSERT 上限即 256 B）。整合修正已在 BL/AP   */
/* linker 加具名保留：RAM2 可用 LENGTH 縮為 0xFFE0，尾端 32 B 為     */
/* FAULT_LATCH 區 + .fault_latch_reserve (NOLOAD) + ASSERT（位址/大小 */
/* /不與 BMS noinit 重疊），一般/orphan section 無法配置進此區。       */
/* startup 不初始化它，故可跨 IWDG/軟重設保存（斷電不保存，未實機）。 */
/* 內容格式見 stl_app.c 的 STL_FaultLatch_t（magic + 反碼 + checksum，*/
/* 上電亂數值不會被誤認為有效故障紀錄）。                              */
/* ------------------------------------------------------------------ */
#define STL_FAULT_LATCH_ADDR    (0x1000FFE0UL)
#define STL_FAULT_LATCH_SIZE    (32U)

/* ------------------------------------------------------------------ */
/* 時鐘交叉量測逾時（R-04/R-17）：ICPSC_DIV8 每 8 個 LSI 週期捕捉一次，*/
/* LSI 名義 32 kHz 時約 250 us 置位一次 flag（非舊註解的 62.5 ms）。   */
/* 逾時取 10 ms（約名義值的 40 倍）作為「LSI 未振盪/TIM16 設定錯誤/   */
/* 中斷被遮蔽」的偵測上限，遠小於 IWDG 約 4.1 s。LSI 全溫容差尚未對   */
/* datasheet 推導（待確認），此值與下方 +-25% 判定窗皆為可設定值，    */
/* 不得宣稱為已依 fLSI min/max 推導合格；推導完成後須同步修訂。       */
/* ------------------------------------------------------------------ */
#define STL_CLK_MEAS_TIMEOUT_MS (10U)

/* ------------------------------------------------------------------ */
/* Runtime 排程與診斷間隔（R-11）：主迴圈以 HAL_GetTick（SysTick 1 ms）*/
/* 每 STL_RT_STEP_PERIOD_MS 執行一次 STL_RunStep。10 ms 沿用原文件假設，*/
/* 僅為可設定工程值：FTTI 尚未由使用者/安全分析定案，不得宣稱診斷     */
/* 間隔合格。定案時須以 FTTI 反推：Flash 一輪步數約 (AP sections/4)、  */
/* RAM 一輪步數約 2557 步（視窗數，含跳窗），間隔 = 步數 x 週期，     */
/* 兩者皆須小於 FTTI，否則須加大 atomic 步進或縮短週期。              */
/* 時鐘測試未就緒時 defer（NOT_TESTED）而非 FailSafe；但連續無新量測  */
/* 超過 STL_CLK_MAX_DEFER_MS 即 FailSafe。此上限同為待 FTTI 定案的     */
/* 可設定值（預設 1000 ms 僅防無限 defer，不代表合格）。              */
/* ------------------------------------------------------------------ */
#define STL_RT_STEP_PERIOD_MS   (10U)
#define STL_CLK_MAX_DEFER_MS    (1000U)

/* ------------------------------------------------------------------ */
/* RAM 滑動視窗 DMA/共享緩衝區排除表（R-10）：                          */
/* 目前無 ADC DMA 啟動（無 HAL_ADC_Start_DMA），排除表預設為空，行為   */
/* 與原設計相同。接線要求（啟動任何 DMA 前必須完成，缺一不可）：       */
/*   1. DMA buffer 須以 linker section 固定位址（linker 另案配合），    */
/*      不得靠 .bss 排列猜測位址；buffer 不得落在 backup buffer、      */
/*      BMS noinit 或故障鎖存保留區。                                  */
/*   2. 啟動 DMA 前呼叫 STL_RegisterRamExclusion(start, end) 登記      */
/*      buffer 的 [start, end]（inclusive）；登記失敗（回傳 0）時      */
/*      不得啟動該 DMA。                                               */
/*   3. RunStep 會跳過與排除區重疊的整個 1 KB 視窗並計入               */
/*      g_stl_ram_skipped_windows/bytes：被跳過視窗是診斷覆蓋缺口，    */
/*      須在安全分析中記錄，不得宣稱該區已測。SMBus/CAN 等 ISR/DMA     */
/*      共享 buffer 同理須登記。                                       */
/*   4. 若 buffer 必須被測，只能改採「暫停 DMA -> 測 -> 恢復」的成對   */
/*      機制並另行審查，本表不提供該路徑。                              */
/* 上限為可設定值；預設不寫死任何未定案的 DMA buffer 位址。             */
/* ------------------------------------------------------------------ */
#define STL_RAM_EXCLUSION_MAX   (4U)
typedef struct
{
  uint32_t start; /* inclusive */
  uint32_t end;   /* inclusive */
} STL_RamExclusion_t;

#endif /* STL_CONFIG_H */
