#ifndef EEPROM_CHIPS_H
#define EEPROM_CHIPS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define EEPROM_MAX_SIZE 65536u /* 24C512 = 64 KB */

typedef enum {
    DECODE_ASCII = 0,
    DECODE_HEX   = 1,
    DECODE_BIN   = 2,
    DECODE_DEC   = 3
} DecodeMode;

typedef struct {
    const char *name;
    uint32_t    size_bytes;
    uint16_t    page_size;
    uint8_t     addr_bytes;      /* 1 for 24C01..24C16, 2 for 24C32..24C512 */
    uint8_t     bank_addr_bits;  /* 0, 1, 2, or 3 upper address bits placed in dev7 */
} EepromChip;

const EepromChip *chip_get(int index);
int               chip_count(void);

/*
 * Computes the effective 7-bit I2C device address and memory offset word
 * for a given byte offset on the selected 24Cxx chip.
 */
void chip_encode_address(const EepromChip *chip, uint8_t base_dev7, uint32_t offset,
                         uint8_t *out_dev7, uint16_t *out_mem_addr);

/* Formatting & Checksums */
void     format_byte(uint8_t val, DecodeMode mode, char *buf, size_t buf_sz);
void     format_byte_bin(uint8_t val, char *buf, size_t buf_sz);
void     format_byte_ascii_label(uint8_t val, char *buf, size_t buf_sz);
uint32_t calc_crc32(const uint8_t *data, uint32_t len);
uint16_t calc_sum16(const uint8_t *data, uint32_t len);

/* File I/O (.bin and .csv) */
bool file_load_bin(const char *path, uint8_t *buf, uint32_t max_len, uint32_t *out_read);
bool file_save_bin(const char *path, const uint8_t *buf, uint32_t len);
bool file_export_csv(const char *path, const uint8_t *buf, uint32_t len,
                     DecodeMode mode, bool detailed_rows);
bool file_import_csv(const char *path, uint8_t *buf, uint32_t max_len, uint32_t *out_loaded);

/* Generates a sample buffer with ASCII text, structured data, and bit patterns */
void fill_demo_buffer(uint8_t *buf, uint32_t len, const EepromChip *chip);

#endif /* EEPROM_CHIPS_H */
