#ifndef __usbconfig_h_included__
#define __usbconfig_h_included__

/*
 * V-USB configuration for Digispark ATtiny85 (16.5 MHz internal PLL RC)
 *
 * Digispark Hardware Wiring:
 *   USB D-  -> PB3 (P3)
 *   USB D+  -> PB4 (P4, Pin Change Interrupt PCINT4 / PCINT0_vect)
 *   I2C SDA -> PB0 (P0)
 *   LED     -> PB1 (P1, onboard LED)
 *   I2C SCL -> PB2 (P2)
 */

/* ---------------------------- Hardware Config ---------------------------- */

#define USB_CFG_IOPORTNAME      B
#define USB_CFG_DMINUS_BIT      3
#define USB_CFG_DPLUS_BIT       4
#define USB_CFG_CLOCK_KHZ       (F_CPU / 1000)
#define USB_CFG_CHECK_CRC       0

/* ----------------------- Optional Hardware Config ------------------------ */

/* D- pull-up is hardwired on Digispark, so no software pull-up pin */

/* --------------------------- Functional Range ---------------------------- */

#define USB_CFG_HAVE_INTRIN_ENDPOINT        0
#define USB_CFG_HAVE_INTRIN_ENDPOINT3       0
#define USB_CFG_EP3_NUMBER                  3
#define USB_CFG_IMPLEMENT_HALT              0
#define USB_CFG_SUPPRESS_INTR_CODE          0
#define USB_CFG_INTR_POLL_INTERVAL          10
#define USB_CFG_IS_SELF_POWERED             0
#define USB_CFG_MAX_BUS_POWER               100
#define USB_CFG_IMPLEMENT_FN_WRITE          1
#define USB_CFG_IMPLEMENT_FN_READ           1
#define USB_CFG_IMPLEMENT_FN_WRITEOUT       0
#define USB_CFG_HAVE_FLOWCONTROL            0
#define USB_CFG_DRIVER_FLASH_PAGE           0
#define USB_CFG_LONG_TRANSFERS              0
#define USB_COUNT_SOF                       0
#define USB_CFG_CHECK_DATA_TOGGLING         0
#define USB_CFG_HAVE_MEASURE_FRAME_LENGTH   1
#define USB_USE_FAST_CRC                    0

/* Calibrate OSCCAL safely on USB reset for Digispark 16.5 MHz operation */
#ifndef __ASSEMBLER__
#include <avr/interrupt.h>
extern void hadUsbReset(void);
#endif
#define USB_RESET_HOOK(resetStarts)  if(!(resetStarts)){cli(); hadUsbReset(); sei();}

/* -------------------------- Device Description --------------------------- */

/* Obdev/VOTI free shared VID:PID (0x16c0:0x05dc) for libusb custom devices */
#define USB_CFG_VENDOR_ID       0xc0, 0x16
#define USB_CFG_DEVICE_ID       0xdc, 0x05
#define USB_CFG_DEVICE_VERSION  0x00, 0x01

#define USB_CFG_VENDOR_NAME     'M','a','r','c','o','s','L','a','b'
#define USB_CFG_VENDOR_NAME_LEN 9

#define USB_CFG_DEVICE_NAME     'A','T','t','i','n','y','8','5','-','E','E','P','R','O','M'
#define USB_CFG_DEVICE_NAME_LEN 15

#define USB_CFG_DEVICE_CLASS        0xff
#define USB_CFG_DEVICE_SUBCLASS     0
#define USB_CFG_INTERFACE_CLASS     0
#define USB_CFG_INTERFACE_SUBCLASS  0
#define USB_CFG_INTERFACE_PROTOCOL  0
#define USB_CFG_HID_REPORT_DESCRIPTOR_LENGTH 0

/* ----------------------- Descriptor Properties --------------------------- */

#define USB_CFG_DESCR_PROPS_DEVICE                  0
#define USB_CFG_DESCR_PROPS_CONFIGURATION           0
#define USB_CFG_DESCR_PROPS_STRINGS                 0
#define USB_CFG_DESCR_PROPS_STRING_0                0
#define USB_CFG_DESCR_PROPS_STRING_VENDOR           0
#define USB_CFG_DESCR_PROPS_STRING_PRODUCT          0
#define USB_CFG_DESCR_PROPS_STRING_SERIAL_NUMBER    0
#define USB_CFG_DESCR_PROPS_HID                     0
#define USB_CFG_DESCR_PROPS_HID_REPORT              0
#define USB_CFG_DESCR_PROPS_UNKNOWN                 0

/* ------------------ Interrupt Config (Digispark PB4) --------------------- */

#define USB_INTR_CFG            PCMSK
#define USB_INTR_CFG_SET        (1 << USB_CFG_DPLUS_BIT)
#define USB_INTR_CFG_CLR        0
#define USB_INTR_ENABLE         GIMSK
#define USB_INTR_ENABLE_BIT     PCIE
#define USB_INTR_PENDING        GIFR
#define USB_INTR_PENDING_BIT    PCIF
#define USB_INTR_VECTOR         PCINT0_vect

#endif /* __usbconfig_h_included__ */
