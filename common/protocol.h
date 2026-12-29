#ifndef ATTINY_EEPROM_PROTOCOL_H
#define ATTINY_EEPROM_PROTOCOL_H

#include <stdint.h>

/*
 * Shared USB VID/PID (obdev / VOTI free shared libusb pair)
 * Device identity is verified via USB Manufacturer & Product strings.
 */
#define EEPROM_USB_VID          0x16c0
#define EEPROM_USB_PID          0x05dc
#define EEPROM_USB_VENDOR_STR   "MarcosLab"
#define EEPROM_USB_PRODUCT_STR  "ATtiny85-EEPROM"

/* Protocol & Firmware Version */
#define PROTO_VERSION_MAJOR     1
#define PROTO_VERSION_MINOR     1

/* Maximum write payload buffered in ATtiny85 SRAM per USB OUT transfer */
#define EEPROM_MAX_CHUNK        64
/* Maximum streaming read size per USB IN transfer (0 extra RAM needed) */
#define SPI_READ_MAX_CHUNK      128

/* Vendor Control Requests (bmRequestType = VENDOR | DEVICE) */
enum {
    /* Common / I2C (24Cxx) */
    REQ_PING         = 0x01, /* IN:  4 bytes [ver_maj, ver_min, max_chunk, features]         */
    REQ_I2C_SCAN     = 0x02, /* IN:  16 bytes (128-bit mask of ACKing 7-bit addrs)           */
    REQ_I2C_PROBE    = 0x03, /* IN:  wValue=7-bit addr -> 1 byte (1=ACK, 0=NACK)             */
    REQ_EEPROM_READ  = 0x04, /* IN:  wValue=mem_addr, wIndex=dev7|(addr_bytes<<8), wLen=N    */
    REQ_EEPROM_WRITE = 0x05, /* OUT: wValue=mem_addr, wIndex=dev7|(addr_bytes<<8), wLen<=64  */
    REQ_GET_STATUS   = 0x06, /* IN:  4 bytes [state, last_err, led, i2c_khz]                 */
    REQ_SET_LED      = 0x07, /* IN:  wValue=0(off), 1(on), 2(auto) -> 1 byte led state       */
    REQ_I2C_RECOVER  = 0x08, /* IN:  9 SCL pulses + STOP -> 1 byte                           */

    /* 3-Wire Half-Duplex SPI (25xxx EEPROM & MX25Lxx / W25Qxx NOR Flash) */
    REQ_SPI_JEDEC    = 0x10, /* IN:  3 bytes [mfr_id, mem_type, capacity_id] (cmd 0x9F)      */
    REQ_SPI_RDSR     = 0x11, /* IN:  1 byte Status Register (cmd 0x05; bit0=WIP, bit1=WEL)   */
    REQ_SPI_CMD      = 0x12, /* IN:  wValue=cmd_id, wIndex=sector_idx -> 1 byte (1=OK,0=ERR) */
    REQ_SPI_READ      = 0x13, /* IN:  wValue=addr[15:0], wIndex=addr[23:16]|(abytes<<8)|keep  */
    REQ_SPI_WRITE     = 0x14, /* OUT: wValue=addr[15:0], wIndex=addr[23:16]|(abytes<<8)       */
    REQ_SPI_READ_CONT = 0x15  /* IN:  continue streaming SPI read (wValue: 1=keep CS, 0=end)  */
};

/* Sub-commands for REQ_SPI_CMD (wValue) */
enum {
    SPI_CMD_UNLOCK       = 0x01, /* WREN + WRSR(0x00) to clear Block Protect bits            */
    SPI_CMD_CHIP_ERASE   = 0x02, /* WREN + CE(0xC7) full chip erase (poll RDSR WIP==0)       */
    SPI_CMD_SECTOR_ERASE = 0x03, /* WREN + SE(0x20) 4KB sector erase (wIndex = sector index) */
    SPI_CMD_RELEASE      = 0x04  /* Release SPI bus to safe idle state                       */
};

/* Device States */
enum {
    DEV_STATE_IDLE = 0,
    DEV_STATE_BUSY = 1
};

/* Error Codes */
enum {
    ERR_OK        = 0,
    ERR_NACK_ADDR = 1,
    ERR_NACK_DATA = 2,
    ERR_BAD_PARAM = 3,
    ERR_BUSY      = 4
};

/* Feature flags returned in REQ_PING byte[3] */
#define FEAT_I2C_24CXX   (1u << 0)
#define FEAT_BUS_SCAN    (1u << 1)
#define FEAT_LED_CTRL    (1u << 2)
#define FEAT_SPI_25XXX   (1u << 3)

/* Helper macros for I2C wIndex packing */
#define PACK_WINDEX(dev7, addr_bytes) \
    ((uint16_t)(((uint16_t)((dev7) & 0x7Fu)) | ((uint16_t)(((addr_bytes) & 0x03u) << 8))))

#define UNPACK_DEV7(windex)       ((uint8_t)((windex) & 0x7Fu))
#define UNPACK_ADDR_BYTES(windex) ((uint8_t)(((windex) >> 8) & 0x03u))

/* Helper macros for SPI wIndex packing: low byte = addr[23:16], bits 8..9 = addr_bytes (2 or 3), bit 15 = keep CS */
#define SPI_FLAG_KEEP_CS              0x8000u
#define PACK_SPI_WINDEX(addr_hi, addr_bytes) \
    ((uint16_t)(((uint16_t)((addr_hi) & 0xFFu)) | ((uint16_t)(((addr_bytes) & 0x03u) << 8))))

#define UNPACK_SPI_ADDR_HI(windex)    ((uint8_t)((windex) & 0xFFu))
#define UNPACK_SPI_ADDR_BYTES(windex) ((uint8_t)(((windex) >> 8) & 0x03u))
#define UNPACK_SPI_KEEP_CS(windex)    (((windex) & SPI_FLAG_KEEP_CS) ? 1u : 0u)

#endif /* ATTINY_EEPROM_PROTOCOL_H */
