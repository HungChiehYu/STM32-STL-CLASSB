/* stl_app.h — STL 應用層介面（BL / AP 共用介面，各自實作見 stl_app.c）
 *
 * 流程（UM3166 §4.1 / §7）：Init → Configure → Run →（全部測完）Reset。
 * 任何 STL_OK 以外的回傳（STL_KO）是防禦性編程錯誤，STL_PASSED 以外的
 * TmStatus（STL_FAILED / STL_ERROR）是硬體錯誤，兩者都要進 FailSafe。
 * 檢查順序永遠是：先看 STL_Status_t，再看 STL_TmStatus_t。
*/
#ifndef STL_APP_H
#define STL_APP_H

#include <stdint.h>
#include "stl_user_api.h"
#include "stl_config.h"

#ifdef __cplusplus
extern "C" {
#endif

  /* 最後一次進入 FailSafe 的原因碼（供 debugger 檢視；上電後為 0）。
<100 為測試失敗（TMx_ERR_CODE），>=100 為防禦性編程錯誤（+100）。 */
  extern volatile uint32_t g_stl_fail_code;

  /* Error_Handler 專用故障碼。STL 原廠 HAL_ERR_CODE = 0 與
     g_stl_fail_code 上電初值 0 無法區分（R-28），故本專案另定 16
     （STL TMx 為 10-15）。 */
#define ERROR_HANDLER_ERR_CODE  (16U)

  /* 最近一次故障鎖存的鏡像（RAM2 尾端保留區，見 stl_config.h）：
     g_stl_fault_latch_code 為最後故障碼，g_stl_fault_latch_count 為
     累計進入 FailSafe 次數（跨 IWDG/軟重設保存，斷電不保存）。
     兩者在 STL_AppInit 時由鎖存區讀回（無效/上電亂數時為 0），
     FailSafe 時同步更新。供 debugger/上位機判讀重置原因。 */
  extern volatile uint32_t g_stl_fault_latch_code;
  extern volatile uint32_t g_stl_fault_latch_count;

  /* STL 失敗安全處理（noreturn）：先 __disable_irq()，再鎖存故障碼
     與計數至 RAM2 保留區，然後呼叫 STL_FailSafe_BoardAction
     （此時中斷已關閉，hook 只能做暫存器直寫，不得用 HAL_Delay、
     不得依賴 ISR/排程），最後不餵 IWDG 死等逾時重置；若 IWDG
     尚未啟動（STL_AppInit 之前，如 SystemClock 失敗），改以
     NVIC_SystemReset() 重置，避免永不重置的死迴圈。 */
  __attribute__((noreturn)) void FailSafe_Handler(uint32_t fail_code);

  /* FailSafe 時的板級動作（弱定義，預設為空）：切斷輸出、亮燈、
送 CAN 故障訊框等請在此實作。注意：BL 的 FailSafe 發生在
MX_GPIO_Init() 之前，GPIO 未必可用；AP 的 FET 關斷極性
（CFETOFF/DFETOFF）SPEC 寫法矛盾，確認前不要直接寫 GPIO。
見 CLASSB_INTEGRATION_REPORT.md §8。 */
  void STL_FailSafe_BoardAction(uint32_t fail_code);

  /* 初始化 STL scheduler + 時鐘交叉量測（TIM16 + LSI）。
     合約：必須在 SystemClock_Config() 與 MX_IWDG_Init() 之後、
     其他週邊初始化（GPIO/DMA/I2C/CAN/ADC/SMBus listen）之前呼叫，
     使開機全測在無 DMA/無 listen ISR 干擾下執行（R-02/R-18）。
     IWDG 須先啟動，否則全測期間無看門狗保護。 */
  void STL_AppInit(void);

  /* 開機完整測試：CPU（TM1L/TM7/TMCB）→ Flash → RAM → 時鐘。
任一失敗即 FailSafe，不回傳。BL 版另含 AP Flash 測試。 */
  void STL_RunFullTest(void);

  /* 週期性分段測試：CPU 全測 + Flash/RAM 各推進一個 atomic 步進 + 時鐘。
     僅 AP 在主迴圈以 STL_RT_STEP_PERIOD_MS 節奏呼叫（R-11）；
     時鐘量測未就緒時該步 defer（不 FailSafe），連續 defer 超過
     STL_CLK_MAX_DEFER_MS 才 FailSafe。BL 不做 runtime 測試。 */
  void STL_RunStep(void);

  /* RAM 滑動視窗排除登記（R-10，見 stl_config.h 接線要求）：
     啟動任何 DMA/共享 buffer 前登記其 [start, end]（inclusive）。
     成功回傳 1；參數不合法（start > end、落在 SRAM 測試範圍外、
     與 backup/BMS/故障鎖存保留區重疊）或表已滿回傳 0，此時
     呼叫端不得啟動該 DMA。RunStep 跳過重疊視窗並累計下方計數器，
     被跳過區為診斷覆蓋缺口，須記錄於安全分析。 */
  uint32_t STL_RegisterRamExclusion(uint32_t start, uint32_t end);
  extern volatile uint32_t g_stl_ram_skipped_windows;
  extern volatile uint32_t g_stl_ram_skipped_bytes;

#ifdef __cplusplus
}
#endif

#endif /* STL_APP_H */
