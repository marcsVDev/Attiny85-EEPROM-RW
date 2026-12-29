/*
 * ATtiny85 Digispark Dual-Mode EEPROM & SPI Flash Programmer Firmware
 * Pure C + AVR-GCC + V-USB (16.5 MHz internal PLL RC)
 *
 * Mode 1 — I2C 24Cxx (5V):
 *   P0 (PB0) -> SDA (+ 4.7k pull-up to 5V)
 *   P2 (PB2) -> SCL (+ 4.7k pull-up to 5V)
 *   P1 (PB1) -> Onboard Status LED
 *
 * Mode 2 — 3-Wire Open-Drain SPI 25xxx / MX25L4005 / W25Qxx (3.3V or 5V):
 *   P0 (PB0) -> Open-Drain IO: direct to SI (pin 5), via 1k to SO (pin 2)
 *               + 4.7k pull-up to chip VCC (3.3V for MX25L4005)
 *   P2 (PB2) -> Open-Drain SCK: direct to CLK (pin 6) + 4.7k pull-up to chip VCC
 *   P1 (PB1) -> Push-Pull /CS: via 1k/2k divider (for 3.3V) to /CS (pin 1)
 */

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>
#include <util/delay.h>
#include <stdint.h>

#include "usbdrv.h"
#include "i2c.h"
#include "spi.h"
#include "../common/protocol.h"

#define LED_BIT 1

/* LED modes (I2C mode): 0=forced off, 1=forced on, 2=auto activity */
static uint8_t led_mode = 2;

static inline void led_hw_set(uint8_t on) {
    if (on) {
        PORTB |= (uint8_t)(1u << LED_BIT);
    } else {
        PORTB &= (uint8_t)~(1u << LED_BIT);
    }
}

static void led_activity(uint8_t active) {
    if (led_mode == 2) {
        led_hw_set(active);
    }
}

/*
 * Safe ATtiny85 RC oscillator calibration on USB reset.
 * Stays within the current OSCCAL half-range (0..127 or 128..255).
 */
void hadUsbReset(void) {
    const int target = (int)(1499.0 * (double)F_CPU / 10.5e6 + 0.5); /* 2356 @ 16.5 MHz */
    uint8_t cur = OSCCAL;
    uint8_t range_min = (uint8_t)(cur & 0x80u);
    uint8_t range_max = (uint8_t)(range_min | 0x7Fu);

    int measured = usbMeasureFrameLength();
    if (measured == 0) {
        return;
    }

    uint8_t best_cal = cur;
    int best_dev = measured - target;
    if (best_dev < 0) best_dev = -best_dev;

    for (uint8_t step = 0; step < 24; step++) {
        if (measured < target) {
            if (cur >= range_max) break;
            cur++;
        } else if (measured > target) {
            if (cur <= range_min) break;
            cur--;
        } else {
            break;
        }
        OSCCAL = cur;
        measured = usbMeasureFrameLength();
        if (measured == 0) break;

        int dev = measured - target;
        if (dev < 0) dev = -dev;
        if (dev < best_dev) {
            best_dev = dev;
            best_cal = cur;
        } else if (dev > best_dev + 20) {
            break;
        }
    }

    OSCCAL = best_cal;
}

/* Active USB streaming/deferred operation state */
enum {
    OP_NONE      = 0,
    OP_I2C_READ  = 1,
    OP_I2C_WRITE = 2,
    OP_I2C_SCAN  = 3,
    OP_SPI_READ  = 4,
    OP_SPI_WRITE = 5
};

enum {
    WR_NONE = 0,
    WR_I2C  = 1,
    WR_SPI  = 2
};

static uint8_t  reply_buf[4];
static uint8_t  active_op = OP_NONE;
static uint8_t  dev_state = DEV_STATE_IDLE;
static uint8_t  last_err  = ERR_OK;
static uint8_t  i2c_ready = 0;

/* Streaming read state (shared by I2C & SPI) */
static uint16_t read_remaining = 0;
static uint8_t  spi_keep_cs    = 0;

/* Streaming I2C bus scan state */
static uint8_t  scan_byte_idx = 0;

/* Deferred page write state (shared by I2C & SPI) */
static uint8_t  wr_buf[EEPROM_MAX_CHUNK];
static uint8_t  wr_dev_or_hi  = 0x50; /* I2C dev7 OR SPI addr[23:16] */
static uint8_t  wr_addr_bytes = 1;    /* I2C: 1..2; SPI: 2..3        */
static uint16_t wr_mem_addr   = 0;    /* I2C offset OR SPI addr[15:0]*/
static uint8_t  wr_len        = 0;
static uint8_t  wr_pos        = 0;
static volatile uint8_t wr_pending = WR_NONE;

static void ensure_i2c_mode(void) {
    if (!i2c_ready) {
        i2c_init();
        i2c_ready = 1;
    }
}

static uint8_t i2c_send_mem_addr(uint8_t dev7, uint8_t addr_bytes, uint16_t mem_addr) {
    i2c_start();
    if (!i2c_write_byte((uint8_t)(dev7 << 1))) {
        i2c_stop();
        return 0;
    }
    if (addr_bytes == 2) {
        if (!i2c_write_byte((uint8_t)(mem_addr >> 8))) {
            i2c_stop();
            return 0;
        }
    }
    if (!i2c_write_byte((uint8_t)(mem_addr & 0xFFu))) {
        i2c_stop();
        return 0;
    }
    return 1;
}

static void execute_pending_i2c_write(void) {
    ensure_i2c_mode();
    led_activity(1);

    if (!i2c_send_mem_addr(wr_dev_or_hi, wr_addr_bytes, wr_mem_addr)) {
        last_err = ERR_NACK_ADDR;
        dev_state = DEV_STATE_IDLE;
        led_activity(0);
        return;
    }

    uint8_t err = ERR_OK;
    for (uint8_t i = 0; i < wr_len; i++) {
        wdt_reset();
        usbPoll();
        if (!i2c_write_byte(wr_buf[i])) {
            err = ERR_NACK_DATA;
            break;
        }
    }

    i2c_stop();
    last_err = err;
    dev_state = DEV_STATE_IDLE;
    led_activity(0);
}

static void execute_pending_spi_write(void) {
    i2c_ready = 0;
    spi_init();
    spi_wren();

    spi_cs_low();
    spi_write_byte(0x02u); /* Page Program (PP) */
    spi_send_addr(wr_addr_bytes, wr_dev_or_hi, wr_mem_addr);

    for (uint8_t i = 0; i < wr_len; i++) {
        wdt_reset();
        usbPoll();
        spi_write_byte(wr_buf[i]);
    }

    spi_cs_high();
    last_err = ERR_OK;
    dev_state = DEV_STATE_IDLE;
}

usbMsgLen_t usbFunctionSetup(uchar data[8]) {
    usbRequest_t *rq = (usbRequest_t *)data;
    active_op = OP_NONE;

    switch (rq->bRequest) {
    case REQ_PING:
        reply_buf[0] = PROTO_VERSION_MAJOR;
        reply_buf[1] = PROTO_VERSION_MINOR;
        reply_buf[2] = EEPROM_MAX_CHUNK;
        reply_buf[3] = FEAT_I2C_24CXX | FEAT_BUS_SCAN | FEAT_LED_CTRL | FEAT_SPI_25XXX;
        usbMsgPtr = reply_buf;
        return 4;

    case REQ_GET_STATUS:
        reply_buf[0] = dev_state;
        reply_buf[1] = last_err;
        reply_buf[2] = (PORTB & (1u << LED_BIT)) ? 1u : 0u;
        reply_buf[3] = 100;
        usbMsgPtr = reply_buf;
        return 4;

    case REQ_SET_LED:
        led_mode = (uint8_t)rq->wValue.bytes[0];
        if (led_mode == 0) {
            led_hw_set(0);
        } else if (led_mode == 1) {
            led_hw_set(1);
        } else {
            led_mode = 2;
            led_hw_set(dev_state == DEV_STATE_BUSY ? 1u : 0u);
        }
        reply_buf[0] = (PORTB & (1u << LED_BIT)) ? 1u : 0u;
        usbMsgPtr = reply_buf;
        return 1;

    /* ==================== I2C 24Cxx Commands ==================== */

    case REQ_I2C_RECOVER:
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            reply_buf[0] = 0;
        } else {
            i2c_init();
            i2c_ready = 1;
            last_err = ERR_OK;
            reply_buf[0] = 1;
        }
        usbMsgPtr = reply_buf;
        return 1;

    case REQ_I2C_PROBE:
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            reply_buf[0] = 0;
        } else {
            ensure_i2c_mode();
            uint8_t addr7 = (uint8_t)(rq->wValue.bytes[0] & 0x7Fu);
            reply_buf[0] = i2c_probe(addr7);
            last_err = ERR_OK;
        }
        usbMsgPtr = reply_buf;
        return 1;

    case REQ_I2C_SCAN:
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            return 0;
        }
        ensure_i2c_mode();
        scan_byte_idx = 0;
        active_op = OP_I2C_SCAN;
        last_err = ERR_OK;
        led_activity(1);
        return USB_NO_MSG;

    case REQ_EEPROM_READ: {
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            return 0;
        }
        uint16_t len = rq->wLength.word;
        uint8_t dev7 = UNPACK_DEV7(rq->wIndex.word);
        uint8_t abytes = UNPACK_ADDR_BYTES(rq->wIndex.word);
        if (len == 0 || (abytes != 1 && abytes != 2)) {
            last_err = ERR_BAD_PARAM;
            return 0;
        }
        ensure_i2c_mode();
        led_activity(1);
        if (!i2c_send_mem_addr(dev7, abytes, rq->wValue.word)) {
            last_err = ERR_NACK_ADDR;
            led_activity(0);
            return 0;
        }
        i2c_rep_start();
        if (!i2c_write_byte((uint8_t)((dev7 << 1) | 1u))) {
            i2c_stop();
            last_err = ERR_NACK_ADDR;
            led_activity(0);
            return 0;
        }
        read_remaining = len;
        active_op = OP_I2C_READ;
        last_err = ERR_OK;
        return USB_NO_MSG;
    }

    case REQ_EEPROM_WRITE: {
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            return 0;
        }
        uint16_t len = rq->wLength.word;
        uint8_t dev7 = UNPACK_DEV7(rq->wIndex.word);
        uint8_t abytes = UNPACK_ADDR_BYTES(rq->wIndex.word);
        if (len == 0 || len > EEPROM_MAX_CHUNK || (abytes != 1 && abytes != 2)) {
            last_err = ERR_BAD_PARAM;
            return 0;
        }
        wr_dev_or_hi  = dev7;
        wr_addr_bytes = abytes;
        wr_mem_addr   = rq->wValue.word;
        wr_len        = (uint8_t)len;
        wr_pos        = 0;
        active_op     = OP_I2C_WRITE;
        last_err      = ERR_OK;
        return USB_NO_MSG;
    }

    /* ==================== SPI 25xxx / MX25Lxx / W25Qxx Commands ==================== */

    case REQ_SPI_JEDEC:
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            return 0;
        }
        i2c_ready = 0;
        spi_read_jedec(reply_buf);
        last_err = ERR_OK;
        usbMsgPtr = reply_buf;
        return 3;

    case REQ_SPI_RDSR:
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            return 0;
        }
        i2c_ready = 0;
        reply_buf[0] = spi_rdsr();
        last_err = ERR_OK;
        usbMsgPtr = reply_buf;
        return 1;

    case REQ_SPI_CMD:
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            reply_buf[0] = 0;
        } else {
            i2c_ready = 0;
            reply_buf[0] = 1;
            last_err = ERR_OK;
            switch (rq->wValue.bytes[0]) {
            case SPI_CMD_UNLOCK:
                spi_unlock_bp();
                break;
            case SPI_CMD_CHIP_ERASE:
                spi_chip_erase();
                break;
            case SPI_CMD_SECTOR_ERASE:
                spi_sector_erase(rq->wIndex.word);
                break;
            case SPI_CMD_RELEASE:
                spi_init();
                break;
            default:
                reply_buf[0] = 0;
                last_err = ERR_BAD_PARAM;
                break;
            }
        }
        usbMsgPtr = reply_buf;
        return 1;

    case REQ_SPI_READ: {
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            return 0;
        }
        uint16_t len = rq->wLength.word;
        uint8_t addr_hi = UNPACK_SPI_ADDR_HI(rq->wIndex.word);
        uint8_t abytes  = UNPACK_SPI_ADDR_BYTES(rq->wIndex.word);
        if (len == 0 || (abytes != 2 && abytes != 3)) {
            last_err = ERR_BAD_PARAM;
            return 0;
        }
        i2c_ready = 0;
        spi_init();
        spi_cs_low();
        spi_write_byte(0x03u); /* READ */
        spi_send_addr(abytes, addr_hi, rq->wValue.word);
        read_remaining = len;
        spi_keep_cs = UNPACK_SPI_KEEP_CS(rq->wIndex.word);
        active_op = OP_SPI_READ;
        last_err = ERR_OK;
        return USB_NO_MSG;
    }

    case REQ_SPI_READ_CONT: {
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            return 0;
        }
        uint16_t len = rq->wLength.word;
        if (len == 0) {
            spi_cs_high();
            return 0;
        }
        read_remaining = len;
        spi_keep_cs = rq->wValue.bytes[0] ? 1u : 0u;
        active_op = OP_SPI_READ;
        last_err = ERR_OK;
        return USB_NO_MSG;
    }

    case REQ_SPI_WRITE: {
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            return 0;
        }
        uint16_t len = rq->wLength.word;
        uint8_t addr_hi = UNPACK_SPI_ADDR_HI(rq->wIndex.word);
        uint8_t abytes  = UNPACK_SPI_ADDR_BYTES(rq->wIndex.word);
        if (len == 0 || len > EEPROM_MAX_CHUNK || (abytes != 2 && abytes != 3)) {
            last_err = ERR_BAD_PARAM;
            return 0;
        }
        wr_dev_or_hi  = addr_hi;
        wr_addr_bytes = abytes;
        wr_mem_addr   = rq->wValue.word;
        wr_len        = (uint8_t)len;
        wr_pos        = 0;
        active_op     = OP_SPI_WRITE;
        last_err      = ERR_OK;
        return USB_NO_MSG;
    }

    default:
        return 0;
    }
}

uchar usbFunctionRead(uchar *data, uchar len) {
    if (active_op == OP_I2C_READ) {
        for (uchar i = 0; i < len; i++) {
            if (read_remaining > 0) {
                uint8_t send_ack = (read_remaining > 1) ? 1u : 0u;
                data[i] = i2c_read_byte(send_ack);
                read_remaining--;
                if (read_remaining == 0) {
                    i2c_stop();
                    active_op = OP_NONE;
                    led_activity(0);
                }
            } else {
                data[i] = 0xFFu;
            }
        }
        return len;
    }

    if (active_op == OP_SPI_READ) {
        for (uchar i = 0; i < len; i++) {
            if (read_remaining > 0) {
                data[i] = spi_read_byte();
                read_remaining--;
                if (read_remaining == 0) {
                    if (!spi_keep_cs) {
                        spi_cs_high();
                    }
                    active_op = OP_NONE;
                }
            } else {
                data[i] = 0xFFu;
            }
        }
        return len;
    }

    if (active_op == OP_I2C_SCAN) {
        for (uchar i = 0; i < len; i++) {
            uint8_t mask = 0;
            if (scan_byte_idx < 16) {
                uint8_t base = (uint8_t)(scan_byte_idx * 8u);
                for (uint8_t b = 0; b < 8; b++) {
                    uint8_t addr = (uint8_t)(base + b);
                    if (addr >= 0x08u && addr <= 0x77u) {
                        if (i2c_probe(addr)) {
                            mask |= (uint8_t)(1u << b);
                        }
                    }
                }
                scan_byte_idx++;
            }
            data[i] = mask;
        }
        if (scan_byte_idx >= 16) {
            active_op = OP_NONE;
            led_activity(0);
        }
        return len;
    }

    return 0;
}

uchar usbFunctionWrite(uchar *data, uchar len) {
    if (active_op != OP_I2C_WRITE && active_op != OP_SPI_WRITE) {
        return 0xFFu;
    }

    for (uchar i = 0; i < len && wr_pos < wr_len; i++) {
        wr_buf[wr_pos++] = data[i];
    }

    if (wr_pos >= wr_len) {
        uint8_t op = active_op;
        active_op = OP_NONE;
        dev_state = DEV_STATE_BUSY;
        wr_pending = (op == OP_SPI_WRITE) ? WR_SPI : WR_I2C;
        return 1;
    }
    return 0;
}

int main(void) {
    wdt_enable(WDTO_1S);

    /*
     * Safe startup for BOTH 5V I2C and 3.3V SPI Flash:
     * PB0 and PB2 start as pure High-Z inputs (NO internal 5V pull-up!).
     * PB1 starts HIGH (/CS deselected in SPI mode; brief blink on boot).
     */
    DDRB  &= (uint8_t)~((1u << 0) | (1u << 2));
    PORTB &= (uint8_t)~((1u << 0) | (1u << 2));
    DDRB  |= (uint8_t)(1u << LED_BIT);
    led_hw_set(1);

    /* Initialize V-USB and force host re-enumeration */
    usbInit();
    usbDeviceDisconnect();
    for (uint8_t i = 0; i < 25; i++) {
        wdt_reset();
        _delay_ms(10);
    }
    usbDeviceConnect();
    sei();

    for (;;) {
        wdt_reset();
        usbPoll();
        if (wr_pending == WR_I2C) {
            wr_pending = WR_NONE;
            execute_pending_i2c_write();
        } else if (wr_pending == WR_SPI) {
            wr_pending = WR_NONE;
            execute_pending_spi_write();
        }
    }
}
