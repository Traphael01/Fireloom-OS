// Fire Loom Framebuffer Driver
// Pixel-based graphics via Multiboot2 framebuffer
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// Common 32-bit colors (ARGB)
#define FB_BLACK        0x00000000
#define FB_WHITE        0x00FFFFFF
#define FB_RED          0x00FF0000
#define FB_GREEN        0x0000FF00
#define FB_BLUE         0x000000FF
#define FB_YELLOW       0x00FFFF00
#define FB_CYAN         0x0000FFFF
#define FB_MAGENTA      0x00FF00FF
#define FB_ORANGE       0x00FF8800
#define FB_GRAY         0x00888888
#define FB_DARK_GRAY    0x00333333
#define FB_LIGHT_GRAY   0x00CCCCCC
#define FB_DARK_BLUE    0x00000088
#define FB_DARK_GREEN   0x00008800

// Framebuffer info (filled by fb_init)
typedef struct {
    uint32_t *addr;      // Pointer to framebuffer memory
    uint32_t  width;     // Width in pixels
    uint32_t  height;    // Height in pixels
    uint32_t  pitch;     // Bytes per row
    uint8_t   bpp;       // Bits per pixel
    bool      ready;     // Is framebuffer available?
} framebuffer_t;

extern framebuffer_t fb;

// Initialize framebuffer from Multiboot2 info
bool fb_init(void *multiboot_info);

// Draw a single pixel
void fb_put_pixel(uint32_t x, uint32_t y, uint32_t color);
void fb_put_pixel_alpha(uint32_t x, uint32_t y, uint32_t color, uint8_t alpha);
uint32_t fb_get_pixel(uint32_t x, uint32_t y);
bool fb_begin_frame(uint32_t *buffer, size_t pixel_capacity);
// Open a backbuffer for clients that will repaint every pixel this frame.
// Skips preserving the old screen contents.
bool fb_begin_frame_full(uint32_t *buffer, size_t pixel_capacity);
void fb_present_frame(void);
void fb_front_invalidate(void);

// True se c'e' un frame aperto (tra begin e present): solo allora ha senso
// disegnare nel backbuffer. Fuori frame i blit andrebbero diretti sullo
// schermo visibile (artefatti): i client li saltano.
bool fb_is_frame_open(void);

// Backbuffer attivo (quello passato a fb_begin_frame) o framebuffer
// diretto se nessun frame e' aperto. Per client C che disegnano a blocchi
// (es. Doom): w/h sempre valorizzati quando ritorna true.
bool fb_active_buffer(uint32_t **out, uint32_t *w, uint32_t *h);

// Fill entire screen with a color
void fb_clear(uint32_t color);

// Draw a filled rectangle
void fb_fill_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);

// Draw a rectangle border only
void fb_draw_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color);

// Filled rounded rectangle (Breeze theme): integer math, alpha blending
void fb_round_rect(int x, int y, int w, int h, int r, uint32_t color,
                   uint8_t alpha);

// Vertical gradient c1->c2, opaque (wallpapers, titlebars, buttons)
void fb_vgradient(int x, int y, int w, int h, uint32_t c1, uint32_t c2);

// Vertical gradient with rounded corners (top_only=1: top corners only)
void fb_vgradient_round(int x, int y, int w, int h, int r, uint32_t c1,
                        uint32_t c2, int top_only);

// Wallpaper da BMP24 (buffer pre-scalato a tutto schermo)
bool fb_wallpaper_load(const uint8_t *data, size_t len, int mode);
void fb_wallpaper_clear(void);
bool fb_wallpaper_active(void);
void fb_wallpaper_draw(void);

// Draw a horizontal line
void fb_hline(uint32_t x, uint32_t y, uint32_t len, uint32_t color);

// Draw a vertical line
void fb_vline(uint32_t x, uint32_t y, uint32_t len, uint32_t color);

// Draw a single character (8x16 bitmap font)
void fb_put_char(uint32_t x, uint32_t y, char c, uint32_t fg, uint32_t bg);
void fb_put_char_alpha(uint32_t x, uint32_t y, char c, uint32_t fg, uint8_t alpha);

// Draw a string
void fb_put_str(uint32_t x, uint32_t y, const char *str, uint32_t fg, uint32_t bg);

// Draw a string with no background (transparent)
void fb_put_str_transp(uint32_t x, uint32_t y, const char *str, uint32_t fg);

// Screen dimensions helpers
uint32_t fb_width(void);
uint32_t fb_height(void);
uint8_t fb_bpp(void);
// Ri-punta il framebuffer dopo un cambio modo (driver BGA)
bool fb_set_mode(uint64_t addr, uint32_t w, uint32_t h, uint32_t pitch,
                 uint8_t bpp);
