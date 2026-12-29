#ifndef EEPROM_USB_DEV_H
#define EEPROM_USB_DEV_H

#include <stdint.h>
#include <stdbool.h>
#include "chips.h"

typedef struct UsbDev UsbDev;

typedef struct {
    uint8_t ver_major;
    uint8_t ver_minor;
    uint8_t max_chunk;
    uint8_t features;
} UsbDeviceInfo;

typedef struct {
    uint8_t mfr;
    uint8_t type;
    uint8_t cap;
    uint8_t status_reg;
} SpiJedecInfo;

/* Progress callback: return false to cancel the ongoing operation */
typedef bool (*UsbProgressCb)(uint32_t done, uint32_t total, void *userdata);

UsbDev *usb_dev_create(void);
void    usb_dev_destroy(UsbDev *dev);

bool    usb_dev_open(UsbDev *dev, UsbDeviceInfo *out_info, char *err_buf, int err_sz);
void    usb_dev_close(UsbDev *dev);
bool    usb_dev_is_connected(const UsbDev *dev);

bool    usb_dev_ping(UsbDev *dev, UsbDeviceInfo *out_info);
bool    usb_dev_set_led(UsbDev *dev, uint8_t mode, uint8_t *out_state);
bool    usb_dev_recover(UsbDev *dev);
bool    usb_dev_probe(UsbDev *dev, uint8_t addr7, bool *out_ack);

/* I2C bus scan (0x08..0x77) */
bool    usb_dev_scan(UsbDev *dev, uint8_t *found_addrs, int max_found, int *out_count,
                     char *err_buf, int err_sz);

/* SPI JEDEC ID & Status Register */
bool    usb_dev_spi_detect(UsbDev *dev, SpiJedecInfo *out_jedec, char *err_buf, int err_sz);
bool    usb_dev_spi_erase_chip(UsbDev *dev, UsbProgressCb cb, void *userdata,
                               char *err_buf, int err_sz);

/* Unified I2C + SPI Chip Operations (dispatches automatically on chip->bus) */
bool    usb_dev_read_chip(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                          uint8_t *out_buf, UsbProgressCb cb, void *userdata,
                          char *err_buf, int err_sz);

bool    usb_dev_write_chip(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                           const uint8_t *in_buf, UsbProgressCb cb, void *userdata,
                           char *err_buf, int err_sz);

bool    usb_dev_erase_chip(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                           UsbProgressCb cb, void *userdata,
                           char *err_buf, int err_sz);

bool    usb_dev_verify_chip(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                            const uint8_t *expected_buf, uint8_t *mismatch_flags,
                            uint32_t *out_mismatches, UsbProgressCb cb, void *userdata,
                            char *err_buf, int err_sz);

bool    usb_dev_blank_check(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                            uint32_t *out_non_ff, UsbProgressCb cb, void *userdata,
                            char *err_buf, int err_sz);

#endif /* EEPROM_USB_DEV_H */
