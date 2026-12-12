/* sha256.h — Software SHA-256 (FIPS 180-4), BL only
 *
 * 用途：STM32L496RG 沒有硬體 HASH 周邊（stm32l496xx.h 無 HASH_TypeDef /
 * HASH_BASE，Cube HAL 也無 stm32l4xx_hal_hash.h；硬體 HASH 只在
 * STM32L4A6xx / L48x），BL 驗證 AP image 必須用軟體 SHA-256。
 * 本檔案為依 FIPS 180-4 標準自行撰寫的實作（無第三方程式碼），
 * 只有 init / update / final 三個函式與一個 one-shot 包裝，
 * 不依賴 mbedTLS / ST crypto library，不進 AP 專案。
 *
 * 測試向量見 tools/sha256_host_test.c（空字串、"abc"、56-byte、
 * 1,000,000 個 'a'），並與 Python hashlib 交叉比對。
 */
#ifndef SHA256_H
#define SHA256_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SHA256_DIGEST_SIZE  (32U)
#define SHA256_BLOCK_SIZE   (64U)

typedef struct
{
  uint32_t state[8];              /* H0..H7 */
  uint64_t bitlen;                /* 已餵入的總 bit 數 */
  uint8_t  data[SHA256_BLOCK_SIZE];
  uint32_t datalen;               /* data[] 內已緩衝的 byte 數（< 64） */
} sha256_ctx_t;

void sha256_init(sha256_ctx_t *ctx);
void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len);
void sha256_final(sha256_ctx_t *ctx, uint8_t out[SHA256_DIGEST_SIZE]);

/* One-shot：data 可為 NULL 僅當 len == 0。 */
void sha256_compute(const uint8_t *data, size_t len,
                    uint8_t out[SHA256_DIGEST_SIZE]);

#ifdef __cplusplus
}
#endif

#endif /* SHA256_H */
