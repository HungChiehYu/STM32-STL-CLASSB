/* bms_config_template.h — DRAFT, 2026-12-10
 *
 * Purpose: single place for the BMS parameters the user said must NOT
 * be hard-coded as final (2026-12-10 side chat "STM32L4 Class B 自測"):
 *   - series count / total-voltage range
 *   - I2C speed (100 kHz vs 400 kHz)
 *   - MCU ADC divider ratio for pack total voltage
 *   - NTC model / temperature lookup table
 * Nothing below fixes those values. Fill the TBD fields only when the
 * hardware decision is made; the firmware logic must read this table,
 * not assume a value.
 *
 * Architecture this template assumes (already agreed in chat):
 *   - MCU: STM32L496RG, 64-pin, STM32CubeIDE, X-CUBE-CLASSB-L4 STL V4.0.1
 *   - Bank 1: 96 KB bootloader (0x08000000-0x08017FFF)
 *           + 416 KB application (0x08018000-0x0807FFFF); Bank 2 = OTA
 *   - AFE: TI BQ76952, I2C + CRC — main measurement of multi-series
 *     cell voltage / current / temperature
 *   - MCU ADC: pack total voltage + partial cell temperature /
 *     other component temperatures — independent cross-check channel
 *   - Scope: MCU firmware only (not whole pack / hardware certification)
 */

#ifndef BMS_CONFIG_TEMPLATE_H
#define BMS_CONFIG_TEMPLATE_H

#include <stdint.h>
#include <stdbool.h>

/* ------------------------------------------------------------------ */
/* 1. BQ76952 / cell string — range is from the TI datasheet (3-16s).  */
/*    The actual count is a configuration value, not a #define.        */
/* ------------------------------------------------------------------ */
#define BQ76952_CELL_COUNT_MIN   (3u)
#define BQ76952_CELL_COUNT_MAX   (16u)

typedef struct {
    /* TBD — fill when hardware is decided; must be 3..16. */
    uint8_t cell_count;

    /* I2C speed actually used on this board. */
    uint32_t i2c_speed_hz;          /* TBD: 100000 or 400000 */

    /* BQ76952 Comm Type, derived from i2c_speed_hz — do not set by hand
     * in application code. CONFIRMED 2026-12-10 against TI BQ76952
     * Technical Reference Manual SLUUBY2B Rev. B, Table 9-1:
     * 0x11 = I2C with CRC (up to 100 kHz), 0x12 = I2C Fast with CRC
     * (above 100 kHz). Set in CONFIG_UPDATE mode; takes effect on exit.
     * Note: if OTP is unprogrammed the device powers up by default in
     * 400 kHz I2C mode (SLUUBY2B §9.2), so a 100 kHz board must set this. */
    uint8_t bq76952_comm_type;      /* TBD, derived: 0x11 or 0x12 */

    /* I2C driver behaviour, also configurable. */
    uint8_t  i2c_max_retries;       /* TBD */
    uint32_t i2c_timeout_ms;        /* TBD — depends on i2c_speed_hz */
    /* Default per SLUUBY2B §9.2: 0x10 write / 0x11 read; changeable via
     * Settings:Configuration:I2C Address. Confirm against schematic/OTP. */
    uint8_t  bq76952_i2c_address;   /* TBD — default 0x10 (write) */
} bq76952_config_t;

/* CRC-8 for BQ76952 I2C, CONFIRMED 2026-12-10 against SLUUBY2B §9.2:
 * polynomial x^8 + x^2 + x + 1, initial value 0.
 * Coverage (do not CRC the whole frame blindly): write, first data byte
 * covers responder address + register address + data; subsequent bytes
 * cover the data byte only. Read, first byte covers responder address
 * + register address + responder address (read bit) + data; CRC resets
 * after each data byte and after each stop, subsequent bytes cover the
 * data byte only. Bad CRC: responder NACKs and goes idle (write);
 * controller NACKs the CRC on a bad read. */
uint8_t bq76952_crc8(const uint8_t *data, uint32_t len);

/* ------------------------------------------------------------------ */
/* 2. MCU ADC — pack total voltage + temperatures.                     */
/*    Divider ratio and NTC model are configuration, not constants.    */
/* ------------------------------------------------------------------ */
typedef struct {
    /* Pack-total-voltage divider: Vpack = Vadc * (r_top + r_bottom)/r_bottom.
     * Fill from the schematic; do not guess. */
    uint32_t divider_r_top_ohm;     /* TBD */
    uint32_t divider_r_bottom_ohm;  /* TBD */
    uint32_t adc_vref_mv;           /* TBD — VREFINT-checked, see below */
    uint8_t  adc_avg_samples;       /* TBD — multi-sample averaging */
} adc_voltage_config_t;

typedef struct {
    /* NTC model / lookup table. Swap the table when the part changes;
     * do not edit the conversion logic. */
    const char *ntc_part_number;    /* TBD */
    const void *ntc_table;          /* TBD — R-T table, pointer to table */
    uint32_t    ntc_table_len;      /* TBD */
    /* Which MCU ADC channels map to which physical point. */
    uint8_t cell_temp_channel_count;      /* TBD — "partial" cells only */
    uint8_t component_temp_channel_count; /* TBD — FET / connector / PCB */
} adc_temp_config_t;

/* ------------------------------------------------------------------ */
/* 3. Cross-check (AFE vs MCU ADC) — the independent-channel check.    */
/*    Thresholds are TBD: do NOT invent a tolerance here. Fill them    */
/*    from the measurement-accuracy / protection requirements once     */
/*    cell count, divider and NTC are known.                           */
/* ------------------------------------------------------------------ */
typedef struct {
    /* |sum(BQ76952 cell voltages) - MCU ADC pack voltage| limit. */
    uint32_t pack_voltage_mismatch_mv;   /* TBD */
    /* Same-point / adjacent-point temperature mismatch limit. */
    int32_t  temp_mismatch_c_x10;        /* TBD, 0.1 °C units */
    uint8_t  mismatch_confirm_count;     /* TBD — consecutive samples */
} cross_check_config_t;

/* On mismatch: report fault and enter FailSafe. Do not silently trust
 * either channel. ADC self-check (VREFINT, range / plausibility,
 * multi-sample average) is user code — STL does not cover ADC
 * (UM3166 §10.1, as discussed in chat). */
typedef enum {
    BMS_CROSS_CHECK_OK = 0,
    BMS_CROSS_CHECK_VOLTAGE_MISMATCH,
    BMS_CROSS_CHECK_TEMP_MISMATCH,
    BMS_CROSS_CHECK_ADC_FAULT,
    BMS_CROSS_CHECK_AFE_COMM_FAULT
} bms_cross_check_result_t;

/* ------------------------------------------------------------------ */
/* 4. One table holding everything above.                              */
/* ------------------------------------------------------------------ */
typedef struct {
    bq76952_config_t     afe;
    adc_voltage_config_t adc_voltage;
    adc_temp_config_t    adc_temp;
    cross_check_config_t cross_check;
} bms_config_t;

/* The single instance, filled from one place (e.g. a board config
 * file). Bootloader and application must share the same definitions
 * for the ROM/CRC layout; see the STL notes in chat for the
 * 0x0807F800-0x0807FFFF CRC-area overlap with a 416 KB application. */
extern const bms_config_t g_bms_config;

#endif /* BMS_CONFIG_TEMPLATE_H */

/* ------------------------------------------------------------------ */
/* Upload checklist — files the user said they will provide next:      */
/*   [ ] bootloader CubeIDE project (full folder)                      */
/*   [ ] application CubeIDE project (full folder)                     */
/*   [ ] ST STL V4.0.1 example project (NUCLEO-L476RG reference)      */
/*   [ ] V4.0.1 Release_Notes — to confirm whether the TMCB GE-bits   */
/*       errata (ES0647, "up to v4.0.0") is fixed in V4.0.1            */
/*   [ ] BQ76952 Comm Type / CRC confirmation from SLUUBY2B, plus     */
/*       the TBD values above (cell count, I2C speed, divider, NTC)   */
/* When those arrive, the next step is the per-project diff list      */
/* (linker .ld, .ioc, stl_user_param_template.c,                      */
/*  stl_stm32_hw_config.h, main.c STL flow, post-build CRC) —        */
/* not a rewrite of this template.                                     */
/* ------------------------------------------------------------------ */
