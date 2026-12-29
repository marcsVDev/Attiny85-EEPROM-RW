#ifndef EEPROM_CHIPS_H
#define EEPROM_CHIPS_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef enum {
    BUS_I2C = 0,
    BUS_SPI = 1
} BusMode;

typedef enum {
    DECODE_ASCII = 0,
    DECODE_HEX   = 1,
    DECODE_BIN   = 2,
    DECODE_DEC   = 3
} DecodeMode;

typedef struct {
    const char *name;
    BusMode     bus;
    uint32_t    size_bytes;
    uint16_t    page_size;
    uint8_t     addr_bytes;      /* I2C: 1 or 2; SPI: 2 (25LCxx) or 3 (MX25L/W25Q) */
    uint8_t     bank_addr_bits;  /* I2C only: upper addr bits in dev7 */
    bool        is_nor_flash;    /* true for MX25Lxx / W25Qxx / GD25Qxx (needs erase) */
    bool        voltage_3v3;     /* true for 3.3V-only chips like MX25L4005 / W25Qxx */
    uint8_t     jedec_mfr;       /* 0 if N/A (I2C or 25LCxx EEPROM) */
    uint8_t     jedec_type;
    uint8_t     jedec_cap;
} EepromChip;

const EepromChip *chip_get(int index);
int               chip_count(void);
int               chip_first_for_bus(BusMode bus);
int               chip_next_for_bus(int current_idx, BusMode bus, int delta);
int               chip_find_by_jedec(uint8_t mfr, uint8_t type, uint8_t cap);
const char       *chip_jedec_vendor_name(uint8_t mfr);

/* I2C 24Cxx address encoding */
void chip_encode_address(const EepromChip *chip, uint8_t base_dev7, uint32_t offset,
                         uint8_t *out_dev7, uint16_t *out_mem_addr);

/* Formatting & Checksums */
void     format_byte(uint8_t val, DecodeMode mode, char *buf, size_t buf_sz);
void     format_byte_bin(uint8_t val, char *buf, size_t buf_sz);
void     format_byte_ascii_label(uint8_t val, char *buf, size_t buf_sz);
void     format_size_human(uint32_t bytes, char *buf, size_t buf_sz);
uint32_t calc_crc32(const uint8_t *data, uint32_t len);
uint16_t calc_sum16(const uint8_t *data, uint32_t len);

/* File I/O (.bin and .csv) */
bool file_load_bin(const char *path, uint8_t *buf, uint32_t max_len, uint32_t *out_read);
bool file_save_bin(const char *path, const uint8_t *buf, uint32_t len);
bool file_export_csv(const char *path, const uint8_t *buf, uint32_t len,
                     DecodeMode mode, bool detailed_rows);
bool file_import_csv(const char *path, uint8_t *buf, uint32_t max_len, uint32_t *out_loaded);

void fill_demo_buffer(uint8_t *buf, uint32_t len, const EepromChip *chip);

#endif /* EEPROM_CHIPS_H */
