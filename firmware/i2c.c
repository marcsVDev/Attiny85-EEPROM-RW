#include "i2c.h"
#include <avr/io.h>
#include <util/delay.h>

/*
 * Open-drain helpers using compile-time constant bit positions on DDRB/PORTB.
 * AVR-GCC compiles these into single-cycle atomic SBI/CBI instructions, so
 * V-USB interrupts operating on PB3/PB4 will never suffer read-modify-write races.
 */
static inline void sda_low(void) {
    PORTB &= (uint8_t)~(1u << I2C_SDA_BIT);
    DDRB  |= (uint8_t)(1u << I2C_SDA_BIT);
}

static inline void sda_release(void) {
    DDRB  &= (uint8_t)~(1u << I2C_SDA_BIT);
    PORTB |= (uint8_t)(1u << I2C_SDA_BIT); /* weak internal pull-up + external 4.7k */
}

static inline void scl_low(void) {
    PORTB &= (uint8_t)~(1u << I2C_SCL_BIT);
    DDRB  |= (uint8_t)(1u << I2C_SCL_BIT);
}

static inline void scl_release(void) {
    DDRB  &= (uint8_t)~(1u << I2C_SCL_BIT);
    PORTB |= (uint8_t)(1u << I2C_SCL_BIT);
    /* Wait briefly for slave clock stretching, with bounded timeout */
    for (uint8_t wait = 0; wait < 100; wait++) {
        if (PINB & (1u << I2C_SCL_BIT)) {
            break;
        }
        _delay_us(2);
    }
}

static inline uint8_t sda_read(void) {
    return (PINB & (1u << I2C_SDA_BIT)) ? 1u : 0u;
}

/* ~100 kHz Standard-Mode I2C (5 us half-period) */
static inline void i2c_half_delay(void) {
    _delay_us(5);
}

void i2c_init(void) {
    sda_release();
    scl_release();
    i2c_recover();
}

void i2c_recover(void) {
    sda_release();
    scl_release();
    i2c_half_delay();

    /* Up to 9 SCL pulses to release any slave stuck holding SDA low */
    for (uint8_t i = 0; i < 9; i++) {
        if (sda_read()) {
            break;
        }
        scl_low();
        i2c_half_delay();
        scl_release();
        i2c_half_delay();
    }
    i2c_stop();
}

void i2c_start(void) {
    sda_release();
    scl_release();
    i2c_half_delay();
    sda_low();
    i2c_half_delay();
    scl_low();
    i2c_half_delay();
}

void i2c_rep_start(void) {
    sda_release();
    i2c_half_delay();
    scl_release();
    i2c_half_delay();
    sda_low();
    i2c_half_delay();
    scl_low();
    i2c_half_delay();
}

void i2c_stop(void) {
    sda_low();
    i2c_half_delay();
    scl_release();
    i2c_half_delay();
    sda_release();
    i2c_half_delay();
}

/* Returns 1 if ACK received, 0 if NACK */
uint8_t i2c_write_byte(uint8_t data) {
    for (uint8_t mask = 0x80u; mask != 0; mask >>= 1) {
        if (data & mask) {
            sda_release();
        } else {
            sda_low();
        }
        i2c_half_delay();
        scl_release();
        i2c_half_delay();
        scl_low();
    }

    /* Release SDA and sample ACK bit */
    sda_release();
    i2c_half_delay();
    scl_release();
    i2c_half_delay();
    uint8_t ack = sda_read() ? 0u : 1u;
    scl_low();
    i2c_half_delay();
    return ack;
}

uint8_t i2c_read_byte(uint8_t send_ack) {
    uint8_t data = 0;
    sda_release();

    for (uint8_t i = 0; i < 8; i++) {
        data <<= 1;
        i2c_half_delay();
        scl_release();
        i2c_half_delay();
        if (sda_read()) {
            data |= 1u;
        }
        scl_low();
    }

    /* Drive ACK (low) or NACK (high/released) */
    if (send_ack) {
        sda_low();
    } else {
        sda_release();
    }
    i2c_half_delay();
    scl_release();
    i2c_half_delay();
    scl_low();
    sda_release();
    i2c_half_delay();
    return data;
}

uint8_t i2c_probe(uint8_t addr7) {
    i2c_start();
    uint8_t ack = i2c_write_byte((uint8_t)(addr7 << 1));
    i2c_stop();
    return ack;
}
