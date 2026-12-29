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

#define USB_TIMEOUT_MS 1000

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
    if (dev->ctx) {
        libusb_exit(dev->ctx);
    }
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

    if (desc->iManufacturer == 0 || desc->iProduct == 0) {
        return false;
    }
    if (libusb_get_string_descriptor_ascii(h, desc->iManufacturer, vendor, sizeof(vendor) - 1) < 0) {
        return false;
    }
    if (libusb_get_string_descriptor_ascii(h, desc->iProduct, product, sizeof(product) - 1) < 0) {
        return false;
    }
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

bool usb_dev_read_eeprom(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                         uint8_t *out_buf, UsbProgressCb cb, void *userdata,
                         char *err_buf, int err_sz) {
    if (!usb_dev_is_connected(dev)) {
        set_err(err_buf, err_sz, "Dispositivo desconectado");
        return false;
    }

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

        /* Don't cross 256-byte bank boundary on 1-byte addressed chips */
        uint32_t chunk = total - offset;
        if (chunk > chunk_max) chunk = chunk_max;
        if (chip->addr_bytes == 1u) {
            uint32_t bank_rem = 256u - (offset & 0xFFu);
            if (chunk > bank_rem) chunk = bank_rem;
        }

        uint16_t windex = PACK_WINDEX(dev7, chip->addr_bytes);
        int r = ctrl_in(dev, REQ_EEPROM_READ, mem_addr, windex, out_buf + offset, (uint16_t)chunk);
        if (r < 0) {
            snprintf(err_buf, (size_t)err_sz, "Erro USB na leitura em 0x%04X (%s)",
                     offset, libusb_error_name(r));
            usb_dev_close(dev);
            return false;
        }
        if ((uint32_t)r != chunk) {
            snprintf(err_buf, (size_t)err_sz,
                     "EEPROM nao respondeu (NACK) em 0x%02X offset 0x%04X", dev7, offset);
            return false;
        }

        offset += chunk;
    }

    if (cb) cb(total, total, userdata);
    return true;
}

bool usb_dev_write_eeprom(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                          const uint8_t *in_buf, UsbProgressCb cb, void *userdata,
                          char *err_buf, int err_sz) {
    if (!usb_dev_is_connected(dev)) {
        set_err(err_buf, err_sz, "Dispositivo desconectado");
        return false;
    }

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

        /* Respect both EEPROM page boundaries and firmware max chunk size */
        uint32_t page_rem = chip->page_size - (offset % chip->page_size);
        uint32_t chunk = total - offset;
        if (chunk > page_rem) chunk = page_rem;
        if (chunk > chunk_max) chunk = chunk_max;

        uint16_t windex = PACK_WINDEX(dev7, chip->addr_bytes);
        int r = ctrl_out(dev, REQ_EEPROM_WRITE, mem_addr, windex, in_buf + offset, (uint16_t)chunk);
        if (r != (int)chunk) {
            snprintf(err_buf, (size_t)err_sz, "Erro USB ao gravar em 0x%04X (%s)",
                     offset, r < 0 ? libusb_error_name(r) : "tamanho invalido");
            if (r < 0) usb_dev_close(dev);
            return false;
        }

        /* 1) Wait for ATtiny85 to finish I2C transmission */
        uint8_t state = DEV_STATE_BUSY;
        uint8_t dev_err = ERR_OK;
        for (int tries = 0; tries < 200; tries++) {
            if (!get_status(dev, &state, &dev_err)) {
                set_err(err_buf, err_sz, "Perda de comunicacao ao checar status");
                usb_dev_close(dev);
                return false;
            }
            if (state == DEV_STATE_IDLE) break;
            usleep(1000);
        }
        if (state != DEV_STATE_IDLE) {
            set_err(err_buf, err_sz, "Timeout aguardando firmware finalizar escrita I2C");
            return false;
        }
        if (dev_err != ERR_OK) {
            snprintf(err_buf, (size_t)err_sz,
                     "EEPROM NACK na gravacao em 0x%02X offset 0x%04X (err=%u)",
                     dev7, offset, (unsigned)dev_err);
            return false;
        }

        /* 2) ACK polling for EEPROM internal page write cycle (~3-10 ms) */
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
            snprintf(err_buf, (size_t)err_sz,
                     "Timeout aguardando ciclo de escrita da EEPROM (verifique WP/GND)");
            return false;
        }

        offset += chunk;
    }

    if (cb) cb(total, total, userdata);
    return true;
}

bool usb_dev_verify_eeprom(UsbDev *dev, const EepromChip *chip, uint8_t base_dev7,
                           const uint8_t *expected_buf, uint8_t *mismatch_flags,
                           uint32_t *out_mismatches, UsbProgressCb cb, void *userdata,
                           char *err_buf, int err_sz) {
    uint8_t *tmp = (uint8_t *)malloc(chip->size_bytes);
    if (!tmp) {
        set_err(err_buf, err_sz, "Memoria insuficiente");
        return false;
    }

    bool ok = usb_dev_read_eeprom(dev, chip, base_dev7, tmp, cb, userdata, err_buf, err_sz);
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

    bool ok = usb_dev_read_eeprom(dev, chip, base_dev7, tmp, cb, userdata, err_buf, err_sz);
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
