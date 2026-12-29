// Player input: USB game controllers and keyboards behind the Fruit Jam's
// hub, and the board's own buttons.
//
// - XInput controllers (Logitech F310 in X mode, Xbox 360 wired): a TinyUSB
//   class driver of our own (vendor class 0xFF / 0x5D / 0x01).
// - HID keyboards (boot protocol): arrows, Ctrl / Space / Z fire, Alt / X
//   button 2, 5 coin, 1 / 2 start, 9 service, F2 test switch.
// - Board buttons: btn1 coin, btn2 start, btn3 fire.
#ifndef INPUT_H
#define INPUT_H

#include <stdbool.h>
#include <stdint.h>

// logical inputs (active high)
#define IN_UP     0x0001
#define IN_DOWN   0x0002
#define IN_LEFT   0x0004
#define IN_RIGHT  0x0008
#define IN_FIRE   0x0010
#define IN_B2     0x0020
#define IN_START1 0x0040
#define IN_START2 0x0080
#define IN_COIN1  0x0100
#define IN_COIN2  0x0200
#define IN_SERVICE 0x0400
#define IN_TEST   0x0800

bool input_init(void);
// Run the USB host stack; call often (at least once a frame).
void input_task(void);
// All sources combined.
uint32_t input_state(void);

// events for the console (set by the drivers; read and cleared by the caller)
typedef struct {
	uint16_t vid, pid;
	uint8_t kind;           // 1 XInput, 2 keyboard, 3 other HID
	uint8_t mounted;        // 1 mounted, 0 unmounted
	uint8_t daddr;
} input_event_t;
bool input_poll_event(input_event_t *e);

#endif
