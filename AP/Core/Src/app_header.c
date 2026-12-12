/* app_header.c - c_app_header in .HeaderInfo -> .fw_header @0x08018000 (R-05)
 * KEEP(*(.HeaderInfo)) in STM32L496RGTX_FLASH.ld keeps this 512 B object
 * even though no code references it. Post-build (tools/postbuild_ap.ps1)
 * patches fw_size/CRC32 in the ELF (SHA256/signature fields zeroed,
 * unused this STL-only phase), exports the patched
 * .bin, then runs CubeProgrammer -sl on that patched .bin. Never run -sl
 * on the unpatched ELF/bin and never flash the unpatched image: fw_size
 * is 0 here so BL rejects it (fail-safe by design).
 * sig_algo/SHA256/signature stay 0 this phase; BL does not check them.
 * A future SHA256/ECDSA phase reuses this layout unchanged.
 */
#include "app_header.h"

#if defined(__GNUC__)
__attribute__((section(".HeaderInfo"), used, aligned(4)))
#endif
const app_header_t c_app_header = {
  .pattern = {0},
  .custom_magic = {0},
  .custom_ver = 0U,
  .custom_offset = 0U,
  .payload_size = 0U,      /* patched */
  .payload_crc16 = 0U,     /* patched */
  .payload_reserved = 0U,
  .header_crc16 = 0U,      /* patched */
  .header_reserved = 0U,
  .custom_reserved = {0},
  .magic = AP_HDR_MAGIC_APPH,
  .fw_crc32 = 0U,          /* patched */
  .version = AP_FW_VERSION,
  .fw_size = 0U,           /* patched; 0 = unpatched, BL must reject */
  .fw_startaddr = AP_FW_START_ADDR,
  .pte_reserved1 = {0},
  .security_counter = AP_SECURITY_COUNTER,
  .sig_algo = 0U,          /* unused this phase */
  .fw_sha256 = {0},        /* unused this phase */
  .signature = {0},        /* unused this phase */
  .pte_reserved2 = {0},
};
