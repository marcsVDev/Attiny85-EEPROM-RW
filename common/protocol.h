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
#define PROTO_VERSION_MINOR     0

/* Maximum payload per single USB control transfer (matches ATtiny85 RAM buffer) */
#define EEPROM_MAX_CHUNK        32

/* Vendor Control Requests (bmRequestType = VENDOR | DEVICE) */
enum {
    REQ_PING         = 0x01, /* IN:  returns 4 bytes [ver_maj, ver_min, max_chunk, features] */
    REQ_I2C_SCAN     = 0x02, /* IN:  returns 16 bytes (128-bit mask of ACKing 7-bit addrs)   */
    REQ_I2C_PROBE    = 0x03, /* IN:  wValue=7-bit addr -> returns 1 byte (1=ACK, 0=NACK)     */
    REQ_EEPROM_READ  = 0x04, /* IN:  wValue=mem_addr, wIndex=dev7|(addr_bytes<<8), wLen=N    */
    REQ_EEPROM_WRITE = 0x05, /* OUT: wValue=mem_addr, wIndex=dev7|(addr_bytes<<8), wLen<=32  */
    REQ_GET_STATUS   = 0x06, /* IN:  returns 4 bytes [state, last_err, led, i2c_khz]         */
    REQ_SET_LED      = 0x07, /* OUT/IN: wValue=0 (off), 1 (on), 2 (auto) -> returns 1 byte   */
    REQ_I2C_RECOVER  = 0x08  /* IN:  sends 9 SCL pulses + STOP to unstick bus -> 1 byte      */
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

/* Helper macros for wIndex packing */
#define PACK_WINDEX(dev7, addr_bytes) \
    ((uint16_t)(((uint16_t)((dev7) & 0x7Fu)) | ((uint16_t)(((addr_bytes) & 0x03u) << 8))))

#define UNPACK_DEV7(windex)       ((uint8_t)((windex) & 0x7Fu))
#define UNPACK_ADDR_BYTES(windex) ((uint8_t)(((windex) >> 8) & 0x03u))

#endif /* ATTINY_EEPROM_PROTOCOL_H */
