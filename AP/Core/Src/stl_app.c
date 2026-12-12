/* stl_app.c — Application (AP) STL 應用層
 *
 * 改寫自 X-CUBE-CLASSB-L4 V4.0.1 範例
 * Firmware/Projects/NUCLEO-L476RG/Applications/STL/STL_Single_Tests/Src/main.c
 * （ST 範例為 NUCLEO-L476RG、80 MHz、單一 1 MB ROM；本檔已按 L496RG
 * dual-bank 架構改寫：ROM 為 Bank 1、AP 單一 subset、RAM2 noinit 排除、
 * runtime RAM 視窗滑動、SYSCLK 16 MHz。）
 *
 * AP 角色：開機完整測試一次，之後主迴圈週期性分段測試
 * （STL_RunStep：CPU 全測 + Flash 4 KB/步 + RAM 128 B/步 + 時鐘）。
 * STL_ENABLE_IT 關閉；TM7 / RAM 測試遮中斷約 6-8 us（80 MHz 基準，
 * 16 MHz 時按比例拉長），須計入安全時間。
 *
 * TMCB / GE bits（ES0647 §3.1）：V4.0.1 Release_Notes 寫
 * "STL updated, CPU TMCB erratum removed"，UM3166 Rev 2 註腳寫 V4.0.1
 * 在 APSR 加入 GE bit field stuck-at 測試，強烈指向該 erratum 已修；
 * 但 ST 未明文點名 ES0647 §3.1 / 假失敗，故清 GE bits 的 workaround
 * 保留（見 STL_RunCpuTMCB_GESafe），待實機 TMCB 通過後再決定是否移除。
 * Workaround 與新 GE stuck-at 測試無衝突（測試會自行寫入 GE pattern）。
 *
 * 注意（R-10）：STL_RunStep 執行期間 DMA 不可存取被測 RAM。
 * 開機全測在 DMA/周邊初始化之前執行（main.c 順序）；runtime 時
 * 任何 DMA/共享 buffer 啟動前必須以 STL_RegisterRamExclusion()
 * 登記，RunStep 會跳過重疊視窗並計入覆蓋缺口計數器。接線要求
 * 見 stl_config.h。目前無 ADC DMA 啟動，排除表為空、行為不變。
*/
#include "main.h"
#include "stl_app.h"
#include "stl_config.h"
#include "stm32l4xx_hal.h"

#include <stdint.h>

/* ------------------------------------------------------------------ */
volatile uint32_t g_stl_fail_code = 0U;

static STL_TmStatus_t StlCpuTm1LStatus = STL_NOT_TESTED;
static STL_TmStatus_t StlCpuTm7Status = STL_NOT_TESTED;
static STL_TmStatus_t StlCpuTmCBStatus = STL_NOT_TESTED;
static STL_TmStatus_t StlFlashStatus = STL_NOT_TESTED;
static STL_TmStatus_t StlRamStatus = STL_NOT_TESTED;
static STL_TmStatus_t StlClkStatus = STL_NOT_TESTED;

/* 時鐘交叉量測（TIM16 + LSI，ST 範例作法） */
static volatile uint16_t s_tmpCC1_last;
static volatile uint32_t s_PeriodValue;
static volatile uint32_t s_PeriodValueInv;
static volatile uint32_t s_LSIPeriodFlag;

/* runtime 組態（static：Configure 與 Run 分離，須跨呼叫保存） */
static STL_MemSubset_t s_flashSubsetRunTime;
static STL_MemConfig_t s_flashConfigRunTime;
static STL_MemSubset_t s_ramSubsetRunTime;
static STL_MemConfig_t s_ramConfigRunTime;
/* RAM 滑動視窗：先走完 SRAM1，再走 SRAM2，最後回到 SRAM1 起點。 */
static uint32_t s_ramWindowStart = STL_RAM1_TEST_START;
static uint8_t s_ramWindowIsSram2 = 0U;
/* 時鐘 defer 上限追蹤（R-11）：上次成功量測的 HAL tick。 */
static uint32_t s_clk_last_ok_tick = 0U;
static uint8_t s_clk_tick_valid = 0U;

/* 人為故障模擬（UM3166 §4.4 Test 2）：平時全部註解掉，驗證時才打開。
用法見 CLASSB_INTEGRATION_REPORT.md §9。 */
/* #define ARTI_FAILING_CPU_TM */
/* #define ARTI_FAILING_FLASH_TM */
/* #define ARTI_FAILING_RAM_TM */
/* #define ARTI_FAILING_CLK_TM */
/* #define ARTI_FAILING_DURING_FULL_TEST */

#if defined(ARTI_FAILING_CPU_TM) || defined(ARTI_FAILING_FLASH_TM) || \
defined(ARTI_FAILING_RAM_TM)
static STL_ArtifFailingConfig_t ArtifFailing =
{{STL_PASSED, STL_PASSED, STL_PASSED}, STL_PASSED, STL_PASSED};
#endif

extern IWDG_HandleTypeDef hiwdg; /* iwdg.c；main.c 會先呼叫 MX_IWDG_Init() */

static void IWDG_Refresh(void)
{
  HAL_IWDG_Refresh(&hiwdg);
}

/* ------------------------------------------------------------------ */
/* FailSafe（R-12）：先關中斷、鎖存故障碼+計數、板級 hook、不餵 IWDG。 */
/* IWDG：prescaler 32、reload 4095、LSI 32 kHz，約 4.1 s 逾時。        */
/* 故障鎖存區為 RAM2 尾端 32 B 固定保留區（見 stl_config.h），不使用  */
/* g_bms_record[256]；magic+反碼+checksum 使上電亂數不被誤認。        */
/* ------------------------------------------------------------------ */
typedef struct
{
  uint32_t magic;
  uint32_t code;
  uint32_t code_inv;
  uint32_t count;
  uint32_t count_inv;
  uint32_t checksum;
  uint32_t reserved[2];
} STL_FaultLatch_t; /* 32 B，須等於 STL_FAULT_LATCH_SIZE */

#define STL_FAULT_LATCH_MAGIC (0x464C5431UL) /* "FLT1" */

volatile uint32_t g_stl_fault_latch_code = 0U;
volatile uint32_t g_stl_fault_latch_count = 0U;
/* STL_AppInit 執行後視為 IWDG 已啟動（合約：MX_IWDG_Init 在其之前）。
   在此之前的 FailSafe（如 SystemClock 失敗經 Error_Handler）無 IWDG
   可等，改以系統重置離開，避免永不重置。 */
static uint8_t s_iwdg_started = 0U;

static volatile STL_FaultLatch_t *FaultLatch(void)
{
  return (volatile STL_FaultLatch_t *)STL_FAULT_LATCH_ADDR;
}

static uint32_t FaultLatch_IsValid(const volatile STL_FaultLatch_t *latch)
{
  return ((latch->magic == STL_FAULT_LATCH_MAGIC) &&
          (latch->code_inv == ~latch->code) &&
          (latch->count_inv == ~latch->count) &&
          (latch->checksum == (STL_FAULT_LATCH_MAGIC ^ latch->code ^
                               latch->count ^ 0xA5A5A5A5UL))) ? 1U : 0U;
}

static void FaultLatch_Load(void)
{
  volatile STL_FaultLatch_t *latch = FaultLatch();
  if (FaultLatch_IsValid(latch) != 0U)
  {
    g_stl_fault_latch_code = latch->code;
    g_stl_fault_latch_count = latch->count;
  }
  else
  {
    g_stl_fault_latch_code = 0U;
    g_stl_fault_latch_count = 0U;
  }
}

static void FaultLatch_Store(uint32_t fail_code)
{
  volatile STL_FaultLatch_t *latch = FaultLatch();
  uint32_t count = 1U;
  if (FaultLatch_IsValid(latch) != 0U)
  {
    count = latch->count;
    if (count < 0xFFFFFFFFUL)
    {
      count++;
    }
  }
  latch->magic = 0U; /* 先失效，寫完才置 magic，避免半寫入被誤認 */
  latch->code = fail_code;
  latch->code_inv = ~fail_code;
  latch->count = count;
  latch->count_inv = ~count;
  latch->reserved[0] = 0U;
  latch->reserved[1] = 0U;
  latch->checksum = STL_FAULT_LATCH_MAGIC ^ fail_code ^ count ^ 0xA5A5A5A5UL;
  __DMB();
  latch->magic = STL_FAULT_LATCH_MAGIC;
  g_stl_fault_latch_code = fail_code;
  g_stl_fault_latch_count = count;
}

__attribute__((noreturn)) void FailSafe_Handler(uint32_t fail_code)
{
  __disable_irq(); /* 先關中斷：之後的 hook 不得依賴 ISR/排程 */
  g_stl_fail_code = fail_code;
  FaultLatch_Store(fail_code);
  STL_FailSafe_BoardAction(fail_code);
  if (s_iwdg_started == 0U)
  {
    /* IWDG 尚未啟動：無看門狗可等，系統重置（故障已鎖存，計數
       可判讀重複重置；輸出回到重置狀態，板級安全狀態仍待
       FET 極性定案後以 BoardAction 實作）。 */
    __DSB();
    NVIC_SystemReset();
  }
  while (1)
  {
    /* 不餵 IWDG，由 IWDG 逾時重置 */
  }
}

/* 弱定義板級動作：預設為空（hook，R-12）。FET 極性（CFETOFF/
   DFETOFF 等）尚未定案，禁止在此寫死 GPIO 極性；定案後 override
   本函式，以暫存器直寫安全狀態（呼叫時中斷已關閉，不得用
   HAL_Delay 或依賴 ISR 的 API）。注意 FailSafe 可能發生在
   MX_GPIO_Init() 之前，GPIO 時鐘/模式未必已設定，override 須
   自行以暫存器完成所需設定。 */
__weak void STL_FailSafe_BoardAction(uint32_t fail_code)
{
  (void)fail_code;
}

/* ARTI 人為故障模擬的回傳檢查（R-28）：Start/Stop 回 STL_KO 是
   防禦性編程錯誤，不得忽略，否則故障注入可能根本未啟動而假通過。 */
#if defined(ARTI_FAILING_CPU_TM) || defined(ARTI_FAILING_FLASH_TM) || \
defined(ARTI_FAILING_RAM_TM)
static void ArtiStart(void)
{
  if (STL_SCH_StartArtifFailing(&ArtifFailing) != STL_OK)
  {
    FailSafe_Handler(SCH_ERR_CODE + DEF_PROG_OFFSET);
  }
}
static void ArtiStop(void)
{
  if (STL_SCH_StopArtifFailing() != STL_OK)
  {
    FailSafe_Handler(SCH_ERR_CODE + DEF_PROG_OFFSET);
  }
}
#endif

/* ------------------------------------------------------------------ */
/* CRC 周邊保存/還原（R-20）：STL Flash 測試經 stl_util 改寫 CRC       */
/* CR/INIT/POL/IDR 且不還原，MX_CRC 之後的使用會靜默算錯。自寫碼在    */
/* Flash 測試序列前保存、後還原（DR 為寫入即計算的資料暫存器，無     */
/* 可還原的狀態，還原時以 RESET 清除）。不修改原廠 stl_util。          */
/* ------------------------------------------------------------------ */
typedef struct
{
  uint32_t crc_clock_was_on;
  uint32_t cr;
  uint32_t init;
  uint32_t pol;
  uint32_t idr;
} STL_CrcSaved_t;

static void CrcSave(STL_CrcSaved_t *saved)
{
  saved->crc_clock_was_on =
      ((RCC->AHB1ENR & RCC_AHB1ENR_CRCEN) != 0U) ? 1U : 0U;
  RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN; /* 開時鐘才能讀暫存器 */
  saved->cr = CRC->CR;
  saved->init = CRC->INIT;
  saved->pol = CRC->POL;
  saved->idr = CRC->IDR;
}

static void CrcRestore(const STL_CrcSaved_t *saved)
{
  RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN;
  CRC->CR |= CRC_CR_RESET;
  CRC->IDR = saved->idr;
  CRC->INIT = saved->init;
  CRC->POL = saved->pol;
  CRC->CR = saved->cr;
  if (saved->crc_clock_was_on == 0U)
  {
    RCC->AHB1ENR &= ~RCC_AHB1ENR_CRCEN;
  }
}

/* Flash/RAM 測試一輪完成後的 Reset -> DeInit 序列（R-20）：依
   stl_user_api.h，Reset 供 single/multiple test 重置、DeInit 供
   single test 反初始化；完成後 status 回 NOT_TESTED，下一輪須
   重新 Init/Configure，使多輪可跑。任一步回 STL_KO 即 FailSafe，
   不以手動改 status 掩蓋。序列正確性待實機/UM3166 多輪驗證。 */
static void FlashResetDeInit(void)
{
  if (STL_SCH_ResetFlash(&StlFlashStatus) != STL_OK)
  {
    FailSafe_Handler(TMF_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (STL_SCH_DeInitFlash(&StlFlashStatus) != STL_OK)
  {
    FailSafe_Handler(TMF_ERR_CODE + DEF_PROG_OFFSET);
  }
  StlFlashStatus = STL_NOT_TESTED;
}

static void RamResetDeInit(void)
{
  if (STL_SCH_ResetRam(&StlRamStatus) != STL_OK)
  {
    FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (STL_SCH_DeInitRam(&StlRamStatus) != STL_OK)
  {
    FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
  }
  StlRamStatus = STL_NOT_TESTED;
}

/* ------------------------------------------------------------------ */
/* TMCB（ES0647 §3.1 workaround）：呼叫前把 xPSR 的 GE bits */
/* （APSR[19:16]）清掉，呼叫後還原。應用若用 SIMD/DSP 指令 */
/* （SADD8/UADD8 等）會留下 GE bits，不清會造成 TMCB 假失敗。 */
/* ------------------------------------------------------------------ */
static STL_Status_t STL_RunCpuTMCB_GESafe(STL_TmStatus_t *pStatus)
{
  uint32_t xpsr_saved;
  uint32_t primask_saved;
  STL_Status_t res;
  /* R-03：必須用 APSR_nzcvqg 才能寫 GE[19:16]；舊寫法 APSR_nzcvq
     只寫 NZCVQ[31:27]，GE 實際未清，workaround 名存實亡。
     全程遮中斷，避免 ISR 內 SIMD 指令在清 GE 後再污染 GE；
     STL 內部遮蔽保存的是已遮蔽狀態，還原後由本函式恢復原 PRIMASK。 */
  primask_saved = __get_PRIMASK();
  __disable_irq();
  __asm volatile("MRS %0, xPSR": "=r"(xpsr_saved));
  __asm volatile("MSR APSR_nzcvqg, %0"::"r"(xpsr_saved & ~(0xFUL << 16)): "memory");
  res = STL_SCH_RunCpuTMCB(pStatus);
  __asm volatile("MSR APSR_nzcvqg, %0"::"r"(xpsr_saved): "memory");
  __set_PRIMASK(primask_saved);
  return res;
}

/* ------------------------------------------------------------------ */
/* 時鐘交叉量測：TIM16 輸入捕捉 LSI（ICPSC_DIV8），與 SYSCLK 比對。 */
/* ------------------------------------------------------------------ */
/* TIM16 handle 改 static 保存（R-20）：原區域變數在函式返回後遺失，
   之後無法 DeInit/檢查；static 使所有權明確（本模組獨佔 TIM16）。 */
static TIM_HandleTypeDef s_htim16;

static STL_Status_t STL_InitClock_Xcross_Measurement(void)
{
  TIM_IC_InitTypeDef sConfigIC = {0};

  __TIM16_CLK_ENABLE();
  HAL_NVIC_SetPriority(TIM1_UP_TIM16_IRQn, 3u, 0u);
  HAL_NVIC_EnableIRQ(TIM1_UP_TIM16_IRQn);

  s_htim16.Instance = TIM16;
  s_htim16.Init.Prescaler = 0;
  s_htim16.Init.CounterMode = TIM_COUNTERMODE_UP;
  s_htim16.Init.Period = 0xFFFFUL; /* TIM16 ARR 為 16-bit，舊值 0xFFFFFFFF 會截斷（R-17） */
  s_htim16.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  s_htim16.Init.RepetitionCounter = 0;
  s_htim16.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&s_htim16) != HAL_OK)
  {
    return STL_KO;
  }
  if (HAL_TIM_IC_Init(&s_htim16) != HAL_OK)
  {
    return STL_KO;
  }
  sConfigIC.ICPolarity = TIM_INPUTCHANNELPOLARITY_RISING;
  sConfigIC.ICSelection = TIM_ICSELECTION_DIRECTTI;
  sConfigIC.ICPrescaler = TIM_ICPSC_DIV8;
  sConfigIC.ICFilter = 0;
  if (HAL_TIM_IC_ConfigChannel(&s_htim16, &sConfigIC, TIM_CHANNEL_1) != HAL_OK)
  {
    return STL_KO;
  }
  if (HAL_TIMEx_RemapConfig(&s_htim16, TIM_TIM16_TI1_LSI) != HAL_OK)
  {
    return STL_KO;
  }
  if (HAL_TIM_IC_Start_IT(&s_htim16, TIM_CHANNEL_1) != HAL_OK)
  {
    return STL_KO;
  }
  return STL_OK;
}

/* DWT CYCCNT 啟用：逾時計時不依賴 SysTick/TIM16 等被測或可能被
   遮蔽的中斷（R-04）。CYCCNT 以 SYSCLK 計數；SYSCLK 本身異常時
   逾時的實際時間按比例偏移，但仍有界，且另有迴圈次數上限兜底。 */
static void DwtEnable(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

/* 清除 flag 後等下一次新量測（R-17：不讀舊值）。成功回傳 1，
   逾時回傳 0。等待期間不餵 IWDG：進展未被證明前餵狗會架空
   看門狗（R-04）；逾時上限 STL_CLK_MEAS_TIMEOUT_MS 遠小於
   IWDG 逾時，呼叫端在等待前已餵狗（或 IWDG 剛啟動）即足夠。
   估計：名義每約 250 us 置位（8 個 LSI 週期 @32 kHz），逾時
   10 ms 約為名義 40 倍。迴圈上限為 CYCCNT 停走時的兜底：
   每圈至少數個 cycle，上限取逾時 cycle 數的 1/4，正常情況下
   DWT 逾時先到。 */
static uint32_t WaitLsiFlagFresh(void)
{
  uint32_t timeout_cycles =
      (STL_SYSCLK_HZ / 1000U) * STL_CLK_MEAS_TIMEOUT_MS;
  uint32_t iter_cap = (timeout_cycles / 4U) + 1U;
  uint32_t iter = 0U;
  uint32_t start;

  DwtEnable();
  s_LSIPeriodFlag = 0u;
  __DMB();
  start = DWT->CYCCNT;
  while (s_LSIPeriodFlag != 0xAAAA5555UL)
  {
    if ((uint32_t)(DWT->CYCCNT - start) > timeout_cycles)
    {
      return 0U;
    }
    iter++;
    if (iter > iter_cap)
    {
      return 0U;
    }
  }
  return 1U;
}

/* 時鐘測試。blocking != 0（AppInit/開機全測）：清 flag 等新量測，
   逾時視為時鐘硬體失敗（FAILED）。blocking == 0（AP runtime）：
   flag 未就緒回 NOT_TESTED 供呼叫端 defer，不得 FailSafe（R-11）；
   就緒才判定。判定窗 +-25% 待依 LSI 容差推導（見 stl_config.h），
   不宣稱已推導合格。回傳 STL_OK 表示流程正常、結果看 *clk_sts。 */
static STL_Status_t STL_RunClockTest(STL_TmStatus_t *clk_sts,
                                     uint32_t blocking)
{
  if (blocking != 0U)
  {
    if (WaitLsiFlagFresh() == 0U)
    {
      *clk_sts = STL_FAILED; /* LSI/TIM16 無新量測 */
      return STL_OK;
    }
  }
  else if (s_LSIPeriodFlag != 0xAAAA5555UL)
  {
    *clk_sts = STL_NOT_TESTED; /* 未就緒，defer */
    return STL_OK;
  }
  /* PeriodValue / PeriodValueInv 為一對 integrity pair，須同時檢查。 */
  if ((s_PeriodValue ^ s_PeriodValueInv) != 0xFFFFFFFFUL)
  {
    *clk_sts = STL_FAILED;
    s_LSIPeriodFlag = 0u;
    return STL_OK;
  }
#ifdef ARTI_FAILING_CLK_TM
  *clk_sts = STL_FAILED;
#else
  *clk_sts = STL_PASSED;
  if (s_PeriodValue < STL_CLK_LIMIT_LOW(STL_SYSCLK_HZ))
  {
    *clk_sts = STL_FAILED; /* 低於預期 -25%（窗待 LSI 容差推導） */
  }
  if (s_PeriodValue > STL_CLK_LIMIT_HIGH(STL_SYSCLK_HZ))
  {
    *clk_sts = STL_FAILED; /* 高於預期 +25%（窗待 LSI 容差推導） */
  }
#endif
  s_LSIPeriodFlag = 0u; /* 消費本次量測，下次必須等新值 */
  return STL_OK;
}

void TIM1_UP_TIM16_IRQHandler(void)
{
  uint16_t tmpCC1_last_cpy;
  if ((TIM16->SR & TIM_SR_CC1IF) != 0u)
  {
    tmpCC1_last_cpy = s_tmpCC1_last;
    s_tmpCC1_last = (uint16_t)(TIM16->CCR1); /* 讀 CCR1 即清 CC1IF */
    if (s_LSIPeriodFlag == 0u)
    {
      if ((TIM16->SR & TIM_SR_CC1OF) == 0u)
      {
        s_PeriodValue = ((uint32_t)(s_tmpCC1_last) - (uint32_t)(tmpCC1_last_cpy)) & 0xFFFFUL;
        s_PeriodValueInv = ~s_PeriodValue;
        s_LSIPeriodFlag = 0xAAAA5555UL;
      }
      else
      {
        TIM16->SR = (uint16_t)(~TIM_SR_CC1OF); /* rc_w0：只清 CC1OF，避免 RMW 誤清其他 pending（R-20） */
      }
    }
  }
}

/* ------------------------------------------------------------------ */
void STL_AppInit(void)
{
  /* 合約：MX_IWDG_Init() 已在此之前執行（見 stl_app.h）。 */
  s_iwdg_started = 1U;
  FaultLatch_Load();
  StlClkStatus = STL_NOT_TESTED;
  /* runtime Flash 組態：單一 subset，4 KB / 步 */
  s_flashSubsetRunTime.StartAddr = STL_AP_FLASH_START;
  s_flashSubsetRunTime.EndAddr = STL_AP_FLASH_END;
  s_flashSubsetRunTime.pNext = NULL;
  s_flashConfigRunTime.pSubset = &s_flashSubsetRunTime;
  s_flashConfigRunTime.NumSectionsAtomic = STL_RT_FLASH_ATOMIC;

  /* runtime RAM 組態：8-section 視窗，1 section / 步，起點會滑動 */
  s_ramSubsetRunTime.StartAddr = STL_RAM1_TEST_START;
  s_ramSubsetRunTime.EndAddr = STL_RAM1_TEST_START +
  (STL_RT_RAM_WINDOW_SECTIONS * STL_RAM_SECTION_SIZE) - 1U;
  s_ramSubsetRunTime.pNext = NULL;
  s_ramConfigRunTime.pSubset = &s_ramSubsetRunTime;
  s_ramConfigRunTime.NumSectionsAtomic = STL_RT_RAM_ATOMIC;
  s_ramWindowStart = STL_RAM1_TEST_START;
  s_ramWindowIsSram2 = 0U;

  StlCpuTm1LStatus = STL_NOT_TESTED;
  StlCpuTm7Status = STL_NOT_TESTED;
  StlCpuTmCBStatus = STL_NOT_TESTED;
  StlFlashStatus = STL_NOT_TESTED;
  StlRamStatus = STL_NOT_TESTED;

  if (STL_SCH_Init() != STL_OK)
  {
    FailSafe_Handler(SCH_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (STL_InitClock_Xcross_Measurement() != STL_OK)
  {
    FailSafe_Handler(CXM_ERR_CODE + DEF_PROG_OFFSET);
  }
  /* 等兩次新量測完成第一次交叉量測：ICPSC_DIV8 每 8 個 LSI 週期
     捕捉一次，名義約 250 us/次，兩次約 0.5 ms（舊註解 62.5 ms 為
     錯誤，R-04）。每次等待有獨立 DWT 逾時且不餵 IWDG，逾時即
     FailSafe，不無限等待。 */
  if (WaitLsiFlagFresh() == 0U)
  {
    FailSafe_Handler(CXM_ERR_CODE);
  }
  if (WaitLsiFlagFresh() == 0U)
  {
    FailSafe_Handler(CXM_ERR_CODE);
  }
  s_clk_last_ok_tick = HAL_GetTick();
  s_clk_tick_valid = 1U;
}

/* ------------------------------------------------------------------ */
/* 開機完整測試：CPU → Flash（AP）→ RAM（SRAM1 + SRAM2）→ 時鐘 */
/* ------------------------------------------------------------------ */
void STL_RunFullTest(void)
{
  STL_MemSubset_t flashSubsetFull;
  STL_MemConfig_t flashConfigFull;
  STL_MemSubset_t ramSubsetSram1;
  STL_MemSubset_t ramSubsetSram2;
  STL_MemConfig_t ramConfigFull;
  STL_CrcSaved_t crc_saved;

  /* ---------- CPU ---------- */
#if defined(ARTI_FAILING_CPU_TM) && defined(ARTI_FAILING_DURING_FULL_TEST)
  ArtifFailing.aCpuTmStatus[0] = STL_PASSED;
  ArtifFailing.aCpuTmStatus[1] = STL_PASSED;
  ArtifFailing.aCpuTmStatus[2] = STL_FAILED;
  ArtiStart();
#endif
  if (STL_SCH_RunCpuTM1L(&StlCpuTm1LStatus) != STL_OK)
  {
    FailSafe_Handler(TM1L_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlCpuTm1LStatus!= STL_PASSED)
  {
    FailSafe_Handler(TM1L_ERR_CODE);
  }
  if (STL_SCH_RunCpuTM7(&StlCpuTm7Status) != STL_OK)
  {
    FailSafe_Handler(TM7_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlCpuTm7Status!= STL_PASSED)
  {
    FailSafe_Handler(TM7_ERR_CODE);
  }
  if (STL_RunCpuTMCB_GESafe(&StlCpuTmCBStatus) != STL_OK)
  {
    FailSafe_Handler(TMCB_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlCpuTmCBStatus!= STL_PASSED)
  {
    FailSafe_Handler(TMCB_ERR_CODE);
  }
#if defined(ARTI_FAILING_CPU_TM) && defined(ARTI_FAILING_DURING_FULL_TEST)
  ArtiStop();
#endif
  IWDG_Refresh();

  /* ---------- Flash：AP 單一 subset，一次測完 ---------- */
#if defined(ARTI_FAILING_FLASH_TM) && defined(ARTI_FAILING_DURING_FULL_TEST)
  ArtifFailing.FlashTmStatus = STL_NOT_TESTED;
  ArtiStart();
#endif
  flashSubsetFull.StartAddr = STL_AP_FLASH_START;
  flashSubsetFull.EndAddr = STL_AP_FLASH_END;
  flashSubsetFull.pNext = NULL;
  flashConfigFull.pSubset = &flashSubsetFull;
  flashConfigFull.NumSectionsAtomic = STL_FULL_TEST_ATOMIC;
  CrcSave(&crc_saved);
  if (STL_SCH_InitFlash(&StlFlashStatus) != STL_OK)
  {
    FailSafe_Handler(TMF_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (STL_SCH_ConfigureFlash(&StlFlashStatus, &flashConfigFull) != STL_OK)
  {
    FailSafe_Handler(TMF_ERR_CODE + DEF_PROG_OFFSET);
  }
  else if (StlFlashStatus!= STL_NOT_TESTED)
  {
    FailSafe_Handler(TMF_ERR_CODE);
  }
  if (STL_SCH_RunFlashTM(&StlFlashStatus) != STL_OK)
  {
    FailSafe_Handler(TMF_ERR_CODE + DEF_PROG_OFFSET);
  }
  else if (StlFlashStatus!= STL_PASSED)
  {
    FailSafe_Handler(TMF_ERR_CODE);
  }
  FlashResetDeInit();
  CrcRestore(&crc_saved);
#if defined(ARTI_FAILING_FLASH_TM) && defined(ARTI_FAILING_DURING_FULL_TEST)
  ArtiStop();
#endif
  IWDG_Refresh();

  /* ---------- RAM：SRAM1 + SRAM2，一次測完 ----------
SRAM2 從 0x10000100 起，跳過 BMS noinit 256 B。測試期間 DMA
尚未啟動（main.c 順序：STL 全測在 MX_DMA_Init 之前）。 */
#if defined(ARTI_FAILING_RAM_TM) && defined(ARTI_FAILING_DURING_FULL_TEST)
  ArtifFailing.RamTmStatus = STL_FAILED;
  ArtiStart();
#endif
  ramSubsetSram1.StartAddr = STL_RAM1_TEST_START;
  ramSubsetSram1.EndAddr = STL_RAM1_TEST_END;
  ramSubsetSram1.pNext = &ramSubsetSram2;
  ramSubsetSram2.StartAddr = STL_RAM2_TEST_START;
  ramSubsetSram2.EndAddr = STL_RAM2_TEST_END;
  ramSubsetSram2.pNext = NULL;
  ramConfigFull.pSubset = &ramSubsetSram1;
  ramConfigFull.NumSectionsAtomic = STL_FULL_TEST_ATOMIC;
  if (STL_SCH_InitRam(&StlRamStatus) != STL_OK)
  {
    FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (STL_SCH_ConfigureRam(&StlRamStatus, &ramConfigFull) != STL_OK)
  {
    FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
  }
  else if (StlRamStatus!= STL_NOT_TESTED)
  {
    FailSafe_Handler(TMR_ERR_CODE);
  }
  if (STL_SCH_RunRamTM(&StlRamStatus) != STL_OK)
  {
    FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
  }
  else if (StlRamStatus!= STL_PASSED)
  {
    FailSafe_Handler(TMR_ERR_CODE);
  }
  RamResetDeInit();
#if defined(ARTI_FAILING_RAM_TM) && defined(ARTI_FAILING_DURING_FULL_TEST)
  ArtiStop();
#endif
  IWDG_Refresh();

  /* ---------- 時鐘（blocking：清 flag 等新量測，不讀舊值） ---------- */
  StlClkStatus = STL_NOT_TESTED;
  if (STL_RunClockTest(&StlClkStatus, 1U) != STL_OK)
  {
    FailSafe_Handler(CLK_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlClkStatus!= STL_PASSED)
  {
    FailSafe_Handler(CLK_ERR_CODE);
  }
  s_clk_last_ok_tick = HAL_GetTick();
  s_clk_tick_valid = 1U;
}

/* ------------------------------------------------------------------ */
/* RAM 滑動視窗推進：一個視窗測完（PASSED）後移到下一個視窗； */
/* SRAM1 走完換 SRAM2，SRAM2 走完回到 SRAM1 起點。 */
/* 視窗一律 8 個 section（1 KB），起點 32-bit 對齊、大小為 32 B 倍數。 */
/* ------------------------------------------------------------------ */
static void STL_RamWindow_Advance(void)
{
  /* 下一個視窗從目前視窗的下一個 byte 開始；尾端視窗裁切到區域尾端
（SRAM1 最後一個視窗為 992 B、SRAM2 為 736 B，皆為 32 B 的倍數，
符合 UM3166 §4.1.4 的 subset 大小規則）。 */
  uint32_t window_size = STL_RT_RAM_WINDOW_SECTIONS * STL_RAM_SECTION_SIZE;
  uint32_t region_end = (s_ramWindowIsSram2 != 0U) ? STL_RAM2_TEST_END : STL_RAM1_TEST_END;
  /* s_ramWindowStart 為目前視窗起點的權威記錄（R-28：不再只寫不讀）；
     與 subset 起點不一致表示狀態損壞，進 FailSafe 而非默默繼續。 */
  if (s_ramWindowStart != s_ramSubsetRunTime.StartAddr)
  {
    FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
  }
  uint32_t next = s_ramSubsetRunTime.EndAddr + 1U;
  if (next > region_end)
  {
    if (s_ramWindowIsSram2 == 0U)
    {
      s_ramWindowIsSram2 = 1U;
      next = STL_RAM2_TEST_START;
      region_end = STL_RAM2_TEST_END;
    }
    else
    {
      s_ramWindowIsSram2 = 0U;
      next = STL_RAM1_TEST_START;
      region_end = STL_RAM1_TEST_END;
    }
  }
  s_ramWindowStart = next;
  s_ramSubsetRunTime.StartAddr = next;
  s_ramSubsetRunTime.EndAddr = next + window_size - 1U;
  if (s_ramSubsetRunTime.EndAddr > region_end)
  {
    s_ramSubsetRunTime.EndAddr = region_end;
  }
}

/* ------------------------------------------------------------------ */
/* RAM 排除表（R-10）：預設為空（目前無 ADC DMA 啟動，行為不變）。   */
/* 接線要求見 stl_config.h。跳過的視窗計入下方計數器，屬診斷覆蓋   */
/* 缺口，須記錄於安全分析，不得宣稱該區已測。                        */
/* ------------------------------------------------------------------ */
static STL_RamExclusion_t s_ramExclusions[STL_RAM_EXCLUSION_MAX];
static uint32_t s_ramExclusionCount = 0U;
volatile uint32_t g_stl_ram_skipped_windows = 0U;
volatile uint32_t g_stl_ram_skipped_bytes = 0U;

uint32_t STL_RegisterRamExclusion(uint32_t start, uint32_t end)
{
  uint32_t in_sram1;
  uint32_t in_sram2;
  if (start > end)
  {
    return 0U;
  }
  in_sram1 = ((start >= STL_RAM1_TEST_START) &&
              (end <= STL_RAM1_TEST_END)) ? 1U : 0U;
  in_sram2 = ((start >= STL_RAM2_TEST_START) &&
              (end <= STL_RAM2_TEST_END)) ? 1U : 0U;
  /* 必須完整落在單一測試區內；backup buffer（< RAM1_TEST_START）、
     BMS noinit（< RAM2_TEST_START）與故障鎖存（> RAM2_TEST_END）
     因此自動被拒。跨區或區外位址一律拒絕。 */
  if ((in_sram1 == 0U) && (in_sram2 == 0U))
  {
    return 0U;
  }
  if (s_ramExclusionCount >= STL_RAM_EXCLUSION_MAX)
  {
    return 0U;
  }
  s_ramExclusions[s_ramExclusionCount].start = start;
  s_ramExclusions[s_ramExclusionCount].end = end;
  s_ramExclusionCount++;
  return 1U;
}

static uint32_t RamWindowOverlapsExclusion(void)
{
  uint32_t i;
  for (i = 0U; i < s_ramExclusionCount; ++i)
  {
    if ((s_ramWindowStart <= s_ramExclusions[i].end) &&
        (s_ramExclusions[i].start <= s_ramSubsetRunTime.EndAddr))
    {
      return 1U;
    }
  }
  return 0U;
}

/* ------------------------------------------------------------------ */
/* 週期性分段測試（主迴圈以 STL_RT_STEP_PERIOD_MS 節奏呼叫，R-11）：  */
/* CPU 全測 + Flash 4 KB + RAM 128 B + 時鐘。時鐘量測名義每約        */
/* 250 us 就緒；未就緒時 defer（NOT_TESTED）不 FailSafe，連續無新    */
/* 量測超過 STL_CLK_MAX_DEFER_MS 才 FailSafe。FTTI 未定案，週期與    */
/* defer 上限皆為可設定值，不宣稱診斷間隔合格（見 stl_config.h）。   */
/* ------------------------------------------------------------------ */
void STL_RunStep(void)
{
#ifdef ARTI_FAILING_CPU_TM
  ArtifFailing.aCpuTmStatus[0] = STL_PASSED;
  ArtifFailing.aCpuTmStatus[1] = STL_PASSED;
  ArtifFailing.aCpuTmStatus[2] = STL_FAILED;
  ArtiStart();
#endif
  if (STL_SCH_RunCpuTM1L(&StlCpuTm1LStatus) != STL_OK)
  {
    FailSafe_Handler(TM1L_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlCpuTm1LStatus!= STL_PASSED)
  {
    FailSafe_Handler(TM1L_ERR_CODE);
  }
  if (STL_SCH_RunCpuTM7(&StlCpuTm7Status) != STL_OK)
  {
    FailSafe_Handler(TM7_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlCpuTm7Status!= STL_PASSED)
  {
    FailSafe_Handler(TM7_ERR_CODE);
  }
  if (STL_RunCpuTMCB_GESafe(&StlCpuTmCBStatus) != STL_OK)
  {
    FailSafe_Handler(TMCB_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlCpuTmCBStatus!= STL_PASSED)
  {
    FailSafe_Handler(TMCB_ERR_CODE);
  }
#ifdef ARTI_FAILING_CPU_TM
  ArtiStop();
#endif

  /* ---------- Flash（分段） ---------- */
#ifdef ARTI_FAILING_FLASH_TM
  ArtifFailing.FlashTmStatus = STL_FAILED;
  ArtiStart();
#endif
  {
    STL_CrcSaved_t crc_saved;
    CrcSave(&crc_saved);
  if (StlFlashStatus == STL_NOT_TESTED)
  {
    if (STL_SCH_InitFlash(&StlFlashStatus) != STL_OK)
    {
      FailSafe_Handler(TMF_ERR_CODE + DEF_PROG_OFFSET);
    }
    if (STL_SCH_ConfigureFlash(&StlFlashStatus, &s_flashConfigRunTime) != STL_OK)
    {
      FailSafe_Handler(TMF_ERR_CODE + DEF_PROG_OFFSET);
    }
    else if (StlFlashStatus!= STL_NOT_TESTED)
    {
      FailSafe_Handler(TMF_ERR_CODE);
    }
  }
  if (STL_SCH_RunFlashTM(&StlFlashStatus) != STL_OK)
  {
    FailSafe_Handler(TMF_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlFlashStatus!= STL_PARTIAL_PASSED)
  {
    if (StlFlashStatus == STL_PASSED)
    {
      FlashResetDeInit(); /* 一輪測完：Reset->DeInit，下一輪重新 Init */
    }
    else
    {
      FailSafe_Handler(TMF_ERR_CODE);
    }
  }
    CrcRestore(&crc_saved);
  }
#ifdef ARTI_FAILING_FLASH_TM
  ArtiStop();
#endif

  /* ---------- RAM（分段，視窗滑動） ---------- */
#ifdef ARTI_FAILING_RAM_TM
  ArtifFailing.RamTmStatus = STL_NOT_TESTED;
  ArtiStart();
#endif
  if (StlRamStatus == STL_NOT_TESTED)
  {
    /* 跳過與 DMA/共享 buffer 排除區重疊的視窗（R-10）。上限為
       全部視窗數的寬鬆上界（SRAM1+SRAM2 約 320 窗），避免排除表
       覆蓋全部 RAM 時無限跳窗；超過即視為組態錯誤 FailSafe。 */
    uint32_t skip_attempts = 0U;
    while (RamWindowOverlapsExclusion() != 0U)
    {
      g_stl_ram_skipped_windows++;
      g_stl_ram_skipped_bytes +=
          (s_ramSubsetRunTime.EndAddr - s_ramWindowStart + 1U);
      STL_RamWindow_Advance();
      skip_attempts++;
      if (skip_attempts > 400U)
      {
        FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
      }
    }
    if (STL_SCH_InitRam(&StlRamStatus) != STL_OK)
    {
      FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
    }
    if (STL_SCH_ConfigureRam(&StlRamStatus, &s_ramConfigRunTime) != STL_OK)
    {
      FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
    }
    else if (StlRamStatus!= STL_NOT_TESTED)
    {
      FailSafe_Handler(TMR_ERR_CODE);
    }
  }
  if (STL_SCH_RunRamTM(&StlRamStatus) != STL_OK)
  {
    FailSafe_Handler(TMR_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlRamStatus!= STL_PARTIAL_PASSED)
  {
    if (StlRamStatus == STL_PASSED)
    {
      /* 一個視窗測完：Reset->DeInit、推進視窗，下一次重新 Init。 */
      RamResetDeInit();
      STL_RamWindow_Advance();
    }
    else
    {
      FailSafe_Handler(TMR_ERR_CODE);
    }
  }
#ifdef ARTI_FAILING_RAM_TM
  ArtiStop();
#endif

  /* ---------- 時鐘（non-blocking：未就緒 defer，R-11） ---------- */
  StlClkStatus = STL_NOT_TESTED;
  if (STL_RunClockTest(&StlClkStatus, 0U) != STL_OK)
  {
    FailSafe_Handler(CLK_ERR_CODE + DEF_PROG_OFFSET);
  }
  if (StlClkStatus == STL_PASSED)
  {
    s_clk_last_ok_tick = HAL_GetTick();
    s_clk_tick_valid = 1U;
  }
  else if (StlClkStatus == STL_NOT_TESTED)
  {
    /* 太早呼叫、量測未就緒：defer 到下一個節奏，不 FailSafe。
       但連續無新量測超過上限（LSI/TIM16 失效）必須 FailSafe，
       不得無限 defer。tick 差為無號運算，wrap-safe。 */
    if ((s_clk_tick_valid != 0U) &&
        ((uint32_t)(HAL_GetTick() - s_clk_last_ok_tick) >
         STL_CLK_MAX_DEFER_MS))
    {
      FailSafe_Handler(CLK_ERR_CODE);
    }
  }
  else
  {
    FailSafe_Handler(CLK_ERR_CODE);
  }
}
