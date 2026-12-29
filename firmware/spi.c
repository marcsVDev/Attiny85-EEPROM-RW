#include "spi.h"
#include <avr/io.h>
#include <util/delay.h>

/*
 * Open-drain bit helpers on PB0 (IO) and PB2 (SCK):
 * PORTB bits 0 and 2 are ALWAYS kept at 0 so the ATtiny85 NEVER drives 5V
 * onto a 3.3V SPI Flash (like MX25L4005). External 4.7k pull-ups to 3.3V
 * establish the HIGH logic level cleanly.
 * Constant bit shifts compile to atomic SBI/CBI instructions (safe with V-USB ISR).
 */
static inline void io_low(void) {
    PORTB &= (uint8_t)~(1u << SPI_IO_BIT);
    DDRB  |= (uint8_t)(1u << SPI_IO_BIT);
}

static inline void io_release(void) {
    DDRB  &= (uint8_t)~(1u << SPI_IO_BIT);
    PORTB &= (uint8_t)~(1u << SPI_IO_BIT); /* Pure High-Z: external pull-up to 3.3V/5V */
}

static inline void sck_low(void) {
    PORTB &= (uint8_t)~(1u << SPI_SCK_BIT);
    DDRB  |= (uint8_t)(1u << SPI_SCK_BIT);
}

static inline void sck_release(void) {
    DDRB  &= (uint8_t)~(1u << SPI_SCK_BIT);
    PORTB &= (uint8_t)~(1u << SPI_SCK_BIT); /* Pure High-Z: external pull-up to 3.3V/5V */
}

static inline uint8_t io_sample(void) {
    return (PINB & (1u << SPI_IO_BIT)) ? 1u : 0u;
}

/* ~2 us half-period: crisp rise & 2x faster SPI with 2.2k-4.7k pull-ups (~220 kHz) */
static inline void spi_delay(void) {
    _delay_us(2);
}

void spi_cs_high(void) {
    DDRB  |= (uint8_t)(1u << SPI_CS_BIT);
    PORTB |= (uint8_t)(1u << SPI_CS_BIT);
    _delay_us(8); /* Settle time for /CS resistor divider */
}

void spi_cs_low(void) {
    DDRB  |= (uint8_t)(1u << SPI_CS_BIT);
    PORTB &= (uint8_t)~(1u << SPI_CS_BIT);
    _delay_us(8); /* Settle time for /CS resistor divider before first SCLK */
}

void spi_init(void) {
    io_release();
    sck_low();
    spi_cs_high();
    spi_delay();
}

/* SPI Mode 0 (CPOL=0, CPHA=0, MSB first) */
void spi_write_byte(uint8_t data) {
    for (uint8_t mask = 0x80u; mask != 0; mask >>= 1) {
        if (data & mask) {
            io_release();
        } else {
            io_low();
        }
        spi_delay();
        sck_release(); /* Rising edge: Flash latches SI */
        spi_delay();
        sck_low();
        spi_delay();   /* Clean hold time before changing SI for next bit */
    }
    io_release();
}

uint8_t spi_read_byte(void) {
    uint8_t val = 0;
    io_release(); /* Pure input (High-Z) so Flash drives SO through 1k resistor */

    for (uint8_t i = 0; i < 8; i++) {
        val <<= 1;
        spi_delay();
        sck_release(); /* Rising edge: sample SO */
        spi_delay();
        if (io_sample()) {
            val |= 1u;
        }
        sck_low();     /* Falling edge: Flash shifts next bit onto SO */
    }
    return val;
}

void spi_send_addr(uint8_t addr_bytes, uint8_t addr_hi, uint16_t addr_lo) {
    if (addr_bytes == 3) {
        spi_write_byte(addr_hi);
    }
    spi_write_byte((uint8_t)(addr_lo >> 8));
    spi_write_byte((uint8_t)(addr_lo & 0xFFu));
}

void spi_wren(void) {
    spi_cs_low();
    spi_delay();
    spi_write_byte(0x06u); /* WREN */
    spi_cs_high();
    spi_delay();
}

uint8_t spi_rdsr(void) {
    spi_init();
    spi_cs_low();
    spi_delay();
    spi_write_byte(0x05u); /* RDSR */
    uint8_t sr = spi_read_byte();
    spi_cs_high();
    return sr;
}

void spi_read_jedec(uint8_t out3[3]) {
    spi_init();
    spi_cs_low();
    spi_delay();
    spi_write_byte(0x9Fu); /* RDID (JEDEC ID) */
    out3[0] = spi_read_byte();
    out3[1] = spi_read_byte();
    out3[2] = spi_read_byte();
    spi_cs_high();
}

void spi_unlock_bp(void) {
    spi_init();
    spi_wren();
    spi_cs_low();
    spi_delay();
    spi_write_byte(0x01u); /* WRSR */
    spi_write_byte(0x00u); /* Clear BP0..BP3 write-protect bits */
    spi_cs_high();
}

void spi_chip_erase(void) {
    spi_init();
    spi_wren();
    spi_cs_low();
    spi_delay();
    spi_write_byte(0xC7u); /* CE (Chip Erase) */
    spi_cs_high();
}

void spi_sector_erase(uint16_t sector_idx) {
    uint32_t addr = (uint32_t)sector_idx << 12; /* 4 KB sectors */
    spi_init();
    spi_wren();
    spi_cs_low();
    spi_delay();
    spi_write_byte(0x20u); /* SE (4KB Sector Erase) */
    spi_send_addr(3, (uint8_t)(addr >> 16), (uint16_t)(addr & 0xFFFFu));
    spi_cs_high();
}
