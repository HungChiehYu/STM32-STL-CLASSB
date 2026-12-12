/* app_header.h - AP 512 B header definition (R-05)
 *
 * Layout is authoritative from tools/patch_ap_header.ps1 (user-confirmed
 * 2026-12-10): custom_header 64 B + PTE header 448 B at 0x08018000,
 * AP FW/vector table at 0x08018200.
 *   +64  MAGIC "APPH" (0x41505048)     +68  CRC32-IEEE over FW (patched)
 *   +72  version (display only)        +76  fw_size/LENGTH (patched)
 *   +80  fw_startaddr = 0x08018200     +148 security_counter (unused this phase)
 *   +152 sig_algo (unused this phase, patched to 0)
 *   +156 SHA256 field (32 B, unused, zero) +188 signature (64 B, unused, zero)
 *   +24  payload_size (patched) +28 payload CRC16 (patched)
 *   +32  header CRC16 (patched)
 * SPEC PTE table had LENGTH/VERSION swapped; do not use SPEC offsets.
 *
 * TBD (not invented here): custom_header pattern[16]/magic[4]/ver/offset
 * semantics are not defined by the patch script (it only displays them)
 * and no confirmed SPEC values are available in this project, so they
 * are zero until the SPEC owner confirms values. AP_FW_VERSION and the
 * release security_counter policy are likewise release-process values:
 * set them via -D or edit the defaults below before a release build.
 * fw_size/CRC32 initial values are zero on purpose: an unpatched
 * image (fw_size=0) must be rejected by BL, never silently accepted.
 * SHA256/signature fields stay zero this phase (STL only, 2026-12-11);
 * layout is kept so a future SHA256/ECDSA phase needs no relayout.
 */
#ifndef APP_HEADER_H
#define APP_HEADER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef AP_FW_VERSION
#define AP_FW_VERSION (0U) /* TBD: release version, display only (+72) */
#endif
#ifndef AP_SECURITY_COUNTER
#define AP_SECURITY_COUNTER (1U) /* reserved; not checked this phase, anti-rollback policy TBD */
#endif

#define AP_HEADER_SIZE       (512U)
#define AP_HEADER_ADDR       (0x08018000UL)
#define AP_FW_START_ADDR     (0x08018200UL)
#define AP_HDR_MAGIC_APPH    (0x41505048UL) /* "APPH" little-endian */

typedef struct {
  /* custom_header (64 B) */
  uint8_t  pattern[16];        /* +0   TBD, zero (see header comment) */
  uint8_t  custom_magic[4];    /* +16  TBD, zero */
  uint16_t custom_ver;         /* +20  TBD, zero */
  uint16_t custom_offset;      /* +22  TBD, zero */
  uint32_t payload_size;       /* +24  patched: fw_size + 448 */
  uint16_t payload_crc16;      /* +28  patched: CRC-16/CCITT-FALSE */
  uint16_t payload_reserved;   /* +30  zero */
  uint16_t header_crc16;       /* +32  patched: CRC over [0,36) */
  uint16_t header_reserved;    /* +34  zero */
  uint8_t  custom_reserved[28];/* +36..63 zero */
  /* PTE header (448 B) */
  uint32_t magic;              /* +64  "APPH" */
  uint32_t fw_crc32;           /* +68  patched */
  uint32_t version;            /* +72  AP_FW_VERSION */
  uint32_t fw_size;            /* +76  patched, 0 until patched */
  uint32_t fw_startaddr;       /* +80  0x08018200 (both banks) */
  uint8_t  pte_reserved1[64];  /* +84..147 zero */
  uint32_t security_counter;   /* +148 reserved, not checked this phase */
  uint32_t sig_algo;           /* +152 unused this phase, patched to 0 */
  uint8_t  fw_sha256[32];      /* +156 unused this phase, zero */
  uint8_t  signature[64];      /* +188 unused this phase, zero */
  uint8_t  pte_reserved2[260]; /* +252..511 zero */
} app_header_t;

_Static_assert(sizeof(app_header_t) == AP_HEADER_SIZE, "app_header must be 512 B");
_Static_assert(offsetof(app_header_t, payload_size) == 24U, "payload_size +24");
_Static_assert(offsetof(app_header_t, payload_crc16) == 28U, "payload_crc16 +28");
_Static_assert(offsetof(app_header_t, header_crc16) == 32U, "header_crc16 +32");
_Static_assert(offsetof(app_header_t, magic) == 64U, "MAGIC +64");
_Static_assert(offsetof(app_header_t, fw_crc32) == 68U, "CRC32 +68");
_Static_assert(offsetof(app_header_t, version) == 72U, "version +72");
_Static_assert(offsetof(app_header_t, fw_size) == 76U, "fw_size +76");
_Static_assert(offsetof(app_header_t, fw_startaddr) == 80U, "fw_startaddr +80");
_Static_assert(offsetof(app_header_t, security_counter) == 148U, "security_counter +148");
_Static_assert(offsetof(app_header_t, sig_algo) == 152U, "sig_algo +152");
_Static_assert(offsetof(app_header_t, fw_sha256) == 156U, "SHA256 +156");
_Static_assert(offsetof(app_header_t, signature) == 188U, "signature +188");

extern const app_header_t c_app_header;

#ifdef __cplusplus
}
#endif

#endif /* APP_HEADER_H */
