/*
 * ATtiny85 Digispark I2C 24Cxx EEPROM Programmer Firmware
 * Pure C + AVR-GCC + V-USB (16.5 MHz internal PLL RC)
 *
 * Pinout (Digispark ATtiny85):
 *   P0 (PB0) -> EEPROM SDA (connect 4.7k pull-up to VCC)
 *   P1 (PB1) -> Onboard Status LED
 *   P2 (PB2) -> EEPROM SCL (connect 4.7k pull-up to VCC)
 *   P3 (PB3) -> USB D- (internal to Digispark)
 *   P4 (PB4) -> USB D+ (internal to Digispark)
 *   5V / GND -> EEPROM VCC / GND (tie A0/A1/A2 & WP to GND for 0x50)
 */

#include <avr/io.h>
#include <avr/interrupt.h>
#include <avr/wdt.h>
#include <util/delay.h>
#include <stdint.h>

#include "usbdrv.h"
#include "i2c.h"
#include "../common/protocol.h"

#define LED_BIT 1

/* LED modes: 0=forced off, 1=forced on, 2=auto activity */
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
 * Stays within the current OSCCAL half-range (0..127 or 128..255) so it never
 * crosses the ATtiny85 split-range discontinuity or overclocks the 64 MHz PLL.
 */
void hadUsbReset(void) {
    const int target = (int)(1499.0 * (double)F_CPU / 10.5e6 + 0.5); /* 2356 @ 16.5 MHz */
    uint8_t cur = OSCCAL;
    uint8_t range_min = (uint8_t)(cur & 0x80u);
    uint8_t range_max = (uint8_t)(range_min | 0x7Fu);

    int measured = usbMeasureFrameLength();
    if (measured == 0) {
        return; /* No SOF seen, keep current OSCCAL */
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
            break; /* Passed optimum */
        }
    }

    OSCCAL = best_cal;
}

/* Active USB streaming/deferred operation state */
enum {
    OP_NONE = 0,
    OP_READ = 1,
    OP_WRITE = 2,
    OP_SCAN = 3
};

static uint8_t  reply_buf[4];
static uint8_t  active_op = OP_NONE;
static uint8_t  dev_state = DEV_STATE_IDLE;
static uint8_t  last_err  = ERR_OK;

/* Streaming read state */
static uint16_t read_remaining = 0;

/* Streaming bus scan state (16 bytes = 128 7-bit addresses) */
static uint8_t  scan_byte_idx = 0;

/* Deferred page write state */
static uint8_t  wr_buf[EEPROM_MAX_CHUNK];
static uint8_t  wr_dev        = 0x50;
static uint8_t  wr_addr_bytes = 1;
static uint16_t wr_mem_addr   = 0;
static uint8_t  wr_len        = 0;
static uint8_t  wr_pos        = 0;
static volatile uint8_t wr_pending = 0;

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

static void execute_pending_write(void) {
    led_activity(1);

    if (!i2c_send_mem_addr(wr_dev, wr_addr_bytes, wr_mem_addr)) {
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

usbMsgLen_t usbFunctionSetup(uchar data[8]) {
    usbRequest_t *rq = (usbRequest_t *)data;
    active_op = OP_NONE;

    switch (rq->bRequest) {
    case REQ_PING:
        reply_buf[0] = PROTO_VERSION_MAJOR;
        reply_buf[1] = PROTO_VERSION_MINOR;
        reply_buf[2] = EEPROM_MAX_CHUNK;
        reply_buf[3] = FEAT_I2C_24CXX | FEAT_BUS_SCAN | FEAT_LED_CTRL;
        usbMsgPtr = reply_buf;
        return 4;

    case REQ_GET_STATUS:
        reply_buf[0] = dev_state;
        reply_buf[1] = last_err;
        reply_buf[2] = (PORTB & (1u << LED_BIT)) ? 1u : 0u;
        reply_buf[3] = 100; /* ~100 kHz I2C */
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

    case REQ_I2C_RECOVER:
        if (dev_state == DEV_STATE_BUSY) {
            last_err = ERR_BUSY;
            reply_buf[0] = 0;
        } else {
            i2c_recover();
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
        scan_byte_idx = 0;
        active_op = OP_SCAN;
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
        active_op = OP_READ;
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
        wr_dev        = dev7;
        wr_addr_bytes = abytes;
        wr_mem_addr   = rq->wValue.word;
        wr_len        = (uint8_t)len;
        wr_pos        = 0;
        active_op     = OP_WRITE;
        last_err      = ERR_OK;
        return USB_NO_MSG;
    }

    default:
        return 0;
    }
}

uchar usbFunctionRead(uchar *data, uchar len) {
    if (active_op == OP_READ) {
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

    if (active_op == OP_SCAN) {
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
    if (active_op != OP_WRITE) {
        return 0xFFu;
    }

    for (uchar i = 0; i < len && wr_pos < wr_len; i++) {
        wr_buf[wr_pos++] = data[i];
    }

    if (wr_pos >= wr_len) {
        active_op = OP_NONE;
        dev_state = DEV_STATE_BUSY;
        wr_pending = 1;
        return 1; /* All bytes received; main loop will perform I2C write */
    }
    return 0; /* Expecting more chunks */
}

int main(void) {
    wdt_enable(WDTO_1S);

    /* Configure onboard LED (PB1) as output, off */
    DDRB |= (uint8_t)(1u << LED_BIT);
    led_hw_set(0);

    /* Initialize I2C pins (PB0=SDA, PB2=SCL) */
    i2c_init();

    /* Initialize V-USB and force host re-enumeration */
    usbInit();
    usbDeviceDisconnect();
    for (uint8_t i = 0; i < 25; i++) {
        wdt_reset();
        _delay_ms(10);
    }
    usbDeviceConnect();
    sei();

    /* Brief startup blink so user knows firmware booted */
    led_hw_set(1);
    for (uint8_t i = 0; i < 8; i++) {
        wdt_reset();
        usbPoll();
        _delay_ms(10);
    }
    led_hw_set(0);

    for (;;) {
        wdt_reset();
        usbPoll();
        if (wr_pending) {
            wr_pending = 0;
            execute_pending_write();
        }
    }
}
