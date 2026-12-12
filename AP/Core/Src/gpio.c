/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    gpio.c
  * @brief   This file provides code for the configuration
  *          of all used GPIO pins.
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
#include "gpio.h"

/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/*----------------------------------------------------------------------------*/
/* Configure GPIO                                                             */
/*----------------------------------------------------------------------------*/
/* USER CODE BEGIN 1 */

/* USER CODE END 1 */

/** Configure pins as
        * Analog
        * Input
        * Output
        * EVENT_OUT
        * EXTI
*/
void MX_GPIO_Init(void)
{

  GPIO_InitTypeDef GPIO_InitStruct = {0};

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, M_TEMP_EN_Pin|M_TEMP_A0_Pin|M_TEMP_A1_Pin|M_TEMP_A2_Pin
                          |M_LED_Pin|M_CAN_SHDN_Pin|M_DC_LATCH_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, M_DIV_EN_Pin|M_FUSE_EN_Pin|M_BQ_RST_SHUT_Pin|BQ_CFETOFF_Pin
                          |M_BMS_FAULT_OUT_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, BQ_DFETOFF_Pin|M_BQ_WAKE_Pin|M_BLEED_Pin|M_PDSG_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pins : M_SYS_PRES_L_Pin BQ_DCHG_Pin BQ_DDSG_Pin M_BUTTON_IN_Pin */
  GPIO_InitStruct.Pin = M_SYS_PRES_L_Pin|BQ_DCHG_Pin|BQ_DDSG_Pin|M_BUTTON_IN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pins : M_TEMP_EN_Pin M_TEMP_A0_Pin M_TEMP_A1_Pin M_TEMP_A2_Pin
                           M_LED_Pin M_CAN_SHDN_Pin M_DC_LATCH_Pin */
  GPIO_InitStruct.Pin = M_TEMP_EN_Pin|M_TEMP_A0_Pin|M_TEMP_A1_Pin|M_TEMP_A2_Pin
                          |M_LED_Pin|M_CAN_SHDN_Pin|M_DC_LATCH_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : M_DIV_EN_Pin M_FUSE_EN_Pin M_BQ_RST_SHUT_Pin BQ_CFETOFF_Pin
                           M_BMS_FAULT_OUT_Pin */
  GPIO_InitStruct.Pin = M_DIV_EN_Pin|M_FUSE_EN_Pin|M_BQ_RST_SHUT_Pin|BQ_CFETOFF_Pin
                          |M_BMS_FAULT_OUT_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : M_BQ_ALERT_Pin M_BMS_FAULT_IN_Pin */
  GPIO_InitStruct.Pin = M_BQ_ALERT_Pin|M_BMS_FAULT_IN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pins : BQ_DFETOFF_Pin M_BQ_WAKE_Pin M_BLEED_Pin M_PDSG_Pin */
  GPIO_InitStruct.Pin = BQ_DFETOFF_Pin|M_BQ_WAKE_Pin|M_BLEED_Pin|M_PDSG_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pin : M_BQ_REG1_Pin */
  GPIO_InitStruct.Pin = M_BQ_REG1_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(M_BQ_REG1_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : M_BMS_12V_EN_Pin */
  GPIO_InitStruct.Pin = M_BMS_12V_EN_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(M_BMS_12V_EN_GPIO_Port, &GPIO_InitStruct);

}

/* USER CODE BEGIN 2 */

/* USER CODE END 2 */
