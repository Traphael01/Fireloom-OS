#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// HID boot-protocol report consumers. The USB host controller calls these
// after completing interrupt-IN transfers for class 3, subclass 1 devices.
void usb_hid_init(void);
void usb_hid_keyboard_report(const uint8_t *report, size_t length);
void usb_hid_mouse_report(const uint8_t *report, size_t length);
// Puntatore assoluto (tablet): campi estratti dal report descriptor
// (offset in bit, LE). mouse.c scala sulle dimensioni schermo.
void usb_hid_mouse_absolute(const uint8_t *report, size_t length,
                            uint16_t ax_off, uint8_t ax_bits,
                            int32_t ax_min, int32_t ax_max,
                            uint16_t ay_off, uint8_t ay_bits,
                            int32_t ay_min, int32_t ay_max,
                            uint16_t btn_off, uint8_t btn_bits);
bool usb_hid_getchar(char *out);
void usb_hid_get_last_report(uint8_t *len, uint8_t *bytes);
bool usb_hid_haschar(void);
// Evento tastiera raw (bit15 pressed, bit14=1 USB, bit7..0 codice).
// Non consuma la coda ASCII: i due percorsi convivono.
bool usb_hid_poll_raw(uint16_t *out);

