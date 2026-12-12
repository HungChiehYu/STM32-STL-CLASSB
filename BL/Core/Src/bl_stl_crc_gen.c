/* bl_stl_crc_gen.c — BL 在 OTA 後自行生成 STL Flash CRC（僅 BL）
 *
 * 設計與認證論述見 OTA_STL_CRC_DESIGN.md；介面約束見 bl_stl_crc_gen.h。
 * 本模組未接上 BL 開機流程（STL 全測 -> header 基本檢查 -> 跳 AP；
 * 本階段 STL only，SHA256 已移除，模組未啟用），
 * 未來 OTA 流程的接線點見設計文件 §6。
 *
 * 實作要點：
 *   - 軟體 CRC32-IEEE 生成期望值（與 STL 的硬體 CRC 互相獨立，
 *     避免共同原因失效）；可選硬體 CRC 交叉比對，設定與 stl_util.c
 *     相同（POL 0x04C11DB7、INIT 0xFFFFFFFF、輸入 word-reverse、
 *     輸出 reverse），比對前保存、比對後恢復 CRC 周邊與 RCC 時鐘
 *     設定，不干擾 STL。
 *   - 所有 CRC 先算完進 RAM buffer 才動 Flash；硬體比對不一致時
 *     直接回傳、Flash 完全未被觸碰。
 *   - CRC 區位於 bank 最後一個 2 KB page（Bank1 0x0807F800-
 *     0x0807FFFF / Bank2 0x080FF800-0x080FFFFF）。AP slot 自
 *     +0x180 起（section 96），與 BL slot（+0x000..+0x17F）共用
 *     同一 page：Bank1 重寫 AP CRC 若需擦頁，會連 BL slot 一起
 *     擦掉，必須備份整頁、擦除、還原（見 header 的
 *     ALLOW_ERASE_PRESERVE 旗標與設計文件 §5 的斷電風險）。
 *     Bank2 的 BL slot 對應區未使用（應為 0xFF），OTA 流程若已
 *     擦除該 page，本模組偵測 slot 全 0xFF 後直接程式化、不擦頁。
 *   - L4 Flash 以 doubleword（64-bit）程式化，slot 位址須 8 B 對齊；
 *     section 數為奇數時最後一個 doubleword 的高 32-bit 填
 *     0xFFFFFFFF（維持未使用 slot 為擦除狀態）。
 *   - 擦頁 / 程式化期間關中斷（保存 / 恢復 PRIMASK），每 section
 *     與程式化迴圈中餵 IWDG；寫入後逐一 readback 驗證。
 */
#include "bl_stl_crc_gen.h"

#ifndef BL_STL_CRC_GEN_HOST_TEST
#include "main.h"
#include "stl_config.h"
#include "ap_header.h"
#include "stm32l4xx_hal.h"
#include <string.h>
#endif

#define BL_STL_CRC_GEN_HEADER_SIZE   (512U)
#define BL_STL_CRC_GEN_SECTION_SIZE  (1024U)
/* fwSize 上限：AP code 終點 0x0807F7FF（Bank1）/ 0x080FF7FF（Bank2），
   即 0x08018200 + 423424 - 1 = 0x0807F7FF。與 stl_app.c /
   ap_header.h 的有效性規則一致，不可侵入 CRC 區。 */
#define BL_STL_CRC_GEN_FW_SIZE_MAX   (423424U)
/* 最大 section 數：(512 + 423424) / 1024 = 414（section 96..509）。 */
#define BL_STL_CRC_GEN_MAX_SECTIONS  (414U)
#define BL_STL_CRC_GEN_PAGE_SIZE     (0x800U) /* L496 Flash page = 2 KB */
#define BL_STL_CRC_GEN_BANK1_BASE    (0x08000000UL)
#define BL_STL_CRC_GEN_BANK2_BASE    (0x08080000UL)
#define BL_STL_CRC_GEN_FLASH_END     (0x080FFFFFUL)

volatile uint32_t g_bl_stl_crc_gen_last_status = 0U;
volatile uint32_t g_bl_stl_crc_gen_sections = 0U;

/* ------------------------------------------------------------------ */
/* 純函式：軟體 CRC32-IEEE 與 section 切分（host 測試共用）            */
/* ------------------------------------------------------------------ */
uint32_t BL_StlCrcGen_Crc32Sw(const uint8_t *data, uint32_t len)
{
  uint32_t crc = 0xFFFFFFFFUL;
  if (data == NULL)
  {
    return 0U; /* len==0 的空 CRC 亦為 0；NULL+len>0 為呼叫端錯誤 */
  }
  uint32_t i;
  uint32_t bit;

  for (i = 0U; i < len; ++i)
  {
    crc ^= (uint32_t)data[i];
    for (bit = 0U; bit < 8U; ++bit)
    {
      /* reflected poly 0xEDB88320（= 0x04C11DB7 的 bit 反轉） */
      crc = (crc >> 1) ^ (0xEDB88320UL & (uint32_t)(-(int32_t)(crc & 1U)));
    }
  }
  return crc ^ 0xFFFFFFFFUL;
}

uint32_t BL_StlCrcGen_SectionCount(uint32_t fw_size)
{
  uint32_t total;
  if (fw_size > BL_STL_CRC_GEN_FW_SIZE_MAX)
  {
    return 0U; /* 超限/防加法溢位（R-16） */
  }
  total = BL_STL_CRC_GEN_HEADER_SIZE + fw_size;
  return (total + BL_STL_CRC_GEN_SECTION_SIZE - 1U) /
         BL_STL_CRC_GEN_SECTION_SIZE;
}

uint32_t BL_StlCrcGen_SectionLen(uint32_t fw_size, uint32_t index)
{
  uint32_t total;
  uint32_t offset;
  if ((fw_size > BL_STL_CRC_GEN_FW_SIZE_MAX) ||
      (index > BL_STL_CRC_GEN_MAX_SECTIONS))
  {
    return 0U; /* 超限/防乘法溢位（R-16） */
  }
  total = BL_STL_CRC_GEN_HEADER_SIZE + fw_size;
  offset = index * BL_STL_CRC_GEN_SECTION_SIZE;

  if (offset >= total)
  {
    return 0U;
  }
  /* 最後一個不完整 section 只算到 FW 結尾，不補 0xFF（STL / -sl 行為） */
  return ((total - offset) > BL_STL_CRC_GEN_SECTION_SIZE)
             ? BL_STL_CRC_GEN_SECTION_SIZE
             : (total - offset);
}

#ifndef BL_STL_CRC_GEN_HOST_TEST

extern IWDG_HandleTypeDef hiwdg; /* iwdg.c */

static uint32_t s_crc_buf[BL_STL_CRC_GEN_MAX_SECTIONS];
static uint8_t s_page_buf[BL_STL_CRC_GEN_PAGE_SIZE];

static BL_StlCrcGen_Status_t Fail(BL_StlCrcGen_Status_t st)
{
  g_bl_stl_crc_gen_last_status = (uint32_t)st;
  return st;
}

/* 硬體 CRC 交叉比對：設定與 STL stl_util.c 相同，保存 / 恢復周邊狀態。
   data 須 4 B 對齊、len 為 4 的倍數（header 512 + fwSize 為 4 的倍數，
   每個 section 長度皆為 4 的倍數）。 */
static uint32_t HwCrc32(const uint8_t *data, uint32_t len)
{
  const uint32_t *words = (const uint32_t *)data;
  uint32_t nwords = len / 4U;
  uint32_t i;
  uint32_t result;
  uint32_t saved_ahb1enr = RCC->AHB1ENR;
  uint32_t saved_cr;
  uint32_t saved_init;
  uint32_t saved_pol;
  uint8_t saved_idr;

  RCC->AHB1ENR |= RCC_AHB1ENR_CRCEN;
  saved_cr = CRC->CR;
  saved_init = CRC->INIT;
  saved_pol = CRC->POL;
  saved_idr = CRC->IDR;

  CRC->CR |= CRC_CR_RESET;
  CRC->IDR = 0U;
  CRC->CR = CRC_CR_REV_OUT | CRC_CR_REV_IN; /* 輸出 reverse + 輸入 word-reverse */
  CRC->INIT = 0xFFFFFFFFUL;
  CRC->POL = 0x04C11DB7UL;
  CRC->CR |= CRC_CR_RESET;
  for (i = 0U; i < nwords; ++i)
  {
    CRC->DR = words[i];
  }
  result = CRC->DR;

  CRC->CR |= CRC_CR_RESET;
  CRC->IDR = saved_idr;
  CRC->CR = saved_cr;
  CRC->INIT = saved_init;
  CRC->POL = saved_pol;
  if ((saved_ahb1enr & RCC_AHB1ENR_CRCEN) == 0U)
  {
    RCC->AHB1ENR &= ~RCC_AHB1ENR_CRCEN;
  }
  return result;
}

/* 範圍必須完整落在 Flash 內且不溢位，否則回傳 0（視為未擦除，
   呼叫端將走擦頁授權檢查或回錯誤）；逐 byte 處理尾端，絕不
   讀取 addr+len 之外（R-16：舊版 len 非 4 倍數時可能越界讀）。 */
static uint32_t RangeIsErased(uint32_t addr, uint32_t len)
{
  const uint8_t *p = (const uint8_t *)addr;
  uint32_t i;
  if ((len == 0U) || (addr < BL_STL_CRC_GEN_BANK1_BASE) ||
      (addr > BL_STL_CRC_GEN_FLASH_END) ||
      ((len - 1U) > (BL_STL_CRC_GEN_FLASH_END - addr)))
  {
    return 0U;
  }
  for (i = 0U; i < len; ++i)
  {
    if (p[i] != 0xFFU)
    {
      return 0U;
    }
  }
  return 1U;
}

BL_StlCrcGen_Status_t BL_StlCrcGen_ForApImage(const BL_StlCrcGen_Params_t *params)
{
  uint32_t sections;
  uint32_t slot_bytes;
  uint32_t slot_end;      /* inclusive */
  uint32_t fw_end;        /* inclusive */
  uint32_t page_base;
  uint32_t i;
  uint32_t need_erase;
  uint32_t primask;
  HAL_StatusTypeDef hal_st;

  g_bl_stl_crc_gen_sections = 0U;

  /* ---- 1. 參數與介面約束檢查（未驗證絕不生成 CRC） ---- */
  if (params == NULL)
  {
    return Fail(BL_STL_CRC_GEN_ERR_PARAM);
  }
  if (params->verified_token != BL_STL_CRC_GEN_VERIFIED_TOKEN)
  {
    return Fail(BL_STL_CRC_GEN_ERR_NOT_VERIFIED);
  }
  /* 參數白名單（R-16）：僅兩組合法 header/fw/slot 組合。任意
     對齊位址（含 RAM）一律拒絕，不靠後續範圍檢查兜底。 */
  if (!(((params->header_addr == 0x08018000UL) &&
         (params->fw_start_addr == 0x08018200UL) &&
         (params->crc_slot_addr == 0x0807F980UL)) ||
        ((params->header_addr == 0x08098000UL) &&
         (params->fw_start_addr == 0x08098200UL) &&
         (params->crc_slot_addr == 0x080FF980UL))))
  {
    return Fail(BL_STL_CRC_GEN_ERR_PARAM);
  }
  if ((params->flags & ~(BL_STL_CRC_GEN_FLAG_HW_CROSSCHECK |
                          BL_STL_CRC_GEN_FLAG_ALLOW_ERASE_PRESERVE)) != 0U)
  {
    return Fail(BL_STL_CRC_GEN_ERR_PARAM); /* 未知 flag 位元 */
  }
  if (AP_FwSizeIsValid(params->fw_size, BL_STL_CRC_GEN_FW_SIZE_MAX) == 0U)
  {
    return Fail(BL_STL_CRC_GEN_ERR_RANGE);
  }
  /* 加法溢位檢查（白名單+fw_size 上限下本已安全，仍防禦性檢查）。 */
  if (((params->fw_size - 1U) >
       (0xFFFFFFFFUL - params->fw_start_addr)))
  {
    return Fail(BL_STL_CRC_GEN_ERR_RANGE);
  }
  fw_end = params->fw_start_addr + params->fw_size - 1U;
  sections = BL_StlCrcGen_SectionCount(params->fw_size);
  if ((sections == 0U) || (sections > BL_STL_CRC_GEN_MAX_SECTIONS))
  {
    return Fail(BL_STL_CRC_GEN_ERR_RANGE);
  }
  slot_bytes = sections * 4U;
  if ((slot_bytes - 1U) > (0xFFFFFFFFUL - params->crc_slot_addr))
  {
    return Fail(BL_STL_CRC_GEN_ERR_RANGE);
  }
  slot_end = params->crc_slot_addr + slot_bytes - 1U;
  /* FW 不可侵入 CRC slot、slot 不可超出 Flash、slot 須在單一 page 內
     （擦頁時整頁備份 / 還原的防護邊界）。 */
  if ((fw_end >= params->crc_slot_addr) ||
      (slot_end > BL_STL_CRC_GEN_FLASH_END) ||
      ((params->crc_slot_addr & ~(BL_STL_CRC_GEN_PAGE_SIZE - 1U)) !=
       (slot_end & ~(BL_STL_CRC_GEN_PAGE_SIZE - 1U))))
  {
    return Fail(BL_STL_CRC_GEN_ERR_RANGE);
  }
  /* header 與 slot 須在同一 bank（Bank1 AP / Bank2 OTA 不可混搭）。 */
  if (((params->header_addr >= BL_STL_CRC_GEN_BANK2_BASE) ? 1U : 0U) !=
      ((params->crc_slot_addr >= BL_STL_CRC_GEN_BANK2_BASE) ? 1U : 0U))
  {
    return Fail(BL_STL_CRC_GEN_ERR_PARAM);
  }

  /* ---- 2. 重查 header（防呼叫端傳錯映像 / 未灌 header） ---- */
  if ((*(volatile uint32_t *)(params->header_addr + STL_AP_HDR_MAGIC_OFF) !=
       STL_AP_HDR_MAGIC_APPH) ||
      (*(volatile uint32_t *)(params->header_addr + STL_AP_HDR_SIGALGO_OFF) !=
       STL_AP_SIGALGO_ECDSA_SHA256) ||
      (*(volatile uint32_t *)(params->header_addr + STL_AP_HDR_SECCNT_OFF) == 0U) ||
      (*(volatile uint32_t *)(params->header_addr + STL_AP_HDR_LENGTH_OFF) !=
       params->fw_size) ||
      (*(volatile uint32_t *)(params->header_addr + STL_AP_HDR_FWSTART_OFF) !=
       STL_AP_CODE_START))
  {
    return Fail(BL_STL_CRC_GEN_ERR_HEADER);
  }

  /* ---- 3. 逐 section 算軟體 CRC（可選硬體交叉比對），先全算完 ---- */
  for (i = 0U; i < sections; ++i)
  {
    const uint8_t *sect = (const uint8_t *)(params->header_addr +
                                            i * BL_STL_CRC_GEN_SECTION_SIZE);
    uint32_t len = BL_StlCrcGen_SectionLen(params->fw_size, i);
    s_crc_buf[i] = BL_StlCrcGen_Crc32Sw(sect, len);
    if ((params->flags & BL_STL_CRC_GEN_FLAG_HW_CROSSCHECK) != 0U)
    {
      if (HwCrc32(sect, len) != s_crc_buf[i])
      {
        return Fail(BL_STL_CRC_GEN_ERR_HW_MISMATCH); /* Flash 未被觸碰 */
      }
    }
    HAL_IWDG_Refresh(&hiwdg);
  }
  g_bl_stl_crc_gen_sections = sections;

  /* ---- 4. 寫入 Flash slot ---- */
  page_base = params->crc_slot_addr & ~(BL_STL_CRC_GEN_PAGE_SIZE - 1U);
  /* doubleword 程式化實際觸及的範圍（含奇數 section 的 pad 字）
     必須在 Flash 內，RangeIsErased 不得越界讀（R-16）。 */
  if ((((slot_bytes + 7U) & ~7U) - 1U) >
      (BL_STL_CRC_GEN_FLASH_END - params->crc_slot_addr))
  {
    return Fail(BL_STL_CRC_GEN_ERR_RANGE);
  }
  need_erase = (RangeIsErased(params->crc_slot_addr,
                              (slot_bytes + 7U) & ~7U) == 0U) ? 1U : 0U;

  if (need_erase != 0U)
  {
    /* 備份整頁；slot 以外有非 0xFF 資料（Bank1 的 BL slot）且
       呼叫端未授權擦除還原時，拒絕執行、不擦頁。 */
    uint32_t slot_off = params->crc_slot_addr - page_base;
    uint32_t preserve_non_ff = 0U;
    (void)memcpy(s_page_buf, (const void *)page_base,
                 BL_STL_CRC_GEN_PAGE_SIZE);
    for (i = 0U; i < BL_STL_CRC_GEN_PAGE_SIZE; ++i)
    {
      if (((i < slot_off) || (i >= slot_off + slot_bytes)) &&
          (s_page_buf[i] != 0xFFU))
      {
        preserve_non_ff = 1U;
        break;
      }
    }
    if ((preserve_non_ff != 0U) &&
        ((params->flags & BL_STL_CRC_GEN_FLAG_ALLOW_ERASE_PRESERVE) == 0U))
    {
      return Fail(BL_STL_CRC_GEN_ERR_ERASE_PRESERVE);
    }
#if (BL_STL_CRC_GEN_ALLOW_BANK1_ERASE_PRESERVE == 0)
    /* R-09 護欄：Bank1 erase-preserve 預設禁止，即使 flag 已設定。
       斷電遺失 BL CRC 的風險未處置前不得啟用（見 header）。 */
    if ((preserve_non_ff != 0U) &&
        (params->header_addr < BL_STL_CRC_GEN_BANK2_BASE))
    {
      return Fail(BL_STL_CRC_GEN_ERR_ERASE_PRESERVE);
    }
#endif
    /* 把新 CRC 併入頁面映像，擦除後整頁還原（全 0xFF 的
       doubleword 跳過程式化，維持擦除狀態）。 */
    (void)memcpy(&s_page_buf[slot_off], s_crc_buf, slot_bytes);
  }

  primask = __get_PRIMASK();
  __disable_irq();
  hal_st = HAL_FLASH_Unlock();
  if (hal_st != HAL_OK)
  {
    __set_PRIMASK(primask);
    return Fail(BL_STL_CRC_GEN_ERR_FLASH_UNLOCK);
  }
  if ((hal_st == HAL_OK) && (need_erase != 0U))
  {
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t page_error = 0U;
    uint32_t bank_base = (page_base >= BL_STL_CRC_GEN_BANK2_BASE)
                             ? BL_STL_CRC_GEN_BANK2_BASE
                             : BL_STL_CRC_GEN_BANK1_BASE;
    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.Banks = (bank_base == BL_STL_CRC_GEN_BANK2_BASE)
                      ? FLASH_BANK_2 : FLASH_BANK_1;
    erase.Page = (page_base - bank_base) / BL_STL_CRC_GEN_PAGE_SIZE;
    erase.NbPages = 1U;
    HAL_IWDG_Refresh(&hiwdg);
    hal_st = HAL_FLASHEx_Erase(&erase, &page_error);
    if (hal_st != HAL_OK)
    {
      HAL_StatusTypeDef lock_st = HAL_FLASH_Lock();
      __set_PRIMASK(primask);
      return Fail((lock_st != HAL_OK) ? BL_STL_CRC_GEN_ERR_FLASH_LOCK
                                      : BL_STL_CRC_GEN_ERR_FLASH_ERASE);
    }
  }
  if (hal_st == HAL_OK)
  {
    uint32_t addr;
    uint32_t count;
    const uint8_t *src;
    if (need_erase != 0U)
    {
      addr = page_base;
      count = BL_STL_CRC_GEN_PAGE_SIZE / 8U;
      src = s_page_buf;
    }
    else
    {
      addr = params->crc_slot_addr;
      count = (slot_bytes + 7U) / 8U;
      src = (const uint8_t *)s_crc_buf;
    }
    for (i = 0U; i < count; ++i)
    {
      uint64_t dw;
      (void)memcpy(&dw, &src[i * 8U], sizeof(dw));
      if ((need_erase != 0U) && (dw == 0xFFFFFFFFFFFFFFFFULL))
      {
        continue; /* 維持擦除狀態 */
      }
      if ((need_erase == 0U) && (i == count - 1U) &&
          ((slot_bytes & 0x7U) != 0U))
      {
        dw |= 0xFFFFFFFF00000000ULL; /* 奇數 section：高字填 0xFFFFFFFF */
      }
      hal_st = HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD,
                                 addr + i * 8U, dw);
      if (hal_st != HAL_OK)
      {
        break;
      }
      if ((i & 0x3FU) == 0U)
      {
        HAL_IWDG_Refresh(&hiwdg);
      }
    }
  }
  {
    HAL_StatusTypeDef lock_st = HAL_FLASH_Lock();
    __set_PRIMASK(primask);
    if (hal_st != HAL_OK)
    {
      return Fail(BL_STL_CRC_GEN_ERR_FLASH_PROGRAM);
    }
    if (lock_st != HAL_OK)
    {
      return Fail(BL_STL_CRC_GEN_ERR_FLASH_LOCK);
    }
  }

  /* ---- 5. Readback 驗證（slot 內容；擦頁還原時含保留區） ---- */
  for (i = 0U; i < sections; ++i)
  {
    if (*(volatile uint32_t *)(params->crc_slot_addr + i * 4U) != s_crc_buf[i])
    {
      return Fail(BL_STL_CRC_GEN_ERR_READBACK);
    }
  }
  if (need_erase != 0U)
  {
    if (memcmp((const void *)page_base, s_page_buf,
               BL_STL_CRC_GEN_PAGE_SIZE) != 0)
    {
      return Fail(BL_STL_CRC_GEN_ERR_READBACK);
    }
  }

  HAL_IWDG_Refresh(&hiwdg);
  g_bl_stl_crc_gen_last_status = (uint32_t)BL_STL_CRC_GEN_OK;
  return BL_STL_CRC_GEN_OK;
}

#endif /* BL_STL_CRC_GEN_HOST_TEST */
