#include "usb_dev.h"
#include "../common/protocol.h"

#include <libusb-1.0/libusb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct UsbDev {
    libusb_context       *ctx;
    libusb_device_handle *handle;
    UsbDeviceInfo         info;
};

#define USB_TIMEOUT_MS 1500

static void set_err(char *buf, int sz, const char *msg) {
    if (buf && sz > 0) {
        snprintf(buf, (size_t)sz, "%s", msg);
    }
}

UsbDev *usb_dev_create(void) {
    UsbDev *dev = (UsbDev *)calloc(1, sizeof(UsbDev));
    if (!dev) return NULL;
    if (libusb_init(&dev->ctx) != 0) {
        free(dev);
        return NULL;
    }
    return dev;
}

void usb_dev_destroy(UsbDev *dev) {
    if (!dev) return;
    usb_dev_close(dev);
    if (dev->ctx) libusb_exit(dev->ctx);
    free(dev);
}

void usb_dev_close(UsbDev *dev) {
    if (!dev) return;
    if (dev->handle) {
        libusb_close(dev->handle);
        dev->handle = NULL;
    }
}

bool usb_dev_is_connected(const UsbDev *dev) {
    return dev && dev->handle != NULL;
}

static bool verify_strings(libusb_device_handle *h, const struct libusb_device_descriptor *desc) {
    unsigned char vendor[64] = {0};
    unsigned char product[64] = {0};

    if (desc->iManufacturer == 0 || desc->iProduct == 0) return false;
    if (libusb_get_string_descriptor_ascii(h, desc->iManufacturer, vendor, sizeof(vendor) - 1) < 0) return false;
    if (libusb_get_string_descriptor_ascii(h, desc->iProduct, product, sizeof(product) - 1) < 0) return false;

    return strcmp((const char *)vendor, EEPROM_USB_VENDOR_STR) == 0 &&
           strcmp((const char *)product, EEPROM_USB_PRODUCT_STR) == 0;
}

bool usb_dev_open(UsbDev *dev, UsbDeviceInfo *out_info, char *err_buf, int err_sz) {
    if (!dev || !dev->ctx) {
        set_err(err_buf, err_sz, "Contexto libusb invalido");
        return false;
    }
    usb_dev_close(dev);

    libusb_device **list = NULL;
    ssize_t cnt = libusb_get_device_list(dev->ctx, &list);
    if (cnt < 0) {
        set_err(err_buf, err_sz, "Falha ao listar dispositivos USB");
        return false;
    }

    bool saw_vid_pid = false;
    bool permission_denied = false;

    for (ssize_t i = 0; i < cnt; i++) {
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(list[i], &desc) != 0) continue;
        if (desc.idVendor != EEPROM_USB_VID || desc.idProduct != EEPROM_USB_PID) continue;

        saw_vid_pid = true;
        libusb_device_handle *h = NULL;
        int rc = libusb_open(list[i], &h);
        if (rc != 0) {
            if (rc == LIBUSB_ERROR_ACCESS) permission_denied = true;
            continue;
        }
        if (verify_strings(h, &desc)) {
            dev->handle = h;
            break;
        }
        libusb_close(h);
    }

    libusb_free_device_list(list, 1);

    if (!dev->handle) {
        if (permission_denied) {
            set_err(err_buf, err_sz, "Sem permissao USB (instale regras udev via setup_arch.sh)");
        } else if (saw_vid_pid) {
            set_err(err_buf, err_sz, "Dispositivo 16c0:05dc encontrado, mas nao e ATtiny85-EEPROM");
        } else {
            set_err(err_buf, err_sz, "ATtiny85-EEPROM nao encontrado (conecte o Digispark)");
        }
        return false;
    }

    if (!usb_dev_ping(dev, &dev->info)) {
        usb_dev_close(dev);
        set_err(err_buf, err_sz, "Falha no handshake PING com ATtiny85");
        return false;
    }

    if (out_info) *out_info = dev->info;
    return true;
}

static int ctrl_in(UsbDev *dev, uint8_t req, uint16_t val, uint16_t idx, uint8_t *data, uint16_t len) {
    if (!dev || !dev->handle) return LIBUSB_ERROR_NO_DEVICE;
    return libusb_control_transfer(
        dev->handle,
        LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE | LIBUSB_ENDPOINT_IN,
        req, val, idx, data, len, USB_TIMEOUT_MS
    );
}

static int ctrl_out(UsbDev *dev, uint8_t req, uint16_t val, uint16_t idx, const uint8_t *data, uint16_t len) {
    if (!dev || !dev->handle) return LIBUSB_ERROR_NO_DEVICE;
    return libusb_control_transfer(
        dev->handle,
        LIBUSB_REQUEST_TYPE_VENDOR | LIBUSB_RECIPIENT_DEVICE | LIBUSB_ENDPOINT_OUT,
        req, val, idx, (unsigned char *)data, len, USB_TIMEOUT_MS
    );
}

bool usb_dev_ping(UsbDev *dev, UsbDeviceInfo *out_info) {
    uint8_t buf[4] = {0};
    int r = ctrl_in(dev, REQ_PING, 0, 0, buf, 4);
    if (r != 4) return false;
    if (out_info) {
        out_info->ver_major = buf[0];
        out_info->ver_minor = buf[1];
        out_info->max_chunk = buf[2] ? buf[2] : EEPROM_MAX_CHUNK;
        out_info->features  = buf[3];
    }
    return true;
}

bool usb_dev_set_led(UsbDev *dev, uint8_t mode, uint8_t *out_state) {
    uint8_t st = 0;
    int r = ctrl_in(dev, REQ_SET_LED, mode, 0, &st, 1);
    if (r != 1) return false;
    if (out_state) *out_state = st;
    return true;
}

bool usb_dev_recover(UsbDev *dev) {
    uint8_t ok = 0;
    int r = ctrl_in(dev, REQ_I2C_RECOVER, 0, 0, &ok, 1);
    return r == 1 && ok == 1;
}

bool usb_dev_probe(UsbDev *dev, uint8_t addr7, bool *out_ack) {
    uint8_t ack = 0;
    int r = ctrl_in(dev, REQ_I2C_PROBE, addr7 & 0x7Fu, 0, &ack, 1);
    if (r != 1) return false;
    if (out_ack) *out_ack = (ack != 0);
    return true;
}

static bool get_status(UsbDev *dev, uint8_t *state, uint8_t *err) {
    uint8_t buf[4] = {0};
    int r = ctrl_in(dev, REQ_GET_STATUS, 0, 0, buf, 4);
    if (r != 4) return false;
    if (state) *state = buf[0];
    if (err)   *err   = buf[1];
    return true;
}

static bool wait_firmware_idle(UsbDev *dev, uint8_t *out_err, char *err_buf, int err_sz) {
    uint8_t state = DEV_STATE_BUSY;
    uint8_t dev_err = ERR_OK;
    for (int tries = 0; tries < 250; tries++) {
        if (!get_status(dev, &state, &dev_err)) {
            set_err(err_buf, err_sz, "Perda de comunicacao ao checar status do ATtiny85");
            usb_dev_close(dev);
            return false;
        }
        if (state == DEV_STATE_IDLE) {
            if (out_err) *out_err = dev_err;
            return true;
        }
        usleep(1000);
    }
    set_err(err_buf, err_sz, "Timeout aguardando firmware finalizar operacao");
    return false;
}

/* ==================== I2C 24Cxx Operations ==================== */

bool usb_dev_scan(UsbDev *dev, uint8_t *found_addrs, int max_found, int *out_count,
                  char *err_buf, int err_sz) {
    if (!usb_dev_is_connected(dev)) {
        set_err(err_buf, err_sz, "Dispositivo desconectado");
        return false;
    }

    int count = 0;
    for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
        bool ack = false;
        if (!usb_dev_probe(dev, addr, &ack)) {
            set_err(err_buf, err_sz, "Erro USB durante varredura I2C");
            usb_dev_close(dev);
            return false;
        }
        if (ack && count < max_found) {
            found_addrs[count++] = addr;
        }
    }
    if (out_count) *out_count = count;
    return true;
}

static bool read_i2c_eeprom(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                            uint8_t *out_buf, UsbProgressCb cb, void *userdata,
                            char *err_buf, int err_sz) {
    uint32_t total = chip->size_bytes;
    uint32_t offset = 0;
    uint32_t chunk_max = dev->info.max_chunk ? dev->info.max_chunk : EEPROM_MAX_CHUNK;

    while (offset < total) {
        if (cb && !cb(offset, total, userdata)) {
            set_err(err_buf, err_sz, "Leitura cancelada pelo usuario");
            return false;
        }

        uint8_t dev7 = 0;
        uint16_t mem_addr = 0;
        chip_encode_address(chip, base_dev7, offset, &dev7, &mem_addr);

        uint32_t chunk = total - offset;
        if (chunk > chunk_max) chunk = chunk_max;
        if (chip->addr_bytes == 1u) {
            uint32_t bank_rem = 256u - (offset & 0xFFu);
            if (chunk > bank_rem) chunk = bank_rem;
        }

        uint16_t windex = PACK_WINDEX(dev7, chip->addr_bytes);
        int r = ctrl_in(dev, REQ_EEPROM_READ, mem_addr, windex, out_buf + offset, (uint16_t)chunk);
        if (r < 0) {
            snprintf(err_buf, (size_t)err_sz, "Erro USB na leitura I2C em 0x%04X (%s)",
                     offset, libusb_error_name(r));
            usb_dev_close(dev);
            return false;
        }
        if ((uint32_t)r != chunk) {
            snprintf(err_buf, (size_t)err_sz,
                     "EEPROM I2C nao respondeu (NACK) em 0x%02X offset 0x%04X", dev7, offset);
            return false;
        }

        offset += chunk;
    }

    if (cb) cb(total, total, userdata);
    return true;
}

static bool write_i2c_eeprom(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                             const uint8_t *in_buf, UsbProgressCb cb, void *userdata,
                             char *err_buf, int err_sz) {
    uint32_t total = chip->size_bytes;
    uint32_t offset = 0;
    uint32_t chunk_max = dev->info.max_chunk ? dev->info.max_chunk : EEPROM_MAX_CHUNK;

    while (offset < total) {
        if (cb && !cb(offset, total, userdata)) {
            set_err(err_buf, err_sz, "Gravacao cancelada pelo usuario");
            return false;
        }

        uint8_t dev7 = 0;
        uint16_t mem_addr = 0;
        chip_encode_address(chip, base_dev7, offset, &dev7, &mem_addr);

        uint32_t page_rem = chip->page_size - (offset % chip->page_size);
        uint32_t chunk = total - offset;
        if (chunk > page_rem) chunk = page_rem;
        if (chunk > chunk_max) chunk = chunk_max;

        uint16_t windex = PACK_WINDEX(dev7, chip->addr_bytes);
        int r = ctrl_out(dev, REQ_EEPROM_WRITE, mem_addr, windex, in_buf + offset, (uint16_t)chunk);
        if (r != (int)chunk) {
            snprintf(err_buf, (size_t)err_sz, "Erro USB ao gravar I2C em 0x%04X (%s)",
                     offset, r < 0 ? libusb_error_name(r) : "tamanho invalido");
            if (r < 0) usb_dev_close(dev);
            return false;
        }

        uint8_t dev_err = ERR_OK;
        if (!wait_firmware_idle(dev, &dev_err, err_buf, err_sz)) return false;
        if (dev_err != ERR_OK) {
            snprintf(err_buf, (size_t)err_sz,
                     "EEPROM NACK na gravacao em 0x%02X offset 0x%04X (err=%u)",
                     dev7, offset, (unsigned)dev_err);
            return false;
        }

        bool ready = false;
        for (int poll = 0; poll < 50; poll++) {
            if (!usb_dev_probe(dev, dev7, &ready)) {
                set_err(err_buf, err_sz, "Erro USB durante ACK polling da EEPROM");
                usb_dev_close(dev);
                return false;
            }
            if (ready) break;
            usleep(1000);
        }
        if (!ready) {
            set_err(err_buf, err_sz, "Timeout aguardando ciclo de escrita da EEPROM (verifique WP/GND)");
            return false;
        }

        offset += chunk;
    }

    if (cb) cb(total, total, userdata);
    return true;
}

/* ==================== SPI 25xxx / MX25L4005 / W25Qxx Operations ==================== */

static bool spi_require_fw(UsbDev *dev, char *err_buf, int err_sz) {
    if (!usb_dev_is_connected(dev)) {
        set_err(err_buf, err_sz, "Dispositivo desconectado");
        return false;
    }
    if ((dev->info.features & FEAT_SPI_25XXX) == 0) {
        set_err(err_buf, err_sz, "Firmware antigo no ATtiny85! Atualize com 'make flash' para suporte SPI.");
        return false;
    }
    return true;
}

static bool spi_read_sr(UsbDev *dev, uint8_t *out_sr) {
    uint8_t sr = 0xFF;
    int r = ctrl_in(dev, REQ_SPI_RDSR, 0, 0, &sr, 1);
    if (r != 1) return false;
    if (out_sr) *out_sr = sr;
    return true;
}

static bool spi_send_cmd(UsbDev *dev, uint8_t cmd_id, uint16_t sector_idx) {
    uint8_t ok = 0;
    int r = ctrl_in(dev, REQ_SPI_CMD, cmd_id, sector_idx, &ok, 1);
    return r == 1 && ok == 1;
}

static bool spi_wait_wip_clear(UsbDev *dev, uint32_t timeout_ms, UsbProgressCb cb, void *userdata,
                               uint32_t prog_done, uint32_t prog_total,
                               char *err_buf, int err_sz) {
    uint32_t elapsed = 0;
    while (elapsed < timeout_ms) {
        if (cb && !cb(prog_done, prog_total, userdata)) {
            set_err(err_buf, err_sz, "Operacao SPI cancelada pelo usuario");
            return false;
        }
        uint8_t sr = 0;
        if (!spi_read_sr(dev, &sr)) {
            set_err(err_buf, err_sz, "Erro USB ao ler Status Register SPI");
            usb_dev_close(dev);
            return false;
        }
        if ((sr & 0x01u) == 0) {
            return true; /* WIP cleared! */
        }
        uint32_t step_ms = (timeout_ms > 500) ? 20u : 2u;
        usleep(step_ms * 1000u);
        elapsed += step_ms;
    }
    set_err(err_buf, err_sz, "Timeout aguardando SPI WIP=0 (verifique VCC 3.3V, /WP=3.3V, /HOLD=3.3V)");
    return false;
}

bool usb_dev_spi_detect(UsbDev *dev, SpiJedecInfo *out_jedec, char *err_buf, int err_sz) {
    if (!spi_require_fw(dev, err_buf, err_sz)) return false;

    uint8_t id[3] = {0};
    int r = ctrl_in(dev, REQ_SPI_JEDEC, 0, 0, id, 3);
    if (r != 3) {
        snprintf(err_buf, (size_t)err_sz, "Erro USB lendo JEDEC ID (%s)",
                 r < 0 ? libusb_error_name(r) : "resposta incompleta");
        if (r < 0) usb_dev_close(dev);
        return false;
    }

    uint8_t sr = 0;
    spi_read_sr(dev, &sr);

    if (out_jedec) {
        out_jedec->mfr        = id[0];
        out_jedec->type       = id[1];
        out_jedec->cap        = id[2];
        out_jedec->status_reg = sr;
    }
    return true;
}

bool usb_dev_spi_erase_chip(UsbDev *dev, UsbProgressCb cb, void *userdata,
                            char *err_buf, int err_sz) {
    if (!spi_require_fw(dev, err_buf, err_sz)) return false;

    /* Clear any Block Protect bits (BP0..BP3) first */
    if (!spi_send_cmd(dev, SPI_CMD_UNLOCK, 0)) {
        set_err(err_buf, err_sz, "Falha ao enviar SPI UNLOCK (WRSR 0x00)");
        return false;
    }
    if (!spi_wait_wip_clear(dev, 500, cb, userdata, 1, 100, err_buf, err_sz)) return false;

    /* Issue Chip Erase (0xC7) */
    if (!spi_send_cmd(dev, SPI_CMD_CHIP_ERASE, 0)) {
        set_err(err_buf, err_sz, "Falha ao iniciar Chip Erase (0xC7)");
        return false;
    }

    /* Poll WIP up to 60 seconds (MX25L4005 takes ~3-8s, W25Q128 up to ~40s) */
    uint32_t elapsed = 0;
    while (elapsed < 60000u) {
        uint32_t fake_prog = 5u + (elapsed / 200u);
        if (fake_prog > 95u) fake_prog = 95u;
        if (cb && !cb(fake_prog, 100u, userdata)) {
            set_err(err_buf, err_sz, "Apagamento cancelado (chip pode continuar apagando internamente)");
            return false;
        }
        uint8_t sr = 0;
        if (!spi_read_sr(dev, &sr)) {
            set_err(err_buf, err_sz, "Erro USB durante polling de Chip Erase");
            usb_dev_close(dev);
            return false;
        }
        if ((sr & 0x01u) == 0) {
            if (cb) cb(100u, 100u, userdata);
            return true;
        }
        usleep(50000);
        elapsed += 50;
    }

    set_err(err_buf, err_sz, "Timeout no Chip Erase SPI (verifique /WP=3.3V e /HOLD=3.3V)");
    return false;
}

static bool read_spi_chip(UsbDev *dev, const EepromChip *chip,
                          uint8_t *out_buf, UsbProgressCb cb, void *userdata,
                          char *err_buf, int err_sz) {
    if (!spi_require_fw(dev, err_buf, err_sz)) return false;

    uint32_t total = chip->size_bytes;
    uint32_t offset = 0;
    uint32_t chunk_max = SPI_READ_MAX_CHUNK;
    bool cs_open = false;

    while (offset < total) {
        if (cb && !cb(offset, total, userdata)) {
            if (cs_open) spi_send_cmd(dev, SPI_CMD_RELEASE, 0);
            set_err(err_buf, err_sz, "Leitura SPI cancelada pelo usuario");
            return false;
        }

        uint32_t chunk = total - offset;
        if (chunk > chunk_max) chunk = chunk_max;
        bool more = (offset + chunk) < total;

        int r;
        if (!cs_open) {
            uint16_t addr_lo = (uint16_t)(offset & 0xFFFFu);
            uint8_t  addr_hi = (uint8_t)((offset >> 16) & 0xFFu);
            uint16_t windex  = PACK_SPI_WINDEX(addr_hi, chip->addr_bytes);
            if (more) windex |= SPI_FLAG_KEEP_CS;

            r = ctrl_in(dev, REQ_SPI_READ, addr_lo, windex, out_buf + offset, (uint16_t)chunk);
            if (r == (int)chunk && more) cs_open = true;
        } else {
            r = ctrl_in(dev, REQ_SPI_READ_CONT, more ? 1u : 0u, 0, out_buf + offset, (uint16_t)chunk);
            if (!more) cs_open = false;
        }

        if (r != (int)chunk) {
            if (cs_open) spi_send_cmd(dev, SPI_CMD_RELEASE, 0);
            snprintf(err_buf, (size_t)err_sz, "Erro USB na leitura SPI em 0x%06X (%s)",
                     offset, r < 0 ? libusb_error_name(r) : "tamanho incompleto");
            if (r < 0) usb_dev_close(dev);
            return false;
        }
        offset += chunk;
    }

    if (cb) cb(total, total, userdata);
    return true;
}

static bool chunk_is_all_ff(const uint8_t *p, uint32_t len) {
    for (uint32_t i = 0; i < len; i++) {
        if (p[i] != 0xFFu) return false;
    }
    return true;
}

static bool write_spi_chip(UsbDev *dev, const EepromChip *chip,
                           const uint8_t *in_buf, UsbProgressCb cb, void *userdata,
                           char *err_buf, int err_sz) {
    if (!spi_require_fw(dev, err_buf, err_sz)) return false;

    /* For NOR Flash (MX25L4005, W25Qxx), unlock BP bits and erase chip before programming */
    if (chip->is_nor_flash) {
        if (!usb_dev_spi_erase_chip(dev, cb, userdata, err_buf, err_sz)) {
            return false;
        }
    }

    uint32_t total = chip->size_bytes;
    uint32_t offset = 0;
    uint32_t chunk_max = dev->info.max_chunk ? dev->info.max_chunk : EEPROM_MAX_CHUNK;

    while (offset < total) {
        if (cb && !cb(offset, total, userdata)) {
            set_err(err_buf, err_sz, "Gravacao SPI cancelada pelo usuario");
            return false;
        }

        uint32_t page_rem = chip->page_size - (offset % chip->page_size);
        uint32_t chunk = total - offset;
        if (chunk > page_rem) chunk = page_rem;
        if (chunk > chunk_max) chunk = chunk_max;

        /* After full chip erase on NOR Flash, all-0xFF chunks are already programmed! */
        if (chip->is_nor_flash && chunk_is_all_ff(in_buf + offset, chunk)) {
            offset += chunk;
            continue;
        }

        uint16_t addr_lo = (uint16_t)(offset & 0xFFFFu);
        uint8_t  addr_hi = (uint8_t)((offset >> 16) & 0xFFu);
        uint16_t windex  = PACK_SPI_WINDEX(addr_hi, chip->addr_bytes);

        int r = ctrl_out(dev, REQ_SPI_WRITE, addr_lo, windex, in_buf + offset, (uint16_t)chunk);
        if (r != (int)chunk) {
            snprintf(err_buf, (size_t)err_sz, "Erro USB ao gravar SPI em 0x%06X (%s)",
                     offset, r < 0 ? libusb_error_name(r) : "tamanho invalido");
            if (r < 0) usb_dev_close(dev);
            return false;
        }

        uint8_t dev_err = ERR_OK;
        if (!wait_firmware_idle(dev, &dev_err, err_buf, err_sz)) return false;

        if (!spi_wait_wip_clear(dev, 500, NULL, NULL, offset, total, err_buf, err_sz)) {
            return false;
        }

        offset += chunk;
    }

    if (cb) cb(total, total, userdata);
    return true;
}

/* ==================== Unified Public Dispatchers ==================== */

bool usb_dev_read_chip(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                       uint8_t *out_buf, UsbProgressCb cb, void *userdata,
                       char *err_buf, int err_sz) {
    if (!usb_dev_is_connected(dev)) {
        set_err(err_buf, err_sz, "Dispositivo desconectado");
        return false;
    }
    if (chip->bus == BUS_SPI) {
        return read_spi_chip(dev, chip, out_buf, cb, userdata, err_buf, err_sz);
    }
    return read_i2c_eeprom(dev, chip, base_dev7, out_buf, cb, userdata, err_buf, err_sz);
}

bool usb_dev_write_chip(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                        const uint8_t *in_buf, UsbProgressCb cb, void *userdata,
                        char *err_buf, int err_sz) {
    if (!usb_dev_is_connected(dev)) {
        set_err(err_buf, err_sz, "Dispositivo desconectado");
        return false;
    }
    if (chip->bus == BUS_SPI) {
        return write_spi_chip(dev, chip, in_buf, cb, userdata, err_buf, err_sz);
    }
    return write_i2c_eeprom(dev, chip, base_dev7, in_buf, cb, userdata, err_buf, err_sz);
}

bool usb_dev_erase_chip(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                        UsbProgressCb cb, void *userdata,
                        char *err_buf, int err_sz) {
    if (!usb_dev_is_connected(dev)) {
        set_err(err_buf, err_sz, "Dispositivo desconectado");
        return false;
    }
    if (chip->bus == BUS_SPI && chip->is_nor_flash) {
        return usb_dev_spi_erase_chip(dev, cb, userdata, err_buf, err_sz);
    }
    uint8_t *ff = (uint8_t *)malloc(chip->size_bytes);
    if (!ff) {
        set_err(err_buf, err_sz, "Memoria insuficiente");
        return false;
    }
    memset(ff, 0xFF, chip->size_bytes);
    bool ok = usb_dev_write_chip(dev, chip, base_dev7, ff, cb, userdata, err_buf, err_sz);
    free(ff);
    return ok;
}

bool usb_dev_verify_chip(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                         const uint8_t *expected_buf, uint8_t *mismatch_flags,
                         uint32_t *out_mismatches, UsbProgressCb cb, void *userdata,
                         char *err_buf, int err_sz) {
    uint8_t *tmp = (uint8_t *)malloc(chip->size_bytes);
    if (!tmp) {
        set_err(err_buf, err_sz, "Memoria insuficiente");
        return false;
    }

    bool ok = usb_dev_read_chip(dev, chip, base_dev7, tmp, cb, userdata, err_buf, err_sz);
    if (!ok) {
        free(tmp);
        return false;
    }

    uint32_t mism = 0;
    for (uint32_t i = 0; i < chip->size_bytes; i++) {
        bool diff = (tmp[i] != expected_buf[i]);
        if (mismatch_flags) mismatch_flags[i] = diff ? 1u : 0u;
        if (diff) mism++;
    }

    free(tmp);
    if (out_mismatches) *out_mismatches = mism;
    return true;
}

bool usb_dev_blank_check(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                         uint32_t *out_non_ff, UsbProgressCb cb, void *userdata,
                         char *err_buf, int err_sz) {
    uint8_t *tmp = (uint8_t *)malloc(chip->size_bytes);
    if (!tmp) {
        set_err(err_buf, err_sz, "Memoria insuficiente");
        return false;
    }

    bool ok = usb_dev_read_chip(dev, chip, base_dev7, tmp, cb, userdata, err_buf, err_sz);
    if (!ok) {
        free(tmp);
        return false;
    }

    uint32_t non_ff = 0;
    for (uint32_t i = 0; i < chip->size_bytes; i++) {
        if (tmp[i] != 0xFFu) non_ff++;
    }

    free(tmp);
    if (out_non_ff) *out_non_ff = non_ff;
    return true;
}
