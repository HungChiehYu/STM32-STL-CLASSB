/* sha256_host_test.c — 主機端驗證（非目標碼，不進 CubeIDE 建置）
 *
 * 用法（見 tools/verify_sha256.py，或手動）：
 *   gcc -O2 -Wall -Wextra -I../BL/Core/Inc sha256_host_test.c \
 *       ../BL/Core/Src/sha256.c -o /tmp/sha256_host_test
 *   /tmp/sha256_host_test                  # 只跑測試向量
 *   /tmp/sha256_host_test <file>           # 另雜湊一個檔案並印出 digest
 *
 * 測試向量（FIPS 180-4 / NIST）：
 *   ""            -> e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855
 *   "abc"         -> ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
 *   56-byte "abcdbcdecdef..." -> 248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1
 *   1,000,000 x "a" -> cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0
 * 其中 1,000,000 個 'a' 會跨越多個 update() 呼叫（分段餵入），
 * 驗證 streaming / 緩衝邏輯；另以 1 KB chunk 餵入驗證 BL 的用法。
 */
#include "sha256.h"
#include "ap_header.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void to_hex(const uint8_t *digest, char *out)
{
  static const char hexd[] = "0123456789abcdef";
  uint32_t i;

  for (i = 0U; i < SHA256_DIGEST_SIZE; ++i)
  {
    out[i * 2U] = hexd[(digest[i] >> 4U) & 0xFU];
    out[i * 2U + 1U] = hexd[digest[i] & 0xFU];
  }
  out[SHA256_DIGEST_SIZE * 2U] = '\0';
}

static int check_vector(const char *name, const uint8_t *msg, size_t len,
                        const char *expected)
{
  uint8_t digest[SHA256_DIGEST_SIZE];
  char hex[SHA256_DIGEST_SIZE * 2U + 1U];

  sha256_compute(msg, len, digest);
  to_hex(digest, hex);
  if (strcmp(hex, expected) == 0)
  {
    printf("PASS %s: %s\n", name, hex);
    return 0;
  }
  printf("FAIL %s: got %s, want %s\n", name, hex, expected);
  return 1;
}

/* fwSize 單一來源驗證矩陣（見 BL/Core/Inc/ap_header.h，定案 2026-12-10）：
   fwSize 只讀 header+76（PTE+12，script 為準）；header+72 是 version，
   不參與長度決策。max_len = 423,424（STL 安全上限，終點 0x0807F7FF），
   max_end = 0x0807F7FF，code_start = 0x08018200。
   檢查：fwSize 合理（!=0、<= max_len、為 4 的倍數）且終點 <= max_end。
   另測：+72 放一個看似合理的 decoy 值時，解析結果不受影響。 */
static int check_resolve(const char *name, uint32_t len76,
                         uint32_t want_ok, uint32_t want_end)
{
  uint32_t got_end = 0xDEADBEEFU;
  uint32_t got_ok = AP_ComputeApEnd(0x08018200U, len76, 423424U,
                                    0x0807F7FFU, &got_end);

  if ((got_ok == want_ok) &&
      ((want_ok == 0U) || (got_end == want_end)))
  {
    printf("PASS resolve %s: ok=%u end=0x%08X\n", name,
           (unsigned)got_ok, (unsigned)got_end);
    return 0;
  }
  printf("FAIL resolve %s: got ok=%u end=0x%08X, want ok=%u end=0x%08X\n",
         name, (unsigned)got_ok, (unsigned)got_end,
         (unsigned)want_ok, (unsigned)want_end);
  return 1;
}

int main(int argc, char **argv)
{
  int failures = 0;
  uint8_t digest[SHA256_DIGEST_SIZE];
  char hex[SHA256_DIGEST_SIZE * 2U + 1U];
  static const char msg56[] =
    "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
  sha256_ctx_t ctx;
  uint8_t chunk[1024];
  uint32_t i;
  uint32_t remaining;

  failures += check_vector("empty", (const uint8_t *)"", 0U,
    "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

  /* fwSize 單一來源驗證矩陣（共 9 組；+76 為準，+72 為 version，
     本矩陣不讀 +72，另見 verify_sha256.py 的 decoy 測試）。 */
  failures += check_resolve("at-76-normal", 31908U, 1U, 0x08018200U + 31908U - 1U);
  failures += check_resolve("at-76-zero", 0U, 0U, 0U);
  failures += check_resolve("at-76-ff-unprogrammed", 0xFFFFFFFFU, 0U, 0U);
  failures += check_resolve("at-76-over-max", 424960U, 0U, 0U);
  failures += check_resolve("at-76-at-max", 423424U, 1U, 0x0807F7FFU);
  failures += check_resolve("at-76-just-over-max", 423428U, 0U, 0U);
  failures += check_resolve("at-76-not-multiple-of-4", 31907U, 0U, 0U);
  failures += check_resolve("at-76-len-1", 1U, 0U, 0U);
  failures += check_resolve("at-76-min-4", 4U, 1U, 0x08018203U);
  failures += check_vector("abc", (const uint8_t *)"abc", 3U,
    "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  failures += check_vector("56-byte", (const uint8_t *)msg56, 56U,
    "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

  /* 1,000,000 個 'a'：以 1 KB chunk 分段餵入（與 BL_VerifyApSha256 同用法）。 */
  memset(chunk, 'a', sizeof(chunk));
  sha256_init(&ctx);
  remaining = 1000000U;
  while (remaining > 0U)
  {
    uint32_t n = (remaining > sizeof(chunk)) ? (uint32_t)sizeof(chunk) : remaining;
    sha256_update(&ctx, chunk, n);
    remaining -= n;
  }
  sha256_final(&ctx, digest);
  to_hex(digest, hex);
  if (strcmp(hex,
      "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0") == 0)
  {
    printf("PASS 1M-a-chunked: %s\n", hex);
  }
  else
  {
    printf("FAIL 1M-a-chunked: got %s\n", hex);
    failures++;
  }

  /* 單一 byte 邊界：'a' x 55 / 56 / 64 / 65 的填充邊界以 one-shot 驗證，
     期望值由 Python hashlib 在 verify_sha256.py 內交叉比對（此處只印出）。 */
  for (i = 0U; i < 4U; ++i)
  {
    static const uint32_t lens[4] = {55U, 56U, 64U, 65U};
    uint32_t len = lens[i];
    uint8_t *buf = (uint8_t *)malloc(len);
    if (buf == NULL)
    {
      return 2;
    }
    memset(buf, 'a', len);
    sha256_compute(buf, len, digest);
    free(buf);
    to_hex(digest, hex);
    printf("BOUNDARY len=%u: %s\n", (unsigned)len, hex);
  }

  if (argc > 1)
  {
    /* 雜湊一個檔案（例如合成的 AP code 區），供 Python 交叉比對。 */
    FILE *f = fopen(argv[1], "rb");
    size_t n;
    if (f == NULL)
    {
      printf("FAIL cannot open %s\n", argv[1]);
      return 2;
    }
    sha256_init(&ctx);
    while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0U)
    {
      sha256_update(&ctx, chunk, n);
    }
    (void)fclose(f);
    sha256_final(&ctx, digest);
    to_hex(digest, hex);
    printf("FILE %s: %s\n", argv[1], hex);
  }

  if (failures == 0)
  {
    printf("ALL VECTORS PASS\n");
    return 0;
  }
  printf("%d VECTOR(S) FAILED\n", failures);
  return 1;
}
