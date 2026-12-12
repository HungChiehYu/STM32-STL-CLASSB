/* bl_stl_crc_gen_host_test.c — BL_StlCrcGen 純函式 host 端測試
 *
 * 編譯與執行（在 L496RG_ClassB/ 下）：
 *   gcc -std=c11 -Wall -Wextra -Werror -DBL_STL_CRC_GEN_HOST_TEST \
 *     -IBL/Core/Inc tools/bl_stl_crc_gen_host_test.c \
 *     BL/Core/Src/bl_stl_crc_gen.c -o /tmp/bl_stl_crc_gen_host_test
 *   /tmp/bl_stl_crc_gen_host_test /tmp/synth_ap.bin /tmp/synth_crc.bin
 * 再與 tools/stl_crc.py 交叉比對（合成映像 base = header 0x08018000，
 * fwSize = 5000，section 96 起）：
 *   python3 tools/stl_crc.py calc --bin /tmp/synth_ap.bin \
 *     --base 0x08018000 --rom-start 0x08000000 --rom-end 0x0807FFFF \
 *     --out /tmp/synth_crc_py.bin --report /tmp/synth_crc_py.txt
 *   cmp /tmp/synth_crc.bin /tmp/synth_crc_py.bin
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bl_stl_crc_gen.h"

static int failures = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { printf("FAIL: %s (line %d)\n", msg, __LINE__); ++failures; } \
  } while (0)

int main(int argc, char **argv)
{
  /* R-22: strict arguments - the synthetic-image outputs are part of
     the test, silently skipping them must not PASS. */
  if (argc != 3)
  {
    fprintf(stderr, "usage: %s <synth_ap.bin> <synth_crc.bin>\n", argv[0]);
    return 2;
  }
  /* 已知向量（CRC32-IEEE / binascii.crc32） */
  CHECK(BL_StlCrcGen_Crc32Sw((const uint8_t *)"", 0) == 0x00000000UL, "empty");
  CHECK(BL_StlCrcGen_Crc32Sw((const uint8_t *)"123456789", 9) == 0xCBF43926UL,
        "123456789");
  CHECK(BL_StlCrcGen_Crc32Sw((const uint8_t *)"abc", 3) == 0x352441C2UL, "abc");

  /* section 切分邊界：total = 512 + fwSize */
  CHECK(BL_StlCrcGen_SectionCount(4) == 1, "count fw=4");
  CHECK(BL_StlCrcGen_SectionLen(4, 0) == 516, "len fw=4 s0");
  CHECK(BL_StlCrcGen_SectionLen(4, 1) == 0, "len fw=4 s1 oob");
  CHECK(BL_StlCrcGen_SectionCount(512) == 1, "count fw=512");
  CHECK(BL_StlCrcGen_SectionLen(512, 0) == 1024, "len fw=512 s0 full");
  CHECK(BL_StlCrcGen_SectionCount(516) == 2, "count fw=516");
  CHECK(BL_StlCrcGen_SectionLen(516, 1) == 4, "len fw=516 last partial");
  CHECK(BL_StlCrcGen_SectionCount(423424) == 414, "count fw=max");
  CHECK(BL_StlCrcGen_SectionLen(423424, 413) == 1024, "len fw=max last full");
  CHECK(BL_StlCrcGen_SectionLen(423424, 414) == 0, "len fw=max oob");

  /* 合成映像：512 B header + 5000 B FW，pattern 可重現。
     輸出映像與逐 section CRC blob，供 stl_crc.py 交叉比對。 */
  {

    const uint32_t fw_size = 5000;
    const uint32_t total = 512 + fw_size;
    uint8_t *img = (uint8_t *)malloc(total);
    uint32_t sections = BL_StlCrcGen_SectionCount(fw_size);
    uint32_t i;
    FILE *f;
    if (img == NULL) { printf("FAIL: malloc\n"); return 1; }
    for (i = 0; i < total; ++i)
    {
      img[i] = (uint8_t)((i * 31U + (i >> 3) + 7U) & 0xFFU);
    }
    f = fopen(argv[1], "wb");
    if ((f == NULL) || (fwrite(img, 1, total, f) != total)) { return 1; }
    fclose(f);
    f = fopen(argv[2], "wb");
    if (f == NULL) { return 1; }
    for (i = 0; i < sections; ++i)
    {
      uint32_t crc = BL_StlCrcGen_Crc32Sw(
          img + i * 1024U, BL_StlCrcGen_SectionLen(fw_size, i));
      uint8_t le[4] = {(uint8_t)crc, (uint8_t)(crc >> 8),
                       (uint8_t)(crc >> 16), (uint8_t)(crc >> 24)};
      if (fwrite(le, 1, 4, f) != 4) { return 1; }
      printf("section %u len %u crc 0x%08X\n", i,
             BL_StlCrcGen_SectionLen(fw_size, i), crc);
    }
    fclose(f);
    free(img);
    CHECK(sections == 6, "synth sections"); /* 5512 B -> 6 sections */
  }

  if (failures != 0)
  {
    printf("HOST TEST FAIL (%d)\n", failures);
    return 1;
  }
  printf("HOST TEST PASS\n");
  return 0;
}
