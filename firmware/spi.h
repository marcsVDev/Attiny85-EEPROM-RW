#ifndef ATTINY_SPI_H
#define ATTINY_SPI_H

#include <stdint.h>

/*
 * 3-Wire Half-Duplex Open-Drain SPI Master for Digispark ATtiny85
 * Safe for BOTH 3.3V NOR Flash (MX25L4005 / W25Qxx) and 5V 25xxx EEPROM!
 *
 * Pinout:
 *   PB0 (P0) -> Open-Drain IO: direct to SI/DI (pin 5), via 1k resistor to SO/DO (pin 2)
 *               + external 4.7k pull-up to chip VCC (3.3V for MX25L4005)
 *   PB2 (P2) -> Open-Drain SCK: direct to CLK (pin 6)
 *               + external 4.7k pull-up to chip VCC (3.3V for MX25L4005)
 *   PB1 (P1) -> Push-Pull /CS: via 1k/2k voltage divider (for 3.3V) to /CS (pin 1)
 *
 * NOTE: PB0 and PB2 NEVER drive 5V high in SPI mode (PORTB bits stay 0, DDRB toggles).
 */
#define SPI_IO_BIT   0
#define SPI_CS_BIT   1
#define SPI_SCK_BIT  2

void    spi_init(void);
void    spi_cs_low(void);
void    spi_cs_high(void);
void    spi_write_byte(uint8_t data);
uint8_t spi_read_byte(void);
void    spi_send_addr(uint8_t addr_bytes, uint8_t addr_hi, uint16_t addr_lo);
void    spi_wren(void);
uint8_t spi_rdsr(void);
void    spi_read_jedec(uint8_t out3[3]);
void    spi_unlock_bp(void);
void    spi_chip_erase(void);
void    spi_sector_erase(uint16_t sector_idx);

#endif /* ATTINY_SPI_H */
