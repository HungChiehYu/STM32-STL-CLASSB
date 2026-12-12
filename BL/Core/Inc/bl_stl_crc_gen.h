/* bl_stl_crc_gen.h — BL 在 OTA 後自行生成 STL Flash CRC（僅 BL）
 *
 * 決策（2026-12-11，使用者選定，見 OTA_STL_CRC_DESIGN.md）：
 * OTA 只有一個 .bin（512 B header + FW）。BL 把映像寫入目標 bank 後，
 * 先有映像驗證（未來階段的 SHA256/ECDSA），通過後才逐 1 KB section 以軟體
 * CRC32 生成 STL 期望 CRC，寫入該 bank 尾端的 AP CRC slot，再由
 * 呼叫端跑 STL Flash 測試，通過後才可標記映像有效 / 切換 bank。
 *
 * 本模組目前「可呼叫但未接上 OTA 流程」：BL 開機流程
 * （STL 全測 -> header 基本檢查 -> 跳 AP）完全不變；本階段
 * STL only，SHA256 已移除，本模組未啟用，OTA 接收協議、
 * bank 切換方式（BFB2 vs 固定跳轉）、有效旗標位置皆未定案，
 * 接線點見 OTA_STL_CRC_DESIGN.md §6。
 *
 * 安全約束（介面層級）：
 *   - 未來 OTA 階段：呼叫端必須在映像驗證（SHA256/ECDSA）通過後，才可傳入
 *     verified_token = BL_STL_CRC_GEN_VERIFIED_TOKEN。未傳入正確
 *     token 時本模組直接回傳錯誤、不碰 Flash。此 token 不是密碼學
 *     證明，而是介面約束：防止「未驗證就生成 CRC」變成套套邏輯
 *     （CRC 與壞映像吻合、STL 永遠測得過）。
 *   - 模組內另行重查 header：MAGIC "APPH"、sig_algo == 1、
 *     security_counter > 0、header 內 fwSize 與參數一致、
 *     header 內 fw_startaddr 為烘焙值 0x08018200（Bank1/Bank2
 *     共用同一 .bin，見 patch_ap_header.ps1 單一映像合約）。
 *   - 所有 CRC 先在 RAM 算完（含可選硬體 CRC 交叉比對）才動 Flash；
 *     任一步失敗都不寫入、不標記有效（標記有效是呼叫端的責任，
 *     且只能在本函式回傳 OK 且 STL Flash 測試通過之後）。
 */
#ifndef BL_STL_CRC_GEN_H
#define BL_STL_CRC_GEN_H

#include <stdint.h>
#include <stddef.h> /* NULL */

#ifdef __cplusplus
extern "C" {
#endif

/* 未來 OTA 階段：呼叫端在映像驗證（SHA256/ECDSA）通過後傳入此值。
   本階段（STL only）模組未接線、未啟用，不得傳入 token 假裝已驗證。
   數值本身無保密性，目的是讓「已驗證」成為明確、可審查的呼叫條件。 */
#define BL_STL_CRC_GEN_VERIFIED_TOKEN (0x56455249UL) /* "VERI" */

/* flags */
#define BL_STL_CRC_GEN_FLAG_HW_CROSSCHECK     (1UL << 0)
/* 目標 slot 非全 0xFF、必須擦除 CRC 所在 page，且該 page 在 slot
   以外還有非 0xFF 資料（典型：Bank1 的 BL CRC slot 與 AP slot
   共用最後一個 2 KB page 0x0807F800-0x0807FFFF）時，呼叫端須
   明確設定此旗標，模組才會「備份整頁 -> 擦除 -> 還原保留區 +
   寫入新 CRC」。未設定時回傳 BL_STL_CRC_GEN_ERR_ERASE_PRESERVE，
   不擦除。注意：擦除與還原之間若斷電，保留區（含 BL CRC slot）
   會遺失，見 OTA_STL_CRC_DESIGN.md §5。Bank2 OTA 的 CRC page
   （0x080FF800-0x080FFFFF）slot 以外應為 0xFF（BL slot 對應區
   未使用），通常不需要此旗標；若 OTA 流程已先擦除該 page，
   寫入時 slot 為全 0xFF，模組直接程式化、不再擦除。 */
#define BL_STL_CRC_GEN_FLAG_ALLOW_ERASE_PRESERVE (1UL << 1)

/* Bank1 erase-preserve 編譯期護欄（R-09）：預設 0 = 禁止。Bank1 的
   AP slot 與 BL slot 共用最後 2 KB page，erase-preserve 在擦除至
   還原完成前斷電會遺失 BL CRC，下次開機 STL Flash 必失敗且僅
   SWD 可救。OTA/bank 切換尚未定案、模組未接線前，不得啟用；
   即使呼叫端設定 ALLOW_ERASE_PRESERVE flag，Bank1 路徑仍回傳
   BL_STL_CRC_GEN_ERR_ERASE_PRESERVE。啟用前必須先完成 journal/
   備份頁或等效斷電復原設計並經 Tier 2 簽核，才可改為 1。
   Bank2 路徑不受此護欄限制（slot 外應為 0xFF，通常不需擦頁）。 */
#ifndef BL_STL_CRC_GEN_ALLOW_BANK1_ERASE_PRESERVE
#define BL_STL_CRC_GEN_ALLOW_BANK1_ERASE_PRESERVE (0)
#endif

typedef enum
{
  BL_STL_CRC_GEN_OK = 0,
  BL_STL_CRC_GEN_ERR_PARAM = 1,          /* 參數為 NULL / 對齊 / 範圍不合法 */
  BL_STL_CRC_GEN_ERR_NOT_VERIFIED = 2,   /* verified_token 不正確，未驗證 */
  BL_STL_CRC_GEN_ERR_HEADER = 3,         /* header MAGIC/sig_algo/fwSize 等不符 */
  BL_STL_CRC_GEN_ERR_RANGE = 4,          /* fwSize 侵入 CRC 區或超過上限 */
  BL_STL_CRC_GEN_ERR_HW_MISMATCH = 5,    /* 軟體 CRC 與硬體 CRC 不一致，未寫入 */
  BL_STL_CRC_GEN_ERR_ERASE_PRESERVE = 6, /* 需擦頁且會影響保留資料，未授權 */
  BL_STL_CRC_GEN_ERR_FLASH_ERASE = 7,    /* HAL_FLASHEx_Erase 失敗 */
  BL_STL_CRC_GEN_ERR_FLASH_PROGRAM = 8,  /* HAL_FLASH_Program 失敗 */
  BL_STL_CRC_GEN_ERR_READBACK = 9,       /* 寫入後 readback 不符 */
  BL_STL_CRC_GEN_ERR_FLASH_UNLOCK = 10,  /* HAL_FLASH_Unlock 失敗（R-16 錯誤區分） */
  BL_STL_CRC_GEN_ERR_FLASH_LOCK = 11     /* HAL_FLASH_Lock 失敗 */
} BL_StlCrcGen_Status_t;

typedef struct
{
  uint32_t header_addr;    /* AP header 起點，須 1 KB 對齊
                              （Bank1 0x08018000 / Bank2 0x08098000） */
  uint32_t fw_start_addr;  /* FW 起點 = header_addr + 512
                              （Bank1 0x08018200 / Bank2 0x08098200） */
  uint32_t fw_size;        /* header+76 的 fwSize，4 的倍數，
                              1..423424（終點不侵入 CRC 區） */
  uint32_t crc_slot_addr;  /* 第一個 section（section 96 對應）的 CRC slot，
                              須 8 B 對齊（L4 以 doubleword 程式化）
                              （Bank1 0x0807F980 / Bank2 0x080FF980） */
  uint32_t verified_token; /* 須為 BL_STL_CRC_GEN_VERIFIED_TOKEN */
  uint32_t flags;          /* BL_STL_CRC_GEN_FLAG_* */
} BL_StlCrcGen_Params_t;

/* 最近一次呼叫的結果（debugger 檢視用）：狀態碼與 section 數。 */
extern volatile uint32_t g_bl_stl_crc_gen_last_status;
extern volatile uint32_t g_bl_stl_crc_gen_sections;

/* 參數白名單（R-16）：僅接受兩組合法組合，其餘回傳 ERR_PARAM：
     Bank1 header 0x08018000 / fw 0x08018200 / slot 0x0807F980；
     Bank2 header 0x08098000 / fw 0x08098200 / slot 0x080FF980。
   OTA/bank 切換方式未定案，本函式不決定切換、不標記有效。
   合約：呼叫前 DMA 必須已停止（本函式遮中斷擦寫 Flash，DMA
   不受 PRIMASK 影響）；遮蔽最壞時間待實測，HAL flash timeout
   依賴的 SysTick 在遮蔽期間不前進，須計入預算。
   security_counter 僅查 > 0，不構成防回滾（R-08）。

   為一包已驗證的 AP 映像生成 STL Flash CRC 並寫入 crc_slot_addr。
   section 切分與 STL / CubeProgrammer -sl 一致：自 header_addr 起
   每 1 KB 一個 section，第一個 section 含 512 B header + 前 512 B FW
   （fwSize < 512 時只到 FW 結尾），最後一個不完整 section 只算到
   FW 結尾（fw_start_addr + fw_size - 1），不補 0xFF。
   成功回傳 BL_STL_CRC_GEN_OK；失敗回傳錯誤碼且不標記有效
   （本函式永遠不標記有效，見檔頭說明）。 */
BL_StlCrcGen_Status_t BL_StlCrcGen_ForApImage(const BL_StlCrcGen_Params_t *params);

/* ---- 純函式（host 端測試用，見 tools/bl_stl_crc_gen_host_test.c） ---- */

/* 軟體 CRC32-IEEE（reflected poly 0xEDB88320、init 0xFFFFFFFF、
   xorout 0xFFFFFFFF），等價於 Python binascii.crc32（tools/stl_crc.py）
   與 STL 硬體 CRC 設定（POL 0x04C11DB7、INIT 0xFFFFFFFF、
   輸入 word-reverse、輸出 reverse，見 stl_util.c）。 */
uint32_t BL_StlCrcGen_Crc32Sw(const uint8_t *data, uint32_t len);

/* 映像（header + FW）的 section 數與第 index 個 section 的長度。
   header_size 固定 512；fw_size 須已通過範圍檢查。回傳 0 表示
   index 超出範圍。 */
uint32_t BL_StlCrcGen_SectionCount(uint32_t fw_size);
uint32_t BL_StlCrcGen_SectionLen(uint32_t fw_size, uint32_t index);

#ifdef __cplusplus
}
#endif

#endif /* BL_STL_CRC_GEN_H */
