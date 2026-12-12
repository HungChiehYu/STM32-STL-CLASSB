/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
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

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32l4xx_hal.h"

#include "stm32_config_stack.h"
/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
__attribute__((noreturn)) void Error_Handler(void); /* 進 FailSafe，不回傳（R-12）；CubeMX 再生後須保留 noreturn */

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define M_SYS_PRES_L_Pin GPIO_PIN_13
#define M_SYS_PRES_L_GPIO_Port GPIOC
#define M_TEMP_EN_Pin GPIO_PIN_2
#define M_TEMP_EN_GPIO_Port GPIOA
#define M_TEMP_A0_Pin GPIO_PIN_3
#define M_TEMP_A0_GPIO_Port GPIOA
#define M_TEMP_A1_Pin GPIO_PIN_4
#define M_TEMP_A1_GPIO_Port GPIOA
#define M_TEMP_A2_Pin GPIO_PIN_5
#define M_TEMP_A2_GPIO_Port GPIOA
#define M_DIV_EN_Pin GPIO_PIN_2
#define M_DIV_EN_GPIO_Port GPIOB
#define M_FUSE_EN_Pin GPIO_PIN_10
#define M_FUSE_EN_GPIO_Port GPIOB
#define M_BQ_RST_SHUT_Pin GPIO_PIN_11
#define M_BQ_RST_SHUT_GPIO_Port GPIOB
#define M_BQ_ALERT_Pin GPIO_PIN_12
#define M_BQ_ALERT_GPIO_Port GPIOB
#define BQ_SCL_Pin GPIO_PIN_13
#define BQ_SCL_GPIO_Port GPIOB
#define BQ_SDA_Pin GPIO_PIN_14
#define BQ_SDA_GPIO_Port GPIOB
#define BQ_CFETOFF_Pin GPIO_PIN_15
#define BQ_CFETOFF_GPIO_Port GPIOB
#define BQ_DFETOFF_Pin GPIO_PIN_6
#define BQ_DFETOFF_GPIO_Port GPIOC
#define BQ_DCHG_Pin GPIO_PIN_7
#define BQ_DCHG_GPIO_Port GPIOC
#define BQ_DDSG_Pin GPIO_PIN_8
#define BQ_DDSG_GPIO_Port GPIOC
#define M_BQ_WAKE_Pin GPIO_PIN_9
#define M_BQ_WAKE_GPIO_Port GPIOC
#define M_BQ_REG1_Pin GPIO_PIN_8
#define M_BQ_REG1_GPIO_Port GPIOA
#define M_LED_Pin GPIO_PIN_9
#define M_LED_GPIO_Port GPIOA
#define M_CAN_SHDN_Pin GPIO_PIN_10
#define M_CAN_SHDN_GPIO_Port GPIOA
#define M_DC_LATCH_Pin GPIO_PIN_15
#define M_DC_LATCH_GPIO_Port GPIOA
#define M_BUTTON_IN_Pin GPIO_PIN_10
#define M_BUTTON_IN_GPIO_Port GPIOC
#define M_BLEED_Pin GPIO_PIN_11
#define M_BLEED_GPIO_Port GPIOC
#define M_PDSG_Pin GPIO_PIN_12
#define M_PDSG_GPIO_Port GPIOC
#define M_BMS_12V_EN_Pin GPIO_PIN_2
#define M_BMS_12V_EN_GPIO_Port GPIOD
#define M_BMS_FAULT_IN_Pin GPIO_PIN_3
#define M_BMS_FAULT_IN_GPIO_Port GPIOB
#define M_BMS_FAULT_OUT_Pin GPIO_PIN_4
#define M_BMS_FAULT_OUT_GPIO_Port GPIOB
#define SMB_SCL_Pin GPIO_PIN_6
#define SMB_SCL_GPIO_Port GPIOB
#define SMB_SDA_Pin GPIO_PIN_7
#define SMB_SDA_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
