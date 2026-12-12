
/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    app_x-cube-smbus.c
  * @brief   This file provides code for the configuration
  *          of the I2C instances.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2022 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

#include "app_x-cube-smbus.h"

void MX_SMBus_PMBus_Stack_Process()
{
  /* this function is a sanity check on the stack context */
  /* optional but may help implementation robustness */
  MX_SMBUS_Error_Check(pcontext);
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */
}

void MX_SMBus_PMBus_Stack_Init()
{
  uint32_t      index;
  uint8_t*      piobuf;

  MX_STACK_SMBUS_Init();

  piobuf = STACK_SMBUS_GetBuffer( pcontext );

  /* initializing the IO buffer */
  /* this part is optional */
  if (piobuf != NULL )
  {
    for (index = 0U; index < STACK_NBYTE_SIZE; index++)
    {
      piobuf[index] = (uint8_t)index;
    }
  }
/* USER CODE BEGIN 1 */

/* USER CODE END 1 */
}

