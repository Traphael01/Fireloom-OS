#include "mouse.h"
#include "framebuffer.h"
#include "io.h"
#include "xhci.h"

#define PS2_STATUS 0x64
#define PS2_COMMAND 0x64
#define PS2_DATA 0x60

static bool mouse_ready;
static int32_t mouse_x;
static int32_t mouse_y;
static uint8_t packet[3];
static uint8_t packet_index;
static uint8_t mouse_buttons;
static int32_t usb_dx, usb_dy;
static uint8_t usb_buttons;
static bool usb_packet_pending;
static int8_t usb_last_dx, usb_last_dy;
static uint32_t usb_moving_reports;
// Puntatore assoluto (tablet): sopprime il PS/2 (doppio pilotaggio).
static bool suppress_ps2;
static bool usb_abs_pending;
static int32_t usb_abs_x, usb_abs_xmin, usb_abs_xmax;
static int32_t usb_abs_y, usb_abs_ymin, usb_abs_ymax;
static uint8_t usb_abs_buttons;

static void clamp_mouse(void)
{
    int32_t max_x = fb_width() ? (int32_t)fb_width() - 1 : 0;
    int32_t max_y = fb_height() ? (int32_t)fb_height() - 1 : 0;
    if (mouse_x < 0) mouse_x = 0;
    if (mouse_y < 0) mouse_y = 0;
    if (mouse_x > max_x) mouse_x = max_x;
    if (mouse_y > max_y) mouse_y = max_y;
}

void mouse_usb_report(int8_t dx, int8_t dy, uint8_t buttons)
{
    usb_dx += dx;
    usb_dy += dy;
    usb_last_dx = dx;
    usb_last_dy = dy;
    if (dx || dy) usb_moving_reports++;
    usb_buttons = buttons & 0x07;
    usb_packet_pending = true;
}

void mouse_usb_absolute(int32_t x, int32_t xmin, int32_t xmax,
                        int32_t y, int32_t ymin, int32_t ymax,
                        uint8_t buttons)
{
    // Posizione vera scalata sullo schermo (non delta). Da qui il PS/2
    // viene ignorato: con tablet + PS/2 attivi il cursore saltava.
    suppress_ps2 = true;
    int32_t w = fb_width() ? (int32_t)fb_width() : 1;
    int32_t h = fb_height() ? (int32_t)fb_height() : 1;
    if (xmax > xmin)
        usb_abs_x = (int32_t)(((int64_t)(x - xmin) * (w - 1)) /
                              (xmax - xmin));
    else
        usb_abs_x = mouse_x;
    if (ymax > ymin)
        usb_abs_y = (int32_t)(((int64_t)(y - ymin) * (h - 1)) /
                              (ymax - ymin));
    else
        usb_abs_y = mouse_y;
    usb_abs_xmin = xmin; usb_abs_xmax = xmax;
    usb_abs_ymin = ymin; usb_abs_ymax = ymax;
    usb_abs_buttons = buttons & 0x07;
    usb_abs_pending = true;
    usb_moving_reports++;
}

void mouse_get_debug_state(int32_t *x, int32_t *y, int8_t *dx, int8_t *dy,
                           uint32_t *moving_reports)
{
    if (x) *x = mouse_x;
    if (y) *y = mouse_y;
    if (dx) *dx = usb_last_dx;
    if (dy) *dy = usb_last_dy;
    if (moving_reports) *moving_reports = usb_moving_reports;
}

static bool wait_input_clear(void)
{
    for (uint32_t i = 0; i < 100000; ++i)
        if ((inb(PS2_STATUS) & 2) == 0) return true;
    return false;
}

static bool wait_output_full(void)
{
    for (uint32_t i = 0; i < 100000; ++i)
        if (inb(PS2_STATUS) & 1) return true;
    return false;
}

static bool mouse_command(uint8_t command)
{
    if (!wait_input_clear()) return false;
    outb(PS2_COMMAND, 0xD4);
    if (!wait_input_clear()) return false;
    outb(PS2_DATA, command);
    if (!wait_output_full()) return false;
    return inb(PS2_DATA) == 0xFA;
}

void mouse_init(void)
{
    mouse_ready = false;
    packet_index = 0;
    mouse_buttons = 0;
    usb_dx = usb_dy = 0;
    usb_buttons = 0;
    usb_packet_pending = false;
    usb_last_dx = usb_last_dy = 0;
    usb_moving_reports = 0;
    suppress_ps2 = false;
    usb_abs_pending = false;
    usb_abs_x = usb_abs_y = 0;
    mouse_x = (int32_t)fb_width() / 2;
    mouse_y = (int32_t)fb_height() / 2;

    if (!wait_input_clear()) return;
    outb(PS2_COMMAND, 0xA8); // Enable the auxiliary PS/2 port.
    if (!wait_input_clear()) return;
    outb(PS2_COMMAND, 0x20); // Read controller configuration.
    if (!wait_output_full()) return;
    uint8_t config = inb(PS2_DATA);
    config &= (uint8_t)~0x22; // Enable mouse clock; keep mouse IRQ disabled (polling).
    if (!wait_input_clear()) return;
    outb(PS2_COMMAND, 0x60);
    if (!wait_input_clear()) return;
    outb(PS2_DATA, config);

    if (!mouse_command(0xF6)) return; // Use default settings.
    if (!mouse_command(0xF4)) return; // Begin sending motion packets.
    mouse_ready = true;
}

bool mouse_is_ready(void)
{
    return mouse_ready;
}

bool mouse_poll(int32_t *x, int32_t *y, uint8_t *buttons)
{
    xhci_poll();
    if (!x || !y || !buttons) return false;

    if (usb_abs_pending) {
        // Tablet assoluto: posizione vera (clampata), niente accumuli.
        mouse_x = usb_abs_x;
        mouse_y = usb_abs_y;
        mouse_buttons = usb_abs_buttons;
        usb_abs_pending = false;
        clamp_mouse();
        *x = mouse_x; *y = mouse_y; *buttons = mouse_buttons;
        return true;
    }
    if (usb_packet_pending) {
        mouse_x += usb_dx;
        // USB HID relative Y is positive when the pointer moves down.
        mouse_y += usb_dy;
        usb_dx = usb_dy = 0;
        mouse_buttons = usb_buttons;
        usb_packet_pending = false;
        clamp_mouse();
        *x = mouse_x; *y = mouse_y; *buttons = mouse_buttons;
        return true;
    }
    if (!mouse_ready) return false;
    if (suppress_ps2) return false; // tablet assoluto attivo: basta lui

    while (inb(PS2_STATUS) & 1) {
        uint8_t status = inb(PS2_STATUS);
        if (status == 0xFF) break; // Nessun controller i8042 (bus flottante).
        if ((status & 0x20) == 0) break; // Leave keyboard bytes for keyboard.c.
        uint8_t value = inb(PS2_DATA);
        if (packet_index == 0 && (value & 0x08) == 0) continue;
        packet[packet_index++] = value;
        if (packet_index == 3) {
            packet_index = 0;
            if ((packet[0] & 0xC0) == 0) {
                mouse_x += (int8_t)packet[1];
                mouse_y -= (int8_t)packet[2];
                clamp_mouse();
                mouse_buttons = packet[0] & 0x07;
                *x = mouse_x;
                *y = mouse_y;
                *buttons = mouse_buttons;
                return true;
            }
        }
    }
    return false;
}
