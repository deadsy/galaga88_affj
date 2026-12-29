// TinyUSB configuration: host only, on the PIO-USB root port (the Fruit Jam's
// on-board hub on GPIO1/2).
#ifndef TUSB_CONFIG_H
#define TUSB_CONFIG_H

#define CFG_TUSB_MCU               OPT_MCU_RP2040   // also RP2350
#define CFG_TUSB_OS                OPT_OS_PICO
#ifndef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG             0
#endif

#define CFG_TUH_ENABLED            1
#define CFG_TUH_RPI_PIO_USB        1
#define BOARD_TUH_RHPORT           1                // PIO-USB
#define CFG_TUH_MAX_SPEED          OPT_MODE_FULL_SPEED

#define CFG_TUH_ENUMERATION_BUFSIZE 512

#define CFG_TUH_HUB                1
#define CFG_TUH_DEVICE_MAX         4
#define CFG_TUH_HID                4
#define CFG_TUH_HID_EPIN_BUFSIZE   64
#define CFG_TUH_HID_EPOUT_BUFSIZE  64

#endif
