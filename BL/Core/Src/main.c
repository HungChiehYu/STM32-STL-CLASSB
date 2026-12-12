/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "can.h"
#include "crc.h"
#include "iwdg.h"
#include "rtc.h"
#include "tim.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
/* Class B STL (X-CUBE-CLASSB-L4 V4.0.1)：見 Core/Inc/stl_config.h、
   Core/Src/stl_app.c。include 放在 USER CODE 區，CubeMX 再生不洗掉（R-13）。 */
#include "stl_app.h"
#include "stl_config.h"
#include "ap_header.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
__attribute__((section(".noinit"))) uint8_t g_bms_record[256];
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
static void BL_JumpToApplication(void);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */
  /* 安全順序（R-18）：IWDG 先啟動，STL 開機全測在 GPIO/CAN/TIM6/
     RTC/CRC 等周邊初始化之前執行，避免 CAN NVIC 等 ISR 干擾
     RAM March C。下方 CubeMX 產生的周邊 init 保留為 framework
     （BL 跳轉前不依賴它們；跳轉時 HAL_DeInit + 清 NVIC）。
     其中 MX_IWDG_Init 會以相同參數再執行一次（CubeMX 產生區，
     再生穩定），效果為重新整理 IWDG 計數。 */
  MX_IWDG_Init();
  STL_AppInit();
  STL_RunFullTest();
  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_CAN1_Init();
  MX_TIM6_Init();
  MX_IWDG_Init();
  MX_RTC_Init();
  MX_CRC_Init();
  /* USER CODE BEGIN 2 */
  /* STL 開機全測已在 SysInit 區、周邊初始化之前完成（見上）。 */
  /* 本階段 STL only（2026-12-11 使用者決策）：SHA256/ECDSA 已移除，
     未來階段再加回。STL 全測已含 AP header 基本檢查（MAGIC、
     fwSize header+76 合法、fw_startaddr）與 AP Flash CRC 測試；
     sig_algo/security_counter 本階段不檢查、不阻擋跳轉。 */
  BL_JumpToApplication();   /* 內含 AP 向量表檢查；檢查失敗進 FailSafe */
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  if (HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure LSE Drive Capability
  */
  HAL_PWR_EnableBkUpAccess();
  __HAL_RCC_LSEDRIVE_CONFIG(RCC_LSEDRIVE_LOW);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSI|RCC_OSCILLATORTYPE_HSE
                              |RCC_OSCILLATORTYPE_LSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.LSEState = RCC_LSE_ON;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 1;
  RCC_OscInitStruct.PLL.PLLN = 20;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */
/**
  * @brief  跳轉至 Application（向量表在 0x08018200）。
  * @note   BL/AP 跳轉介面合約（R-01，二擇一選定 BL 側負責）：
  *         BL 在跳轉前停止 SysTick、HAL_DeInit() 重置周邊、清除
  *         全部 NVIC enable/pending 與 SysTick/PendSV pending、
  *         設定 VTOR 與 MSP，最後 __enable_irq() 後立即跳轉。
  *         因 NVIC 來源全關且 SysTick 已停，enable 與跳轉之間
  *         不會有中斷向量到 AP handler。AP 因此以 PRIMASK=0
  *         進入，HAL_Init/SystemClock/STL 時鐘量測的 TIM16 ISR
  *         可正常執行；AP 入口不另行 __enable_irq()，合約變更
  *         須 BL/AP 同步修改。IWDG 一旦啟動無法關閉，AP 須持續
  *         餵狗（AP 主迴圈以 STL 節奏餵）。
  *         向量表驗證綁已驗證 fwSize（R-15）：fwSize >= 8 且
  *         合法、Reset 去 Thumb 後落在 [FW_START, FW_START+fwSize)、
  *         SP 8-byte 對齊且落在 SRAM1 合法 stack 範圍。
  *         任一檢查失敗進 FailSafe，不跳轉。
  */
static void BL_JumpToApplication(void)
{
  uint32_t fw_size = *(volatile uint32_t *)(STL_AP_HEADER_ADDR +
                                            STL_AP_HDR_LENGTH_OFF);
  uint32_t ap_end = 0U;
  uint32_t ap_sp = *(volatile uint32_t *)STL_AP_CODE_START;
  uint32_t ap_reset = *(volatile uint32_t *)(STL_AP_CODE_START + 4U);
  uint32_t reset_addr = ap_reset & ~1UL;
  uint32_t i;
  void (*pAppEntry)(void);

  /* fwSize 至少容納 SP+Reset 兩個向量，且終點不侵入 CRC 區。 */
  if ((fw_size < 8U) ||
      (AP_ComputeApEnd(STL_AP_CODE_START, fw_size,
                       (STL_AP_FLASH_END_MAX - STL_AP_CODE_START + 1U),
                       STL_AP_FLASH_END_MAX, &ap_end) == 0U))
  {
    FailSafe_Handler(TMF_ERR_CODE);
  }
  /* SP：8-byte 對齊（AAPCS）、在 SRAM1 內且高於 backup buffer。
     AP linker _estack 為 SRAM1 尾端 0x20040000，合約僅允許 SRAM1。 */
  if (((ap_sp & 0x7U) != 0U) ||
      (ap_sp <= (0x20000000UL + STL_RAM_BACKUP_BUF_SIZE)) ||
      (ap_sp > 0x20040000UL))
  {
    FailSafe_Handler(TMF_ERR_CODE);
  }
  /* Reset：須為 Thumb 位址，去 Thumb 後落在已驗證映像範圍內。 */
  if (((ap_reset & 0x1U) == 0U) ||
      (reset_addr < STL_AP_CODE_START) ||
      (reset_addr >= (STL_AP_CODE_START + fw_size)))
  {
    FailSafe_Handler(TMF_ERR_CODE);
  }

  __disable_irq();
  /* 停止 SysTick（HAL_DeInit 不處理 SysTick），清其 pending。 */
  SysTick->CTRL = 0U;
  SysTick->VAL = 0U;
  (void)HAL_DeInit(); /* 重置 APB/AHB 周邊（TIM16/CAN/GPIO/CRC 等） */
  /* 清除全部 NVIC enable 與 pending（L4 IRQ 數 < 8*32，全寫安全）。 */
  for (i = 0U; i < 8U; ++i)
  {
    NVIC->ICER[i] = 0xFFFFFFFFUL;
    NVIC->ICPR[i] = 0xFFFFFFFFUL;
  }
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
  __DSB();
  __ISB();
  SCB->VTOR = STL_AP_CODE_START;
  __set_CONTROL(0U); /* thread mode、特權、使用 MSP */
  __ISB();
  __set_MSP(ap_sp);
  pAppEntry = (void (*)(void))ap_reset;
  __enable_irq(); /* 合約：AP 以 PRIMASK=0 進入（見上） */
  pAppEntry();
  while (1)
  {
  }
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
__attribute__((noreturn)) void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* 統一進 FailSafe（R-12）：鎖存故障碼+計數、板級 hook；
     IWDG 已啟動則等逾時重置，尚未啟動（如 SystemClock 失敗）
     則由 FailSafe 系統重置，不留永不重置的死迴圈。noreturn。 */
  FailSafe_Handler(ERROR_HANDLER_ERR_CODE);
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
