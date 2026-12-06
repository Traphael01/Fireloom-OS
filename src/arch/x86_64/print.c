// Fire Loom Print — dual mode: framebuffer pixel o VGA text fallback
#include "print.h"
#include "framebuffer.h"
#include "string.h"

// ─── VGA text mode (fallback) ─────────────────────────────────────────────────
#define NUM_COLS 80
#define NUM_ROWS 25

struct Char { uint8_t character; uint8_t color; };
static struct Char *vga_buffer = (struct Char *)0xb8000;
static size_t  vga_col   = 0;
static size_t  vga_row   = 0;
static uint8_t vga_color = PRINT_COLOR_WHITE | (PRINT_COLOR_BLACK << 4);

// ─── Framebuffer text state ───────────────────────────────────────────────────
#define FONT_W 8
#define FONT_H 16
#define FB_TEXT_Y0 44    // sotto la titlebar
#define FB_TEXT_X0 4

static uint32_t fb_col = 0;
static uint32_t fb_row = 0;
static uint32_t fb_fg  = 0x00FFFFFF; // white
static uint32_t fb_bg  = 0x00000000; // black

// Splash boot: nasconde le scritte framebuffer (logo al loro posto).
static bool fb_mute = false;
void print_fb_mute(bool m) { fb_mute = m; }

// Mappa i 16 colori VGA -> 32bit RGB
static const uint32_t color_map[16] = {
    0x00000000, 0x000000AA, 0x0000AA00, 0x0000AAAA,
    0x00AA0000, 0x00AA00AA, 0x00AA5500, 0x00AAAAAA,
    0x00555555, 0x005555FF, 0x0055FF55, 0x0055FFFF,
    0x00FF5555, 0x00FF55FF, 0x00FFFF55, 0x00FFFFFF,
};

static uint32_t fb_max_cols(void) { return (fb_width()  - FB_TEXT_X0) / FONT_W; }
static uint32_t fb_max_rows(void) { return (fb_height() - FB_TEXT_Y0) / FONT_H; }

static void fb_clear_text_row(uint32_t r)
{
    fb_fill_rect(0, FB_TEXT_Y0 + r * FONT_H, fb_width(), FONT_H, fb_bg);
}

static void fb_scroll_up(void)
{
    uint32_t rows = fb_max_rows();
    uint32_t w    = fb_width();
    // Copia ogni riga pixel per pixel una riga su
    for (uint32_t r = 1; r < rows; r++)
    {
        uint32_t src_y = FB_TEXT_Y0 + r * FONT_H;
        uint32_t dst_y = FB_TEXT_Y0 + (r - 1) * FONT_H;
        for (uint32_t py = 0; py < FONT_H; py++)
        {
            uint32_t *src = (uint32_t *)((uint8_t *)fb.addr + (src_y + py) * fb.pitch);
            uint32_t *dst = (uint32_t *)((uint8_t *)fb.addr + (dst_y + py) * fb.pitch);
            for (uint32_t x = 0; x < w; x++)
                dst[x] = src[x];
        }
    }
    fb_clear_text_row(rows - 1);
}

static void fb_newline(void)
{
    fb_col = 0;
    if (fb_row < fb_max_rows() - 1) { fb_row++; }
    else                             { fb_scroll_up(); }
}

static void fb_put_at(uint32_t col, uint32_t row, char c)
{
    fb_put_char(FB_TEXT_X0 + col * FONT_W, FB_TEXT_Y0 + row * FONT_H, c, fb_fg, fb_bg);
}

// ─── VGA helpers ─────────────────────────────────────────────────────────────
static void vga_clear_row(size_t r)
{
    struct Char empty = { ' ', vga_color };
    for (size_t c = 0; c < NUM_COLS; c++)
        vga_buffer[c + NUM_COLS * r] = empty;
}

static void vga_newline(void)
{
    vga_col = 0;
    if (vga_row < NUM_ROWS - 1) { vga_row++; return; }
    for (size_t r = 1; r < NUM_ROWS; r++)
        for (size_t c = 0; c < NUM_COLS; c++)
            vga_buffer[c + NUM_COLS * (r-1)] = vga_buffer[c + NUM_COLS * r];
    vga_clear_row(NUM_ROWS - 1);
}

// ─── Public API ──────────────────────────────────────────────────────────────
void print_clear(void)
{
    if (fb.ready)
    {
        fb_fill_rect(0, FB_TEXT_Y0, fb_width(), fb_height() - FB_TEXT_Y0, fb_bg);
        fb_col = 0; fb_row = 0;
    }
    else
    {
        for (size_t i = 0; i < NUM_ROWS; i++) vga_clear_row(i);
        vga_col = 0; vga_row = 0;
    }
}

void print_char(char c)
{
    if (fb.ready)
    {
        if (fb_mute) return;
        if (c == '\n') { fb_newline(); return; }
        if (c == '\b')
        {
            if (fb_col > 0) { fb_col--; }
            else if (fb_row > 0) { fb_row--; fb_col = fb_max_cols() - 1; }
            fb_put_at(fb_col, fb_row, ' ');
            return;
        }
        if (fb_col >= fb_max_cols()) fb_newline();
        fb_put_at(fb_col, fb_row, c);
        fb_col++;
    }
    else
    {
        if (c == '\n') { vga_newline(); return; }
        if (c == '\b')
        {
            if (vga_col > 0) vga_col--;
            vga_buffer[vga_col + NUM_COLS * vga_row] = (struct Char){ ' ', vga_color };
            return;
        }
        if (vga_col >= NUM_COLS) vga_newline();
        vga_buffer[vga_col + NUM_COLS * vga_row] = (struct Char){ (uint8_t)c, vga_color };
        vga_col++;
    }
}

void print_str(const char *str)
{
    for (size_t i = 0; str[i] != '\0'; i++)
        print_char(str[i]);
}

void print_set_color(uint8_t foreground, uint8_t background)
{
    if (fb.ready)
    {
        fb_fg = color_map[foreground & 0xF];
        fb_bg = color_map[background & 0xF];
    }
    else
    {
        vga_color = foreground | (background << 4);
    }
}
