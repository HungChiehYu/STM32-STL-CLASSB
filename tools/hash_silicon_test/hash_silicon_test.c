/*
 * hash_silicon_test.c
 *
 * STM32L496RG 實機暫存器直測：晶片到底有沒有可用的硬體 HASH？
 * 說明與用法見 hash_silicon_test.h 與同目錄 README.md。
 *
 * 暫存器位址來源：stm32l4a6xx.h（L4A6 有 HASH，L496 沒有定義）。
 *   AHB2PERIPH_BASE = 0x48000000
 *   AES_BASE        = 0x50060000
 *   HASH_BASE       = 0x50060400   (AHB2 + 0x08060400)
 *   HASH_DIGEST     = 0x50060710   (HR[5..7] 在這裡)
 *   RNG_BASE        = 0x50060800   (L496 也有)
 *   RCC_BASE        = 0x40021000, AHB2ENR offset 0x4C
 *
 * HASH_CR bits（L4A6 header / HAL 定義）：
 *   INIT bit2, DMAE bit3, DATATYPE bits5:4
 *     (00=32-bit, 01=16-bit, 10=8-bit, 11=1-bit)
 *   MODE bit6 (0=HASH, 1=HMAC)
 *   ALGO bit7 + bit18：SHA1=00, MD5=bit7, SHA224=bit18, SHA256=bit7+bit18
 *     （HAL: HASH_ALGOSELECTION_SHA1=0, _MD5=HASH_CR_ALGO_0,
 *            _SHA224=HASH_CR_ALGO_1, _SHA256=HASH_CR_ALGO）
 *   NBW bits11:8（唯讀狀態）, DINNE bit12（唯讀）, MDMAT bit13, LKEY bit16
 * HASH_STR：NBLW bits4:0（最後一個 word 的有效 bit 數）, DCAL bit8
 * HASH_SR：DINIS bit0, DCIS bit1, DMAS bit2, BUSY bit3
 * RCC_AHB2ENR（L4A6）：AESEN bit16, HASHEN bit17, RNGEN bit18
 *   L496 header 只定義到 RNGEN，bit16/17 是未定義（保留）位。
 *
 * 餵資料順序比照 HAL（stm32l4xx_hal_hash.c）：
 *   CR 設 DATATYPE/ALGO -> CR 設 INIT -> STR 設 NBLW=8*(size%4)
 *   -> 寫 DIN -> STR 設 DCAL -> 等 SR.DCIS -> 讀 HR 並 byte-reverse。
 *   DATATYPE=8-bit 時周邊會 byte-swap，所以 "abc" 寫入 DIN 的值是
 *   小端組裝的 0x00636261，NBLW=24。
 */

#include "hash_silicon_test.h"

/* ------------------------------------------------------------------ */
/* 設定                                                                */
/* ------------------------------------------------------------------ */
#ifndef HASH_TEST_ENABLE_SHA1
#define HASH_TEST_ENABLE_SHA1        1
#endif

/* BusFault handler：預設提供。若專案的 stm32l4xx_it.c 已有強定義的
 * BusFault_Handler，會出現 duplicate symbol；請擇一：
 *   (a) 註解掉 it.c 裡的 BusFault_Handler（建議，測試期間用本檔的），或
 *   (b) 編譯時加 -DHASH_TEST_PROVIDE_BUSFAULT_HANDLER=0，並自行把
 *       it.c 的 handler 改成呼叫本檔的攔截邏輯（見 README）。
 * 注意：若用 (b) 又不改 it.c，存取不存在的周邊一旦 fault，程式會
 * 卡在 it.c 的 while(1) 裡，測試就進行不下去了。 */
#ifndef HASH_TEST_PROVIDE_BUSFAULT_HANDLER
#define HASH_TEST_PROVIDE_BUSFAULT_HANDLER 1
#endif

#define HASH_TEST_TIMEOUT_LOOPS      2000000UL

/* ------------------------------------------------------------------ */
/* 暫存器位址（直接存取，不依賴 HAL / CMSIS 的 HASH 定義）              */
/* ------------------------------------------------------------------ */
#define REG32(addr)                  (*(volatile uint32_t *)(addr))

#define RCC_AHB2ENR_ADDR             0x4002104CUL
#define RCC_AHB2ENR_AESEN            (1UL << 16)
#define RCC_AHB2ENR_HASHEN           (1UL << 17)
#define RCC_AHB2ENR_RNGEN            (1UL << 18)

#define RNG_BASE_ADDR                0x50060800UL
#define RNG_CR_ADDR                  (RNG_BASE_ADDR + 0x00UL)
#define RNG_SR_ADDR                  (RNG_BASE_ADDR + 0x04UL)
#define RNG_DR_ADDR                  (RNG_BASE_ADDR + 0x08UL)
#define RNG_CR_RNGEN                 (1UL << 2)
#define RNG_SR_DRDY                  (1UL << 0)
#define RNG_SR_CECS                  (1UL << 1)
#define RNG_SR_SECS                  (1UL << 2)
#define RNG_SR_CEIS                  (1UL << 5)
#define RNG_SR_SEIS                  (1UL << 6)

#define HASH_BASE_ADDR               0x50060400UL
#define HASH_CR_ADDR                 (HASH_BASE_ADDR + 0x00UL)
#define HASH_DIN_ADDR                (HASH_BASE_ADDR + 0x04UL)
#define HASH_STR_ADDR                (HASH_BASE_ADDR + 0x08UL)
#define HASH_HR_ADDR(i)              (HASH_BASE_ADDR + 0x0CUL + 4UL * (i))
#define HASH_IMR_ADDR                (HASH_BASE_ADDR + 0x20UL)
#define HASH_SR_ADDR                 (HASH_BASE_ADDR + 0x24UL)
#define HASH_DIGEST_HR_ADDR(i)       (0x50060710UL + 4UL * ((i) - 5UL))

#define HASH_CR_INIT                 (1UL << 2)
#define HASH_CR_DATATYPE_8B          (2UL << 4)   /* 10 = 8-bit, byte swap */
#define HASH_CR_DATATYPE_MASK        (3UL << 4)
#define HASH_CR_MODE_HMAC            (1UL << 6)
#define HASH_CR_ALGO_SHA1            0UL
#define HASH_CR_ALGO_MD5             (1UL << 7)
#define HASH_CR_ALGO_SHA224          (1UL << 18)
#define HASH_CR_ALGO_SHA256          ((1UL << 7) | (1UL << 18))
#define HASH_CR_ALGO_MASK            ((1UL << 7) | (1UL << 18))
#define HASH_CR_LKEY                 (1UL << 16)

#define HASH_STR_NBLW_MASK           0x1FUL
#define HASH_STR_DCAL                (1UL << 8)

#define HASH_SR_DINIS                (1UL << 0)
#define HASH_SR_DCIS                 (1UL << 1)
#define HASH_SR_BUSY                 (1UL << 3)

/* SCB / ACTLR（Cortex-M4 系統暫存器） */
#define SCB_SHCSR_ADDR               0xE000ED24UL
#define SCB_SHCSR_BUSFAULTENA        (1UL << 17)
#define SCB_CFSR_ADDR                0xE000ED28UL
#define SCB_BFAR_ADDR                0xE000ED38UL
#define SCB_CFSR_BFSR_MASK           0x0000FF00UL
#define SCB_CFSR_BFARVALID           (1UL << 15)
#define ACTLR_ADDR                   0xE000E008UL
#define ACTLR_DISDEFWBUF             (1UL << 1)

/* ------------------------------------------------------------------ */
/* 結果全域變數                                                        */
/* ------------------------------------------------------------------ */
volatile uint32_t g_hash_test_stage;
volatile uint32_t g_hash_present_verdict;
volatile uint32_t g_hash_test_done;

volatile uint32_t g_rng_ok;
volatile uint32_t g_rng_regs_respond;
volatile uint32_t g_rng_cr_before;
volatile uint32_t g_rng_cr_after_write;
volatile uint32_t g_rng_sr;
volatile uint32_t g_rng_dr_first;
volatile uint32_t g_rng_dr_second;
volatile uint32_t g_rng_fault;

volatile uint32_t g_hash_rcc_ahb2enr_before;
volatile uint32_t g_hash_rcc_ahb2enr_after;
volatile uint32_t g_hash_clock_bit_sticks;

volatile uint32_t g_hash_cr_before;
volatile uint32_t g_hash_cr_written;
volatile uint32_t g_hash_cr_after_write;
volatile uint32_t g_hash_cr_write_sticks;
volatile uint32_t g_hash_sr;
volatile uint32_t g_hash_sr_before;

volatile uint32_t g_hash_digest_raw[8];
volatile uint32_t g_hash_digest[8];
volatile uint32_t g_hash_sha256_match;
volatile uint32_t g_hash_sha256_dcis_timeout;
volatile uint32_t g_hash_sha256_wait_loops;

volatile uint32_t g_hash_sha1_digest_raw[5];
volatile uint32_t g_hash_sha1_digest[5];
volatile uint32_t g_hash_sha1_match;
volatile uint32_t g_hash_sha1_dcis_timeout;

volatile uint32_t g_hash_fault_count;
volatile uint32_t g_hash_fault_last_bfar;
volatile uint32_t g_hash_fault_last_cfsr;
volatile uint32_t g_hash_fault_last_pc;
volatile uint32_t g_hash_fault_last_stage;
volatile uint32_t g_hash_unexpected_fault;

/* 已知摘要："abc" */
static const uint32_t k_sha256_abc[8] = {
    0xBA7816BFUL, 0x8F01CFEAUL, 0x414140DEUL, 0x5DAE2223UL,
    0xB00361A3UL, 0x96177A9CUL, 0xB410FF61UL, 0xF20015ADUL
};
static const uint32_t k_sha1_abc[5] = {
    0xA9993E36UL, 0x4706816AUL, 0xBA3E2571UL, 0x7850C26CUL, 0x9CD0D89DUL
};

/* ------------------------------------------------------------------ */
/* BusFault 攔截                                                       */
/*                                                                     */
/* 存取不存在的周邊在 STM32 上通常是讀到 0 / 寫入被忽略，但也可能     */
/* 觸發 BusFault。測試期間把「預期內的 probe 存取」武裝起來：          */
/* fault 發生時記錄 CFSR/BFAR/PC，跳過 fault 的那道指令，回到         */
/* probe 函式並回報 fault，讓後續階段還能繼續、留下完整紀錄。         */
/* 非預期的 fault（armed=0）則記錄後停在 handler，除錯器一看就知道。   */
/* ------------------------------------------------------------------ */
static volatile uint32_t s_probe_armed;
static volatile uint32_t s_probe_faulted;

static void dsb_isb(void)
{
    __asm volatile ("dsb 0xF" ::: "memory");
    __asm volatile ("isb 0xF" ::: "memory");
}

/* 由 naked handler 呼叫，frame 為例外堆疊框：r0,r1,r2,r3,r12,lr,pc,xpsr */
void HashSiliconTest_BusFaultC(uint32_t *frame)
{
    uint32_t cfsr = REG32(SCB_CFSR_ADDR);
    uint32_t pc   = frame[6];

    g_hash_fault_last_cfsr  = cfsr;
    g_hash_fault_last_pc    = pc;
    g_hash_fault_last_stage = g_hash_test_stage;
    if ((cfsr & SCB_CFSR_BFARVALID) != 0U) {
        g_hash_fault_last_bfar = REG32(SCB_BFAR_ADDR);
    }

    /* 清除 BFSR（寫 1 清除），避免一返回又立刻 fault */
    REG32(SCB_CFSR_ADDR) = SCB_CFSR_BFSR_MASK;
    dsb_isb();

    if (s_probe_armed != 0U) {
        /* 跳過 fault 的指令：Thumb 32-bit 指令首半字為 11101/11110/11111 */
        uint16_t hw = *(volatile uint16_t *)(pc & ~1UL);
        uint32_t len = ((hw & 0xF800U) == 0xE800U ||
                        (hw & 0xF800U) == 0xF000U ||
                        (hw & 0xF800U) == 0xF800U) ? 4UL : 2UL;
        frame[6] = pc + len;
        s_probe_faulted = 1U;
        g_hash_fault_count++;
        return;
    }

    /* 非預期 fault：留下紀錄後停住，不要默默卡死看不出原因 */
    g_hash_unexpected_fault = 1U;
    g_hash_test_stage = HASH_TEST_STAGE_UNEXPECTED_FAULT;
    for (;;) {
        __asm volatile ("nop");
    }
}

#if HASH_TEST_PROVIDE_BUSFAULT_HANDLER
__attribute__((naked)) void BusFault_Handler(void)
{
    __asm volatile (
        "tst   lr, #4          \n"
        "ite   eq              \n"
        "mrseq r0, msp         \n"
        "mrsne r0, psp         \n"
        "b     HashSiliconTest_BusFaultC \n"
    );
}
#endif

/* ------------------------------------------------------------------ */
/* Probe 存取：回傳 0 = 正常，-1 = fault（值不可信）                    */
/* ------------------------------------------------------------------ */
static int probe_read32(uint32_t addr, uint32_t *out)
{
    s_probe_faulted = 0U;
    s_probe_armed = 1U;
    dsb_isb();
    *out = REG32(addr);          /* 可能 fault，handler 會跳過這道 load */
    dsb_isb();
    s_probe_armed = 0U;
    return (s_probe_faulted != 0U) ? -1 : 0;
}

static int probe_write32(uint32_t addr, uint32_t value)
{
    s_probe_faulted = 0U;
    s_probe_armed = 1U;
    dsb_isb();
    REG32(addr) = value;         /* 可能 fault，handler 會跳過這道 store */
    dsb_isb();                   /* DSB 確保 write fault 在 armed 期間爆發 */
    s_probe_armed = 0U;
    return (s_probe_faulted != 0U) ? -1 : 0;
}

static uint32_t byte_reverse32(uint32_t v)
{
    return ((v & 0x000000FFUL) << 24) | ((v & 0x0000FF00UL) << 8) |
           ((v & 0x00FF0000UL) >> 8)  | ((v & 0xFF000000UL) >> 24);
}

/* ------------------------------------------------------------------ */
/* 對照組：RNG（L496 確實有；證明測試方法與時鐘設定沒問題）             */
/* 注意：RNG 需要 48 MHz 時鐘（HSI48 或 PLLQ）。若專案沒開 48 MHz，    */
/* DRDY 可能永遠不來、SR 出現 CECS；這時 regs_respond 仍可判讀，       */
/* 但 g_rng_ok 會是 0，請先確認時鐘再懷疑測試方法。                    */
/* ------------------------------------------------------------------ */
static void test_rng_control(void)
{
    uint32_t v = 0U;
    uint32_t loops;

    g_hash_test_stage = HASH_TEST_STAGE_RNG_CONTROL;
    g_rng_fault = 0U;

    /* 開 RNG 時鐘 */
    v = REG32(RCC_AHB2ENR_ADDR);
    REG32(RCC_AHB2ENR_ADDR) = v | RCC_AHB2ENR_RNGEN;
    (void)REG32(RCC_AHB2ENR_ADDR);   /* dummy read，等時鐘穩定 */
    dsb_isb();

    if (probe_read32(RNG_CR_ADDR, &v) != 0) { g_rng_fault++; }
    g_rng_cr_before = v;

    if (probe_write32(RNG_CR_ADDR, RNG_CR_RNGEN) != 0) { g_rng_fault++; }
    v = 0U;
    if (probe_read32(RNG_CR_ADDR, &v) != 0) { g_rng_fault++; }
    g_rng_cr_after_write = v;
    g_rng_regs_respond = ((v & RNG_CR_RNGEN) != 0U) ? 1U : 0U;

    /* 等 DRDY（有 timeout） */
    g_rng_sr = 0U;
    for (loops = 0U; loops < HASH_TEST_TIMEOUT_LOOPS; loops++) {
        if (probe_read32(RNG_SR_ADDR, &v) != 0) { g_rng_fault++; break; }
        g_rng_sr = v;
        if ((v & RNG_SR_DRDY) != 0U) { break; }
        if ((v & (RNG_SR_CECS | RNG_SR_SECS)) != 0U) { break; }
    }

    if ((g_rng_sr & RNG_SR_DRDY) != 0U) {
        if (probe_read32(RNG_DR_ADDR, &v) != 0) { g_rng_fault++; }
        g_rng_dr_first = v;
        /* 再等下一個 DRDY，讀第二個值 */
        for (loops = 0U; loops < HASH_TEST_TIMEOUT_LOOPS; loops++) {
            if (probe_read32(RNG_SR_ADDR, &v) != 0) { g_rng_fault++; break; }
            g_rng_sr = v;
            if ((v & RNG_SR_DRDY) != 0U) { break; }
        }
        if (probe_read32(RNG_DR_ADDR, &v) != 0) { g_rng_fault++; }
        g_rng_dr_second = v;
    }

    g_rng_ok = (g_rng_regs_respond != 0U &&
                (g_rng_sr & RNG_SR_DRDY) != 0U &&
                g_rng_fault == 0U) ? 1U : 0U;
}

/* ------------------------------------------------------------------ */
/* HASH 實算（SHA256 或 SHA1，輸入固定為 "abc"）                        */
/* 回傳 0 = 摘要正確，1 = DCIS timeout，2 = 摘要錯誤，3 = 存取 fault   */
/* ------------------------------------------------------------------ */
static int hash_compute_abc(uint32_t algo_bits, int is_sha256)
{
    uint32_t v = 0U;
    uint32_t loops;
    uint32_t i;
    int fault = 0;
    volatile uint32_t *raw = is_sha256 ? g_hash_digest_raw
                                       : g_hash_sha1_digest_raw;
    volatile uint32_t *dig = is_sha256 ? g_hash_digest
                                       : g_hash_sha1_digest;
    const uint32_t *expected = is_sha256 ? k_sha256_abc : k_sha1_abc;
    uint32_t words = is_sha256 ? 8U : 5U;

    /* 1) 設定 DATATYPE / ALGO（先不設 INIT，方便讀回確認寫入生效） */
    v = HASH_CR_DATATYPE_8B | algo_bits;
    if (is_sha256) { g_hash_cr_written = v; }
    if (probe_write32(HASH_CR_ADDR, v) != 0) { fault = 1; }
    v = 0U;
    if (probe_read32(HASH_CR_ADDR, &v) != 0) { fault = 1; }
    if (is_sha256) {
        g_hash_cr_after_write = v;
        g_hash_cr_write_sticks =
            ((v & (HASH_CR_DATATYPE_MASK | HASH_CR_ALGO_MASK)) ==
             (HASH_CR_DATATYPE_8B | algo_bits)) ? 1U : 0U;
    }

    /* 2) INIT：重置 HASH core */
    if (probe_read32(HASH_CR_ADDR, &v) != 0) { fault = 1; }
    if (probe_write32(HASH_CR_ADDR, v | HASH_CR_INIT) != 0) { fault = 1; }

    /* 3) NBLW = 8 * (3 % 4) = 24（最後一個 word 有 24 個有效 bit） */
    if (probe_write32(HASH_STR_ADDR, 24UL) != 0) { fault = 1; }

    /* 4) 餵 "abc"：DATATYPE=8-bit 會 byte-swap，DIN 寫小端組裝值 */
    if (probe_write32(HASH_DIN_ADDR, 0x00636261UL) != 0) { fault = 1; }

    /* 5) DCAL：開始算摘要（保留 NBLW） */
    if (probe_write32(HASH_STR_ADDR, 24UL | HASH_STR_DCAL) != 0) { fault = 1; }

    /* 6) 等 DCIS（有 timeout，不要無限等） */
    g_hash_sr = 0U;
    for (loops = 0U; loops < HASH_TEST_TIMEOUT_LOOPS; loops++) {
        if (probe_read32(HASH_SR_ADDR, &v) != 0) { fault = 1; break; }
        g_hash_sr = v;
        if ((v & HASH_SR_DCIS) != 0U) { break; }
    }
    if (is_sha256) { g_hash_sha256_wait_loops = loops; }

    if (fault) { return 3; }
    if (loops >= HASH_TEST_TIMEOUT_LOOPS) { return 1; }

    /* 7) 讀摘要：HR[0..4] 在 HASH_BASE+0x0C，HR[5..7] 在 DIGEST 區 */
    for (i = 0U; i < words; i++) {
        uint32_t addr = (i < 5U) ? HASH_HR_ADDR(i) : HASH_DIGEST_HR_ADDR(i);
        v = 0U;
        if (probe_read32(addr, &v) != 0) { fault = 1; }
        raw[i] = v;
        dig[i] = byte_reverse32(v);
    }
    if (fault) { return 3; }

    for (i = 0U; i < words; i++) {
        if (dig[i] != expected[i]) { return 2; }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* 入口                                                                */
/* ------------------------------------------------------------------ */
uint32_t HashSiliconTest_Run(void)
{
    uint32_t v = 0U;
    uint32_t ahb2enr_saved;
    uint32_t shcsr_saved;
    uint32_t actlr_saved;
    int hash_fault = 0;
    int sha256_result;

    /* 清除上一次結果 */
    g_hash_test_stage = HASH_TEST_STAGE_NOT_STARTED;
    g_hash_present_verdict = HASH_VERDICT_NOT_TESTED;
    g_hash_test_done = 0U;
    g_rng_ok = 0U; g_rng_regs_respond = 0U;
    g_hash_clock_bit_sticks = 0U;
    g_hash_cr_write_sticks = 0U;
    g_hash_sha256_match = 0U; g_hash_sha256_dcis_timeout = 0U;
    g_hash_sha1_match = 0U;   g_hash_sha1_dcis_timeout = 0U;
    g_hash_fault_count = 0U;  g_hash_unexpected_fault = 0U;
    {
        uint32_t i;
        for (i = 0U; i < 8U; i++) { g_hash_digest[i] = 0U; g_hash_digest_raw[i] = 0U; }
        for (i = 0U; i < 5U; i++) { g_hash_sha1_digest[i] = 0U; g_hash_sha1_digest_raw[i] = 0U; }
    }

    /* 開 BusFault、關 write buffer（fault 才會是 precise、PC 可靠） */
    shcsr_saved = REG32(SCB_SHCSR_ADDR);
    actlr_saved = REG32(ACTLR_ADDR);
    REG32(SCB_SHCSR_ADDR) = shcsr_saved | SCB_SHCSR_BUSFAULTENA;
    REG32(ACTLR_ADDR) = actlr_saved | ACTLR_DISDEFWBUF;
    dsb_isb();

    ahb2enr_saved = REG32(RCC_AHB2ENR_ADDR);

    /* ---- 1) 對照組 RNG ---- */
    test_rng_control();

    /* ---- 2) HASH 時鐘：HASHEN bit17 黏不黏得住 ---- */
    g_hash_test_stage = HASH_TEST_STAGE_HASH_CLOCK;
    g_hash_rcc_ahb2enr_before = REG32(RCC_AHB2ENR_ADDR);
    REG32(RCC_AHB2ENR_ADDR) = g_hash_rcc_ahb2enr_before | RCC_AHB2ENR_HASHEN;
    dsb_isb();
    g_hash_rcc_ahb2enr_after = REG32(RCC_AHB2ENR_ADDR);
    g_hash_clock_bit_sticks =
        ((g_hash_rcc_ahb2enr_after & RCC_AHB2ENR_HASHEN) != 0U) ? 1U : 0U;

    /* ---- 3) HASH 暫存器初始值 ---- */
    g_hash_test_stage = HASH_TEST_STAGE_HASH_REG_RW;
    v = 0U;
    if (probe_read32(HASH_CR_ADDR, &v) != 0) { hash_fault = 1; }
    g_hash_cr_before = v;
    v = 0U;
    if (probe_read32(HASH_SR_ADDR, &v) != 0) { hash_fault = 1; }
    g_hash_sr_before = v;
    g_hash_sr = v;

    /* ---- 4) SHA256("abc") 實算（內含 CR 寫入讀回確認） ---- */
    g_hash_test_stage = HASH_TEST_STAGE_SHA256;
    sha256_result = hash_compute_abc(HASH_CR_ALGO_SHA256, 1);
    if (sha256_result == 3) { hash_fault = 1; }
    g_hash_sha256_dcis_timeout = (sha256_result == 1) ? 1U : 0U;
    g_hash_sha256_match        = (sha256_result == 0) ? 1U : 0U;

    /* ---- 5) SHA1("abc") 實算（可選） ---- */
#if HASH_TEST_ENABLE_SHA1
    g_hash_test_stage = HASH_TEST_STAGE_SHA1;
    {
        int sha1_result = hash_compute_abc(HASH_CR_ALGO_SHA1, 0);
        if (sha1_result == 3) { hash_fault = 1; }
        g_hash_sha1_dcis_timeout = (sha1_result == 1) ? 1U : 0U;
        g_hash_sha1_match        = (sha1_result == 0) ? 1U : 0U;
    }
#endif

    /* ---- 結論 ---- */
    if (g_hash_sha256_match != 0U) {
        g_hash_present_verdict = HASH_VERDICT_SHA256_OK;
    } else if (hash_fault ||
               (g_hash_clock_bit_sticks == 0U &&
                g_hash_cr_write_sticks == 0U) ||
               (g_hash_cr_before == 0U && g_hash_sr_before == 0U &&
                g_hash_cr_write_sticks == 0U &&
                g_hash_sha256_dcis_timeout != 0U)) {
        g_hash_present_verdict = HASH_VERDICT_NO_RESPONSE;
    } else {
        /* 暫存器有回應（時鐘 bit 或 CR 寫入至少一項生效），
         * 但摘要錯誤或 DCIS timeout：可能是餵法/時鐘問題，
         * 也可能是周邊被部分關閉。請把原始數字回報，不要只看 verdict。 */
        g_hash_present_verdict = HASH_VERDICT_RESPONDS_WRONG;
    }

    /* 還原時鐘與系統暫存器設定 */
    REG32(RCC_AHB2ENR_ADDR) = ahb2enr_saved;
    REG32(ACTLR_ADDR) = actlr_saved;
    REG32(SCB_SHCSR_ADDR) = shcsr_saved;
    dsb_isb();

    g_hash_test_stage = HASH_TEST_STAGE_DONE;
    g_hash_test_done = 1U;
    return g_hash_present_verdict;
}

/* ------------------------------------------------------------------ */
/* Standalone main 範例（定義 HASH_TEST_STANDALONE_MAIN 時才編入）      */
/* 注意：仍需要專案的 startup / linker script，這不是裸機映像。        */
/* 若專案已有 main()，不要定義這個 macro，改在你的 main 裡呼叫         */
/* HashSiliconTest_Run()。                                             */
/* ------------------------------------------------------------------ */
#ifdef HASH_TEST_STANDALONE_MAIN
int main(void)
{
    (void)HashSiliconTest_Run();
    for (;;) {
        __asm volatile ("nop");   /* 在這裡下中斷點，看 g_hash_* 變數 */
    }
}
#endif
