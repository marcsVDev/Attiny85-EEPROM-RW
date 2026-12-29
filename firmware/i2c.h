#ifndef ATTINY_I2C_H
#define ATTINY_I2C_H

#include <stdint.h>

/*
 * Software I2C Master for Digispark ATtiny85
 *   PB0 (P0) -> SDA
 *   PB2 (P2) -> SCL
 *   PB1 (P1) -> Status LED (reserved in main.c)
 *   PB3/PB4  -> V-USB D-/D+ (never touched here!)
 */
#define I2C_SDA_BIT   0
#define I2C_SCL_BIT   2

void    i2c_init(void);
void    i2c_recover(void);
void    i2c_start(void);
void    i2c_rep_start(void);
void    i2c_stop(void);
uint8_t i2c_write_byte(uint8_t data);
uint8_t i2c_read_byte(uint8_t send_ack);
uint8_t i2c_probe(uint8_t addr7);

#endif /* ATTINY_I2C_H */
