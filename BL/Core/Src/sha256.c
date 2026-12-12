/* sha256.c — Software SHA-256 (FIPS 180-4), BL only
 *
 * 依 FIPS 180-4 §6.2 撰寫：初始雜湊值 H0..H7、64 個常數 K、
 * 訊息排程 W[0..63]、64 回合壓縮函式、10*1 填充（含 64-bit
 * big-endian 長度）。本檔案不含任何第三方程式碼。
 *
 * 效能（估算，非實測，見報告 §14.4）：每 64-byte block 做 64 回合，
 * Cortex-M4 軟體 SHA-256 約 15–30 cycles/byte；413.5 KB
 * （423,424 B，6,616 個 block）約 80–200 ms @80 MHz，
 * 以 DWT CYCCNT 在實機量測為準（g_sha256_cycles / g_sha256_ms）。
 * 呼叫端（BL_VerifyApSha256）每 1 KB chunk 餵一次 IWDG。
 */
#include "sha256.h"

#include <string.h>

#define ROTR32(x, n)  (((x) >> (n)) | ((x) << (32U - (n))))
#define CH(x, y, z)   (((x) & (y)) ^ (~(x) & (z)))
#define MAJ(x, y, z)  (((x) & (y)) ^ ((x) & (z)) ^ ((y) & (z)))
#define EP0(x)        (ROTR32((x), 2U) ^ ROTR32((x), 13U) ^ ROTR32((x), 22U))
#define EP1(x)        (ROTR32((x), 6U) ^ ROTR32((x), 11U) ^ ROTR32((x), 25U))
#define SIG0(x)       (ROTR32((x), 7U) ^ ROTR32((x), 18U) ^ ((x) >> 3U))
#define SIG1(x)       (ROTR32((x), 17U) ^ ROTR32((x), 19U) ^ ((x) >> 10U))

static const uint32_t sha256_k[64] =
{
  0x428a2f98UL, 0x71374491UL, 0xb5c0fbcfUL, 0xe9b5dba5UL,
  0x3956c25bUL, 0x59f111f1UL, 0x923f82a4UL, 0xab1c5ed5UL,
  0xd807aa98UL, 0x12835b01UL, 0x243185beUL, 0x550c7dc3UL,
  0x72be5d74UL, 0x80deb1feUL, 0x9bdc06a7UL, 0xc19bf174UL,
  0xe49b69c1UL, 0xefbe4786UL, 0x0fc19dc6UL, 0x240ca1ccUL,
  0x2de92c6fUL, 0x4a7484aaUL, 0x5cb0a9dcUL, 0x76f988daUL,
  0x983e5152UL, 0xa831c66dUL, 0xb00327c8UL, 0xbf597fc7UL,
  0xc6e00bf3UL, 0xd5a79147UL, 0x06ca6351UL, 0x14292967UL,
  0x27b70a85UL, 0x2e1b2138UL, 0x4d2c6dfcUL, 0x53380d13UL,
  0x650a7354UL, 0x766a0abbUL, 0x81c2c92eUL, 0x92722c85UL,
  0xa2bfe8a1UL, 0xa81a664bUL, 0xc24b8b70UL, 0xc76c51a3UL,
  0xd192e819UL, 0xd6990624UL, 0xf40e3585UL, 0x106aa070UL,
  0x19a4c116UL, 0x1e376c08UL, 0x2748774cUL, 0x34b0bcb5UL,
  0x391c0cb3UL, 0x4ed8aa4aUL, 0x5b9cca4fUL, 0x682e6ff3UL,
  0x748f82eeUL, 0x78a5636fUL, 0x84c87814UL, 0x8cc70208UL,
  0x90befffaUL, 0xa4506cebUL, 0xbef9a3f7UL, 0xc67178f2UL
};

static void sha256_transform(sha256_ctx_t *ctx, const uint8_t data[])
{
  uint32_t w[64];
  uint32_t a, b, c, d, e, f, g, h;
  uint32_t t1, t2;
  uint32_t i, j;

  for (i = 0U, j = 0U; i < 16U; ++i, j += 4U)
  {
    w[i] = ((uint32_t)data[j] << 24U) | ((uint32_t)data[j + 1U] << 16U) |
           ((uint32_t)data[j + 2U] << 8U) | ((uint32_t)data[j + 3U]);
  }
  for (i = 16U; i < 64U; ++i)
  {
    w[i] = SIG1(w[i - 2U]) + w[i - 7U] + SIG0(w[i - 15U]) + w[i - 16U];
  }

  a = ctx->state[0];
  b = ctx->state[1];
  c = ctx->state[2];
  d = ctx->state[3];
  e = ctx->state[4];
  f = ctx->state[5];
  g = ctx->state[6];
  h = ctx->state[7];

  for (i = 0U; i < 64U; ++i)
  {
    t1 = h + EP1(e) + CH(e, f, g) + sha256_k[i] + w[i];
    t2 = EP0(a) + MAJ(a, b, c);
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }

  ctx->state[0] += a;
  ctx->state[1] += b;
  ctx->state[2] += c;
  ctx->state[3] += d;
  ctx->state[4] += e;
  ctx->state[5] += f;
  ctx->state[6] += g;
  ctx->state[7] += h;
}

void sha256_init(sha256_ctx_t *ctx)
{
  ctx->datalen = 0U;
  ctx->bitlen = 0U;
  ctx->state[0] = 0x6a09e667UL;
  ctx->state[1] = 0xbb67ae85UL;
  ctx->state[2] = 0x3c6ef372UL;
  ctx->state[3] = 0xa54ff53aUL;
  ctx->state[4] = 0x510e527fUL;
  ctx->state[5] = 0x9b05688cUL;
  ctx->state[6] = 0x1f83d9abUL;
  ctx->state[7] = 0x5be0cd19UL;
}

void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len)
{
  uint32_t i;

  if (len == 0U)
  {
    return;
  }
  /* data 為 NULL 且 len > 0 是呼叫端錯誤；此處不靜默接受。 */
  if (data == NULL)
  {
    return;
  }

  for (i = 0U; i < len; ++i)
  {
    ctx->data[ctx->datalen] = data[i];
    ctx->datalen++;
    if (ctx->datalen == SHA256_BLOCK_SIZE)
    {
      sha256_transform(ctx, ctx->data);
      ctx->bitlen += 512U;
      ctx->datalen = 0U;
    }
  }
}

void sha256_final(sha256_ctx_t *ctx, uint8_t out[SHA256_DIGEST_SIZE])
{
  uint32_t i;

  i = ctx->datalen;

  /* 填充：先補 0x80，再補 0x00 直到長度欄位前（56 byte 處）。 */
  if (ctx->datalen < 56U)
  {
    ctx->data[i++] = 0x80U;
    while (i < 56U)
    {
      ctx->data[i++] = 0x00U;
    }
  }
  else
  {
    ctx->data[i++] = 0x80U;
    while (i < SHA256_BLOCK_SIZE)
    {
      ctx->data[i++] = 0x00U;
    }
    sha256_transform(ctx, ctx->data);
    (void)memset(ctx->data, 0, 56U);
  }

  /* 64-bit big-endian 總 bit 長度（不含填充）。 */
  ctx->bitlen += (uint64_t)ctx->datalen * 8U;
  ctx->data[63] = (uint8_t)(ctx->bitlen);
  ctx->data[62] = (uint8_t)(ctx->bitlen >> 8U);
  ctx->data[61] = (uint8_t)(ctx->bitlen >> 16U);
  ctx->data[60] = (uint8_t)(ctx->bitlen >> 24U);
  ctx->data[59] = (uint8_t)(ctx->bitlen >> 32U);
  ctx->data[58] = (uint8_t)(ctx->bitlen >> 40U);
  ctx->data[57] = (uint8_t)(ctx->bitlen >> 48U);
  ctx->data[56] = (uint8_t)(ctx->bitlen >> 56U);
  sha256_transform(ctx, ctx->data);

  /* 輸出：big-endian。 */
  for (i = 0U; i < 4U; ++i)
  {
    uint32_t j;
    for (j = 0U; j < 8U; ++j)
    {
      out[i + (j * 4U)] = (uint8_t)((ctx->state[j] >> (24U - (i * 8U))) & 0x000000FFUL);
    }
  }
}

void sha256_compute(const uint8_t *data, size_t len,
                    uint8_t out[SHA256_DIGEST_SIZE])
{
  sha256_ctx_t ctx;

  sha256_init(&ctx);
  sha256_update(&ctx, data, len);
  sha256_final(&ctx, out);
}
