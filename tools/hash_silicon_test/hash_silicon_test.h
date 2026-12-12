/*
 * hash_silicon_test.h
 *
 * STM32L496RG 實機暫存器直測：晶片到底有沒有可用的硬體 HASH？
 *
 * 背景：
 *   - stm32l496xx.h 沒有 HASH_TypeDef / HASH_BASE，RCC_AHB2ENR 也沒有
 *     HASHEN / AESEN 定義（只有 RNGEN bit18）。
 *   - stm32l4a6xx.h（對照組）有完整的 HASH 定義。
 *   - CubeMX 6.19.0 能在 L496RGTx 上勾選 HASH 並產生程式碼，但產生的
 *     程式碼編不過（HASH_HandleTypeDef 未定義），HAL hash 模組在 L496
 *     下編譯成 0 個函式。這只證明 HAL / header 層沒有 HASH，還不能
 *     100% 證明晶片裡的暫存器不存在。
 *   - 本程式繞過 HAL，依 L4A6 的暫存器位址直接讀寫 HASH 周邊，
 *     並用 L496 確實有的 RNG 當對照組，確認測試方法本身沒問題。
 *
 * 用法（詳見同目錄 README.md）：
 *   1. 把 hash_silicon_test.c / .h 加入一個「測試用」專案（不要直接
 *      用正式 BL），或定義 HASH_TEST_STANDALONE_MAIN 用內建的 main 範例。
 *   2. 燒錄、執行 HashSiliconTest_Run()（standalone main 會自動呼叫）。
 *   3. 在除錯器（Live Expressions / Watch）看 g_hash_* 全域變數，
 *      特別是 g_hash_present_verdict。
 *
 * 注意：本檔案不依賴 HAL_HASH，也不 include stm32l4xx_hal_hash.h，
 *       所有周邊存取都是直接位址存取，所以在 L496 專案裡也編得過。
 */

#ifndef HASH_SILICON_TEST_H
#define HASH_SILICON_TEST_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* 測試階段（g_hash_test_stage）                                        */
/* ------------------------------------------------------------------ */
typedef enum {
    HASH_TEST_STAGE_NOT_STARTED   = 0,
    HASH_TEST_STAGE_RNG_CONTROL   = 1,  /* 對照組 RNG                     */
    HASH_TEST_STAGE_HASH_CLOCK    = 2,  /* RCC_AHB2ENR HASHEN bit17       */
    HASH_TEST_STAGE_HASH_REG_RW   = 3,  /* HASH_CR / HASH_SR 讀寫         */
    HASH_TEST_STAGE_SHA256        = 4,  /* SHA256("abc") 實算             */
    HASH_TEST_STAGE_SHA1          = 5,  /* SHA1("abc") 實算（可選）       */
    HASH_TEST_STAGE_DONE          = 6,
    HASH_TEST_STAGE_UNEXPECTED_FAULT = 7
} HashTestStage_t;

/* ------------------------------------------------------------------ */
/* 結論（g_hash_present_verdict）                                       */
/* ------------------------------------------------------------------ */
typedef enum {
    HASH_VERDICT_NOT_TESTED       = 0,  /* 尚未測 / 還沒跑完              */
    HASH_VERDICT_NO_RESPONSE      = 1,  /* 暫存器無回應：存取 fault、或
                                           HASHEN 黏不住且 CR 寫入不生效、
                                           或 CR/SR 全為 0 且等不到 DCIS  */
    HASH_VERDICT_RESPONDS_WRONG   = 2,  /* 暫存器有回應，但摘要錯誤或
                                           DCIS timeout（需再查餵法/時鐘） */
    HASH_VERDICT_SHA256_OK        = 3   /* SHA256("abc") 正確，
                                           HASH 真的存在且可用            */
} HashPresentVerdict_t;

/* ------------------------------------------------------------------ */
/* 結果全域變數（volatile，除錯器直接看）                               */
/* ------------------------------------------------------------------ */

/* 進度與結論 */
extern volatile uint32_t g_hash_test_stage;          /* HashTestStage_t      */
extern volatile uint32_t g_hash_present_verdict;     /* HashPresentVerdict_t */
extern volatile uint32_t g_hash_test_done;           /* 1 = Run() 已跑完     */

/* 對照組 RNG（L496 確實有 RNG；若這組都不對，先懷疑測試方法/時鐘） */
extern volatile uint32_t g_rng_ok;                   /* 1 = RNG 暫存器有回應
                                                        且 DRDY 後讀到資料   */
extern volatile uint32_t g_rng_regs_respond;         /* 1 = CR 寫入黏得住    */
extern volatile uint32_t g_rng_cr_before;
extern volatile uint32_t g_rng_cr_after_write;
extern volatile uint32_t g_rng_sr;                   /* 最後一次讀到的 RNG_SR */
extern volatile uint32_t g_rng_dr_first;
extern volatile uint32_t g_rng_dr_second;
extern volatile uint32_t g_rng_fault;                /* 存取 RNG 時 fault 次數 */

/* HASH 時鐘（RCC_AHB2ENR bit17 = L4A6 的 HASHEN，L496 header 未定義） */
extern volatile uint32_t g_hash_rcc_ahb2enr_before;
extern volatile uint32_t g_hash_rcc_ahb2enr_after;   /* 寫入 HASHEN 後讀回   */
extern volatile uint32_t g_hash_clock_bit_sticks;    /* 1 = bit17 讀回為 1   */

/* HASH 暫存器讀寫 */
extern volatile uint32_t g_hash_cr_before;
extern volatile uint32_t g_hash_cr_written;          /* 我們寫入 CR 的值     */
extern volatile uint32_t g_hash_cr_after_write;      /* 寫入後讀回的值       */
extern volatile uint32_t g_hash_cr_write_sticks;     /* 1 = DATATYPE/ALGO
                                                        寫入生效（遮罩比對） */
extern volatile uint32_t g_hash_sr;                  /* 最後一次讀到的 HASH_SR */
extern volatile uint32_t g_hash_sr_before;

/* SHA256("abc") 實算 */
extern volatile uint32_t g_hash_digest_raw[8];       /* HR[0..7] 原始值      */
extern volatile uint32_t g_hash_digest[8];           /* byte-reverse 後，
                                                        與已知摘要逐字比對用 */
extern volatile uint32_t g_hash_sha256_match;        /* 1 = 與已知摘要一致   */
extern volatile uint32_t g_hash_sha256_dcis_timeout; /* 1 = 等 DCIS 超時     */
extern volatile uint32_t g_hash_sha256_wait_loops;   /* 等 DCIS 的迴圈次數   */

/* SHA1("abc") 實算（可選，HASH_TEST_ENABLE_SHA1，預設開啟） */
extern volatile uint32_t g_hash_sha1_digest_raw[5];
extern volatile uint32_t g_hash_sha1_digest[5];
extern volatile uint32_t g_hash_sha1_match;
extern volatile uint32_t g_hash_sha1_dcis_timeout;

/* BusFault 紀錄（存取不存在的周邊可能 fault，也可能讀到 0） */
extern volatile uint32_t g_hash_fault_count;         /* 已攔截並跳過的 fault */
extern volatile uint32_t g_hash_fault_last_bfar;     /* 最後一次 fault 位址
                                                        （BFARVALID 時才有效）*/
extern volatile uint32_t g_hash_fault_last_cfsr;     /* 最後一次的 SCB->CFSR */
extern volatile uint32_t g_hash_fault_last_pc;       /* fault 發生時的 PC    */
extern volatile uint32_t g_hash_fault_last_stage;    /* fault 時的 stage     */
extern volatile uint32_t g_hash_unexpected_fault;    /* 1 = 非預期 fault，
                                                        程式停在 handler 內  */

/*
 * 入口函式：依序跑 RNG 對照組 -> HASH 時鐘 -> 暫存器讀寫 ->
 * SHA256 -> SHA1，結果寫入上面的全域變數，並回傳 verdict。
 *
 * - 會暫時開啟 BusFault（SCB->SHCSR BUSFAULTENA）並關閉 write buffer
 *   （ACTLR DISDEFWBUF，讓 fault 變成 precise、PC 可靠），結束時還原。
 * - 會設定 RCC_AHB2ENR 的 RNGEN / HASHEN bit，結束時還原成進入前的值。
 * - 全部等待都有 timeout，不會無限等。
 * - 不要在正式 BL 的開機流程裡直接呼叫；請用測試專案或 AP 測試模式。
 */
uint32_t HashSiliconTest_Run(void);

#ifdef __cplusplus
}
#endif

#endif /* HASH_SILICON_TEST_H */
