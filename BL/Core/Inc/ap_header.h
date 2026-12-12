/* ap_header.h — AP header 的 fwSize 單一來源解析（BL 專用，純函式，無 HAL 依賴）
 *
 * 定案（2026-12-10，使用者確認，見報告 §3.5）：
 *   LENGTH 以 patch_ap_header.ps1 為準：fw_size 在 header+76（PTE+12），
 *   version 在 header+72（PTE+8，僅顯示 / 記錄，不參與長度決策）。
 *   SPEC FLASH LAYOUT PTE 表把 LENGTH / VERSION 寫反了，以 script 為準。
 *   雙候選防禦邏輯（AP_ResolveLength、g_ap_length_source、
 *   g_ap_len_at72 / g_ap_len_at76）已於同日移除，不再存在。
 *
 * fwSize 語意（script 與 SPEC 一致）：fwSize = 從 FW Start Addr
 * （0x08018200）起的 AP 程式長度（bytes），即 AP image 尾端 -
 * 0x08018200。
 *
 * 有效性規則（BL 採用即 FailSafe，不靜默接受）：
 *   fwSize 不為 0、<= max_len、為 4 的倍數，且終點
 *   （0x08018200 + fwSize - 1）<= max_end（0x0807F7FF，STL CRC 區之前）。
 *   注意 script 的 MaxSize = 424960 / FwEndMax = 0x0807FFFF 會蓋掉
 *   STL CRC 區，BL 以 423,424 B（終點 0x0807F7FF）為準（見報告 §14.5）。
 */
#ifndef AP_HEADER_H
#define AP_HEADER_H

#include <stdint.h>
#include <stddef.h> /* NULL */

#ifdef __cplusplus
extern "C" {
#endif

/* 單一 fwSize 欄位偏移（相對 header 起點 0x08018000）。 */
#define AP_HDR_FWSIZE_OFF         (76U)   /* PTE+12，script 寫 fw_size */
#define AP_HDR_VERSION_OFF        (72U)   /* PTE+8，僅顯示 / 記錄 */

/* fwSize 是否為合理長度：>= 8（至少容納 SP+Reset 向量，R-15）、
   <= max_len、為 4 的倍數。 */
static inline uint32_t AP_FwSizeIsValid(uint32_t len, uint32_t max_len)
{
  return ((len >= 8U) && (len <= max_len) && ((len & 0x3U) == 0U)) ? 1U : 0U;
}

/* 由 code 起點與 fwSize 算出 AP 終點。成功時 *out_end 為終點位址，
   回傳 1；fwSize 不合理或終點超過 max_end 時回傳 0，*out_end 不變。 */
static inline uint32_t AP_ComputeApEnd(uint32_t code_start, uint32_t len,
                                       uint32_t max_len, uint32_t max_end,
                                       uint32_t *out_end)
{
  uint32_t end;

  if (out_end == NULL)
  {
    return 0U;
  }
  if (AP_FwSizeIsValid(len, max_len) == 0U)
  {
    return 0U;
  }
  /* 位址加法溢位檢查（R-28）：len >= 8 已由上式保證。 */
  if ((len - 1U) > (0xFFFFFFFFUL - code_start))
  {
    return 0U;
  }
  end = code_start + len - 1U;
  if (end > max_end)
  {
    return 0U;
  }
  *out_end = end;
  return 1U;
}

#ifdef __cplusplus
}
#endif

#endif /* AP_HEADER_H */
