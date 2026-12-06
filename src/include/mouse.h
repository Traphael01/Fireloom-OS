#pragma once

#include <stdbool.h>
#include <stdint.h>

void mouse_init(void);
bool mouse_is_ready(void);
bool mouse_poll(int32_t *x, int32_t *y, uint8_t *buttons);
void mouse_usb_report(int8_t dx, int8_t dy, uint8_t buttons);
// Puntatore assoluto (tablet): posizione vera, non delta. Dalla prima
// chiamata il PS/2 viene ignorato (evita doppio pilotaggio).
void mouse_usb_absolute(int32_t x, int32_t xmin, int32_t xmax,
                        int32_t y, int32_t ymin, int32_t ymax,
                        uint8_t buttons);
void mouse_get_debug_state(int32_t *x, int32_t *y, int8_t *dx, int8_t *dy,
                           uint32_t *moving_reports);
