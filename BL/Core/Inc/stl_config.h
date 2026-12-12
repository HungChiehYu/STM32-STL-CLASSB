/* stl_config.h — Bootloader (BL) STL configuration, STM32L496RG
 *
 * 專案：L496RG dual-bank，BL 96 KB @0x08000000，AP 512 B header @0x08018000
 *      + code @0x08018200，Bank 2 為 OTA（含 SPEC 保留區）。
 * 依據：UM3166 Rev 2（X-CUBE-CLASSB-L4 STL V4.0.1）、SPEC FLASH LAYOUT。
 * 詳見 L496RG_ClassB/CLASSB_INTEGRATION_REPORT.md §2-§4。
 *
 * 注意：ROM_START / ROM_END 兩專案共用（Bank 1），不可各自改。
 *      STL_ENABLE_IT 未定義（關閉），STL_SW_CRC 未定義（硬體 CRC）。
 *      STL_DISABLE_RAM_BCKUP_BUF 未定義（backup buffer 啟用，32 B）。
*/
#ifndef STL_CONFIG_H
#define STL_CONFIG_H

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 時鐘：BL 為 80 MHz（HSE 8 MHz、PLLN=20、PLLR DIV2、LATENCY_4）。  */
/* STL 效能數據（UM3166 §4.2）以 80 MHz 為基準，BL 適用。            */
/* ------------------------------------------------------------------ */
#define STL_SYSCLK_HZ           (80000000UL)
#define STL_LSI_HZ              (32000UL)

/* ------------------------------------------------------------------ */
/* Flash ROM 範圍（共用）：Bank 1 全段。                               */
/* CRC_START = ROM_END - 4*(ROM_END+1-ROM_START)/1024 + 1 = 0x0807F800 */
/* CRC 區 0x0807F800-0x0807FFFF（2048 B）。                           */
/*   BL section 0-95   -> slot 0x0807F800-0x0807F97F（384 B）          */
/*   AP section 96-511 -> slot 0x0807F980-0x0807FFFF（1664 B）         */
/* Bank 2 絕對不在 ROM 範圍內（SPEC：Rollback / SEC AUDIT / CANopen   */
/* NVM / DATA FLASH / OTA App 都在 Bank 2）。                         */
/* ------------------------------------------------------------------ */
#define STL_ROM_START_ADDR      (0x08000000UL)
#define STL_ROM_END_ADDR        (0x0807FFFFUL)
#define STL_CRC_START_ADDR      (0x0807F800UL)

#define STL_FLASH_SECTION_SIZE  (1024U)
#define STL_RAM_SECTION_SIZE    (128U)
#define STL_RAM_BLOCK_SIZE      (16U)

/* BL 自身程式區：起點為 section 開頭；終點用 linker 符號 _edata_load+3
（flash 內容最後一個 byte，ST 範例作法）。 */
#define STL_BL_FLASH_START      (0x08000000UL)
extern void *_edata_load;   /* linker script 提供 */
#define STL_BL_FLASH_END        ((uint32_t)&_edata_load + 3U)

/* AP 程式區：含 512 B header（0x08018000-0x080181FF）與 code。
終點由 AP PTE header 的 fwSize（header+76，script 為準）算出，
上限為 0x0807F7FF（CRC 區之前最後一個 byte）。
AP FW 起始位置為 0x08018200（code），0x08018000 是 512 B header，
不是向量表（見 main.c BL_JumpToApplication）。 */
#define STL_AP_FLASH_START      (0x08018000UL)
#define STL_AP_FLASH_END_MAX    (0x0807F7FFUL)
#define STL_AP_CODE_START       (0x08018200UL)

/* AP PTE header（SPEC FLASH LAYOUT：custom_header 64 B + PTE 448 B）。
PTE 欄位相對於 header 起點 +64：MAGIC +0、CRC32 +4、VERSION +8、
LENGTH（fw_size）+12、FW Start Addr +16、security counter +84、
sig_algo +88、SHA256 +92（32 B）、Signature +124（64 B）
（此三欄位本階段未使用、填 0，未來 SHA256/ECDSA 階段再啟用；
佈局保留不變）。
定案（2026-12-10，使用者確認，見報告 §3.5）：LENGTH 以
patch_ap_header.ps1 為準，fw_size 在 header+76（PTE+12），
version 在 header+72（PTE+8，僅顯示）。SPEC PTE 表把 LENGTH /
VERSION 寫反了，以 script 為準。雙候選防禦邏輯已移除。
fwSize 語意 script 與 SPEC 一致（script：fwSize = max PT_LOAD end -
  0x08018200，空隙補 0xFF）。
MAGIC 值為 "APPH"（0x41505048），patch_ap_header.ps1 強制檢查。 */
#define STL_AP_HEADER_ADDR      (0x08018000UL)
#define STL_AP_HDR_PTE_OFF      (64U)
#define STL_AP_HDR_MAGIC_OFF    (STL_AP_HDR_PTE_OFF + 0U)
#define STL_AP_HDR_MAGIC_APPH   (0x41505048UL)  /* "APPH"，script 強制檢查 */
#define STL_AP_HDR_CRC32_OFF    (STL_AP_HDR_PTE_OFF + 4U)
#define STL_AP_HDR_VERSION_OFF  (STL_AP_HDR_PTE_OFF + 8U)   /* +72，僅顯示 */
#define STL_AP_HDR_LENGTH_OFF   (STL_AP_HDR_PTE_OFF + 12U)  /* +76，fw_size */
#define STL_AP_HDR_FWSTART_OFF  (STL_AP_HDR_PTE_OFF + 16U)
#define STL_AP_HDR_SECCNT_OFF   (STL_AP_HDR_PTE_OFF + 84U)  /* +148，本階段不檢查 */
/* 以下 sig_algo/SHA256 偏移僅為 header 佈局定義，本階段 BL 不檢查；
   bl_stl_crc_gen（未來 OTA 階段，未接線）仍引用，見該模組註解。 */
#define STL_AP_HDR_SIGALGO_OFF  (STL_AP_HDR_PTE_OFF + 88U)
#define STL_AP_HDR_SHA256_OFF   (STL_AP_HDR_PTE_OFF + 92U)
#define STL_AP_HDR_SHA256_ADDR  (STL_AP_HEADER_ADDR + STL_AP_HDR_SHA256_OFF)
#define STL_AP_HDR_SHA256_LEN   (32U)
#define STL_AP_SIGALGO_ECDSA_SHA256 (1U)

/* ------------------------------------------------------------------ */
/* LENGTH 單一來源（定案，2026-12-10，使用者確認，見報告 §3.5）：     */
/*   fw_size 在 header+76（PTE+12），version 在 header+72（PTE+8）。   */
/*   SPEC PTE 表把 LENGTH / VERSION 寫反了，以 script 為準。           */
/*   雙候選防禦邏輯（AP_ResolveLength 等）已移除，見 ap_header.h。     */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* RAM：SRAM1 256 KB（0x20000000-0x2003FFFF）、SRAM2/RAM2 64 KB        */
/* （0x10000000-0x1000FFFF）。                                        */
/*   - 32 B backup buffer 在 0x20000000-0x2000001F（linker             */
/*     backup_buffer_section），測試起點 0x20000020。                 */
/*   - RAM2 的 BMS noinit 256 B 在 0x10000000-0x100000FF，絕對排除。  */
/*   - subset 起點須 32-bit 對齊，大小為 32 B 的倍數（UM3166 §4.1.4）。*/
/* ------------------------------------------------------------------ */
#define STL_RAM_BACKUP_BUF_SIZE (32U)
#define STL_RAM1_TEST_START     (0x20000020UL)
#define STL_RAM1_TEST_END       (0x2003FFFFUL)
#define STL_RAM2_TEST_START     (0x10000100UL)   /* 跳過 BMS noinit 256 B */
#define STL_RAM2_TEST_END       (0x1000FFDFUL)   /* 尾端 32 B 保留給故障鎖存，見下 */
#define STL_BMS_NOINIT_START    (0x10000000UL)
#define STL_BMS_NOINIT_END      (0x100000FFUL)   /* g_bms_record[256] */

/* ------------------------------------------------------------------ */
/* 時鐘交叉量測（TIM16 + LSI，ST 範例作法）：SYSCLK 與 LSI 比對，      */
/* 視窗 +-25%（UM3166 範例；待依 LSI 全溫容差推導，見 STL_CLK_MEAS_TIMEOUT_MS 註解）。連續兩次量測至少間隔 8 個 LSI 週期。     */
/* ------------------------------------------------------------------ */
#define STL_CLK_LIMIT_HIGH(fcy) ((uint32_t)(((fcy) / STL_LSI_HZ) * 8u * 5u) / 4u)
#define STL_CLK_LIMIT_LOW(fcy)  ((uint32_t)(((fcy) / STL_LSI_HZ) * 8u * 3u) / 4u)

/* BL 開機全測採 one-shot（NumSectionsAtomic = UINT32_MAX），一次測完。 */
#define STL_FULL_TEST_ATOMIC    (0xFFFFFFFFUL)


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

#endif /* STL_CONFIG_H */
