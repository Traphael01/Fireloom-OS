// Fire Loom PS/2 Keyboard Driver
#pragma once

#include <stdint.h>
#include <stdbool.h>

// Keyboard ports
#define KEYBOARD_DATA_PORT 0x60
#define KEYBOARD_STATUS_PORT 0x64

// Special keys
#define KEY_BACKSPACE 0x08
#define KEY_TAB 0x09
#define KEY_ENTER 0x0A
#define KEY_ESC 0x1B
#define KEY_UP 0x80
#define KEY_DOWN 0x81
#define KEY_LEFT 0x82
#define KEY_RIGHT 0x83

// Keyboard state
extern bool shift_pressed;
extern bool ctrl_pressed;
extern bool alt_pressed;
extern bool caps_lock;

// Initialize keyboard
void keyboard_init(void);

// Keyboard interrupt handler
void keyboard_handler(void);

// Read character from keyboard (blocking)
char keyboard_getchar(void);

// Poll one character without blocking: true + *out if a valid ASCII key
// was consumed, false otherwise (no data, mouse byte, modifier only,
// unmapped scancode). Never waits for the next byte — for GUI loops.
bool keyboard_poll_char(char *out);

// Raw key event without blocking (per Doom): bit15 pressed, bit14
// sorgente (0=PS/2, 1=USB), bit13 flag E0 (PS/2 esteso), bit7..0 codice
// (scancode set-1 PS/2, usage HID oppure 0xE0|bit per i modifier USB).
// Non consuma la coda ASCII: i due percorsi convivono.
bool keyboard_poll_raw(uint16_t *out);

// Check if key is available
bool keyboard_haschar(void);