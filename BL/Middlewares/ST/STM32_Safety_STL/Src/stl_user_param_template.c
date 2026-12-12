/*
  ******************************************************************************
  * @file    stl_user_param_template.c
  * @author  MCD Application Team
  * @brief   STL User parameters
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2023 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include <stdint.h>
#include <string.h>


/* Private typedef -----------------------------------------------------------*/

/* Private defines -----------------------------------------------------------*/

/******************************************************************************/
/*       CUSTOMIZABLE PART: you can add missing STM32L4 devices below         */
/******************************************************************************/
/* FLASH configuration -- L496RG / dual-bank project adaptation (2026-12-10)
   ROM range is BANK 1 ONLY: 0x08000000-0x0807FFFF (512 x 1 KB sections).
   Bank 2 (0x08080000-0x080FFFFF) is NEVER part of the STL ROM range:
   its head (0x08080000-0x08097FFF) holds Rollback / SEC AUDIT / CANopen NVM /
   DATA FLASH (SPEC FLASH LAYOUT), its tail holds the OTA application, and
   both would be corrupted by a CRC area placed at the end of a 1 MB ROM
   range. The shared CRC area is therefore at the end of Bank 1:
   CRC_START = 0x0807F800 (2048 bytes, 512 sections x 4 B).
   BL sections 0-95 use slots 0x0807F800-0x0807F97F, AP sections 96-511 use
   slots 0x0807F980-0x0807FFFF. Both projects share these two defines so
   that the BL can test the AP flash with the same CRC lookup (UM3166
   Fig.4, Example 2: CRC slot = CRC_START + (program_start - ROM_START)
   / section_size * 4). See CLASSB_INTEGRATION_REPORT.md §3. */
#define STL_ROM_START_ADDR (0x08000000UL) /* customizable */
#if defined (STM32L476xx)
#define STL_ROM_END_ADDR   (0x080FFFFFUL) /* customizable */ /* 1 Mbytes */
#elif defined (STM32L496xx)
#define STL_ROM_END_ADDR   (0x0807FFFFUL) /* customizable */ /* Bank 1, 512 Kbytes */
#else
#error "please add your device ROM end address"
#endif
/******************************************************************************/
/*       !!!!!!!   NON CUSTOMIZABLE PART: DON'T MODIFY CODE BELOW   !!!!!     */
/******************************************************************************/

/* TM RAM Backup Buffer configuration */
/* the size is fixed to 8 * 32-bit words due to STL design constraint */
/* !! don't change this value !! */
#define STL_TM_RAM_BCKP_BUF_SZ (8UL)
/* User shall locate the buffer in RAM */
/* The RAM backup buffer is placed in "backup_buffer_section". */
/* "backup_buffer_section" section is defined in scatter file */


/* Private macros ------------------------------------------------------------*/

/* Private variables ---------------------------------------------------------*/

/* Global variables ----------------------------------------------------------*/
uint32_t STL_RomStart = STL_ROM_START_ADDR;
uint32_t STL_RomEnd = STL_ROM_END_ADDR;
#ifdef STL_DISABLE_RAM_BCKUP_BUF
uint32_t *STL_pRamTmBckUpBuf = NULL; /* no Backup Buffer */
#else
#if defined ( __ICCARM__ )
uint32_t STL_aRamTmBckUpBuf[STL_TM_RAM_BCKP_BUF_SZ] @ "backup_buffer_section";
#elif defined ( __CC_ARM ) || defined(__GNUC__) || (defined (__ARMCC_VERSION) && (__ARMCC_VERSION >= 6010050))
uint32_t STL_aRamTmBckUpBuf[STL_TM_RAM_BCKP_BUF_SZ] __attribute__((section("backup_buffer_section")));
#endif /*  __ICCARM__ */
uint32_t *STL_pRamTmBckUpBuf = (uint32_t *)STL_aRamTmBckUpBuf;
#endif /* STL_DISABLE_RAM_BCKUP_BUF */

/* Private function prototypes -----------------------------------------------*/

/* Functions Definition ------------------------------------------------------*/
