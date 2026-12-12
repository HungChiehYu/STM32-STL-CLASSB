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
#include "adc.h"
#include "can.h"
#include "crc.h"
#include "dma.h"
#include "i2c.h"
#include "iwdg.h"
#include "rtc.h"
#include "tim.h"
#include "gpio.h"
#include "app_x-cube-smbus.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
/* Class B STL (X-CUBE-CLASSB-L4 V4.0.1)：見 Core/Inc/stl_config.h、
   Core/Src/stl_app.c。include 放在 USER CODE 區，CubeMX 再生不洗掉（R-13）。
   跳轉合約（R-01）：BL 跳轉前清 pending 並 __enable_irq()，AP 以
   PRIMASK=0 進入，本檔不另行開啟中斷。 */
#include "stl_app.h"
#include "stl_config.h"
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
/* STL 主迴圈節奏（R-11）：下一次 STL_RunStep 的 HAL tick。 */
static uint32_t s_next_stl_tick = 0U;
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
void PeriphCommonClock_Config(void);
/* USER CODE BEGIN PFP */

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

  /* Configure the peripherals common clocks */
  PeriphCommonClock_Config();

  /* USER CODE BEGIN SysInit */
  /* AP 向量表在 0x08018200（FW 起始位置；0x08018000 是 512 B header）。
     主要設定在 .cproject 的 USER_VECT_TAB_ADDRESS /
     VECT_TAB_OFFSET=0x18200（SystemInit 時設定 VTOR），此處為
     CubeMX 安全的防禦性重設：若 .cproject 的 define 在 CubeMX 再生
     時遺失，main() 仍會把 VTOR 修正回 0x08018200。正常經 BL 跳轉
     進入時 VTOR 已是 0x08018200，此行為 no-op。 */
  SCB->VTOR = 0x08018200UL;
  /* 安全順序（R-02/R-18）：IWDG 先啟動，STL 開機全測在 GPIO/DMA/
     I2C/CAN/ADC/CRC 與 SMBus listen 之前執行，RAM March C 不受
     DMA/ISR 干擾，SMBus 不在全測期間 listen。下方 CubeMX 產生
     的 MX_IWDG_Init 會以相同參數再執行一次（再生穩定）。
     注意：全測期間 GPIO 尚未初始化，輸出為重置狀態；板級須以
     pull 電阻保證重置狀態安全，FET 極性定案前不宣稱已證明。 */
  MX_IWDG_Init();
  STL_AppInit();
  STL_RunFullTest();
  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_I2C2_Init();
  MX_CAN1_Init();
  MX_TIM6_Init();
  MX_I2C3_Init();
  MX_IWDG_Init();
  MX_RTC_Init();
  MX_ADC1_Init();
  MX_ADC2_Init();
  MX_CRC_Init();
  MX_I2C1_SMBUS_Init(); /* R-02：SMBus stack 使用 hsmbus1 前必須先初始化 I2C1（.ioc 已列此函式，CubeMX 再生須保留此呼叫且在 stack init 之前） */
  MX_SMBus_PMBus_Stack_Init();
  /* USER CODE BEGIN 2 */
  /* STL 開機全測已在 SysInit 區、周邊與 SMBus listen 之前完成。
     ADC DMA 目前未啟動（無 HAL_ADC_Start_DMA）；日後啟動前須先
     STL_RegisterRamExclusion() 登記 buffer（見 stl_config.h）。 */
  s_next_stl_tick = HAL_GetTick() + STL_RT_STEP_PERIOD_MS;
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

  MX_SMBus_PMBus_Stack_Process();
    /* USER CODE BEGIN 3 */
    /* Class B STL 週期性分段測試節奏（R-11）：以 HAL_GetTick
       （SysTick 1 ms）每 STL_RT_STEP_PERIOD_MS 執行一次 RunStep，
       SMBus Process 在節奏之間持續執行。IWDG 只在 RunStep 成功
       返回後餵（健康證明），不無條件每圈餵；若 SMBus Process
       或 tick 停滯，IWDG 逾時重置。FTTI 未定案，週期為可設定
       值，不宣稱診斷間隔合格（見 stl_config.h）。 */
    {
      uint32_t now_tick = HAL_GetTick();
      if ((int32_t)(now_tick - s_next_stl_tick) >= 0)
      {
        STL_RunStep();
        HAL_IWDG_Refresh(&hiwdg);
        /* 以現在為基準排下一次，避免落後時連續追趕造成突發負載。 */
        s_next_stl_tick = now_tick + STL_RT_STEP_PERIOD_MS;
      }
    }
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
  RCC_OscInitStruct.PLL.PLLN = 8;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV4;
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

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_0) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief Peripherals Common Clock Configuration
  * @retval None
  */
void PeriphCommonClock_Config(void)
{
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the peripherals clock
  */
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_ADC;
  PeriphClkInit.AdcClockSelection = RCC_ADCCLKSOURCE_PLLSAI1;
  PeriphClkInit.PLLSAI1.PLLSAI1Source = RCC_PLLSOURCE_HSE;
  PeriphClkInit.PLLSAI1.PLLSAI1M = 1;
  PeriphClkInit.PLLSAI1.PLLSAI1N = 8;
  PeriphClkInit.PLLSAI1.PLLSAI1P = RCC_PLLP_DIV2;
  PeriphClkInit.PLLSAI1.PLLSAI1Q = RCC_PLLQ_DIV2;
  PeriphClkInit.PLLSAI1.PLLSAI1R = RCC_PLLR_DIV2;
  PeriphClkInit.PLLSAI1.PLLSAI1ClockOut = RCC_PLLSAI1_ADC1CLK;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */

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
