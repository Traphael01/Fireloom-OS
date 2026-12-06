// Fire Loom Panic Handler - RED SCREEN OF DEATH
// Dual mode: framebuffer pixel o VGA text fallback
#include "panic.h"
#include "framebuffer.h"
#include "io.h"
#include "keyboard.h"
#include "power.h"

// ─── VGA fallback (text mode) ─────────────────────────────────────────────────
#define VGA_BUFFER ((uint16_t *)0xb8000)
#define VGA_W 80
#define VGA_H 25

static void vga_red_screen(void)
{
    for (int i = 0; i < VGA_W * VGA_H; i++)
        VGA_BUFFER[i] = (0x4F << 8) | ' ';
}

static void vga_print(int row, int col, const char *text, uint8_t color)
{
    for (int i = 0; text[i]; i++)
        VGA_BUFFER[row * VGA_W + col + i] = (color << 8) | (uint8_t)text[i];
}

static void vga_print_centered(int row, const char *text, uint8_t color)
{
    int len = 0;
    while (text[len]) len++;
    vga_print(row, (VGA_W - len) / 2, text, color);
}

// ─── Framebuffer RSOD ─────────────────────────────────────────────────────────
#define RSOD_BG     0x00CC0000   // rosso
#define RSOD_WHITE  0x00FFFFFF
#define RSOD_YELLOW 0x00FFFF00
#define RSOD_DARK   0x00880000

static void fb_panic_str(uint32_t x, uint32_t y, const char *s, uint32_t fg)
{
    fb_put_str(x, y, s, fg, RSOD_BG);
}

static void fb_panic_str_centered(uint32_t y, const char *s, uint32_t fg)
{
    int len = 0;
    while (s[len]) len++;
    uint32_t x = (fb_width() > (uint32_t)(len * 8))
                 ? (fb_width() - (uint32_t)(len * 8)) / 2
                 : 0;
    fb_panic_str(x, y, s, fg);
}

static void uint32_to_hex(uint32_t num, char *str)
{
    str[0]='0'; str[1]='x';
    for (int i = 7; i >= 0; i--)
    {
        uint8_t d = (num >> (i * 4)) & 0xF;
        str[9 - i] = d < 10 ? '0' + d : 'A' + (d - 10);
    }
    str[10] = '\0';
}

static void uint64_to_hex(uint64_t num, char *str)
{
    str[0]='0'; str[1]='x';
    for (int i = 15; i >= 0; i--)
    {
        uint8_t d = (num >> (i * 4)) & 0xF;
        str[17 - i] = d < 10 ? '0' + d : 'A' + (d - 10);
    }
    str[18] = '\0';
}

// ─── kernel_panic ─────────────────────────────────────────────────────────────
int panic_fault_vector = -1;
uint64_t panic_fault_cr2 = 0;

// Beep PC-speaker senza dipendenze (sicuro anche in contesto di fault).
static void panic_delay(void)
{
    for (volatile unsigned long i = 0; i < 300000ul; i++)
        __asm__ volatile("pause");
}

static void panic_beep_on(void)
{
    uint8_t s = inb(0x61);
    if (s == 0xFF)
        return;
    outb(0x43, 0xB6);
    outb(0x42, 0xA9);
    outb(0x42, 0x07);
    outb(0x61, (uint8_t)(s | 3));
}

static void panic_beep_off(void)
{
    uint8_t s = inb(0x61);
    if (s == 0xFF)
        return;
    outb(0x61, (uint8_t)(s & ~3u));
}

// Suona il vettore: 0 -> 1 beep lungo, n>0 -> n beep corti, -1 -> silenzio.
static void panic_beep_vector(int vector)
{
    if (vector < 0)
        return;
    if (vector == 0)
    {
        panic_beep_on();
        panic_delay(); panic_delay(); panic_delay(); panic_delay();
        panic_beep_off();
        panic_delay();
        return;
    }
    int n = vector > 32 ? 32 : vector;
    for (int i = 0; i < n; i++)
    {
        panic_beep_on();
        panic_delay();
        panic_beep_off();
        panic_delay();
    }
}

void kernel_panic(const char *message, uint32_t error_code, uint64_t address)
{
    __asm__ volatile("cli");

    // Prima di tutto il segnale acustico: se lo schermo e' cieco o il
    // disegno si ripianta, resta comunque il conteggio del fault.
    panic_beep_vector(panic_fault_vector);

    if (fb.ready)
    {
        // Schermo tutto rosso
        fb_fill_rect(0, 0, fb_width(), fb_height(), RSOD_BG);

        uint32_t w = fb_width();
        uint32_t cx = w / 2;
        uint32_t y = 60;

        // Linea decorativa
        fb_hline(cx - 280, y, 560, RSOD_DARK);
        y += 8;

        // Titolo
        fb_panic_str_centered(y,      "* * * FIRE LOOM GOT FUCKED * * *", RSOD_YELLOW);
        y += 24;
        fb_panic_str_centered(y,      "KERNEL PANIC", RSOD_WHITE);
        y += 32;

        fb_hline(cx - 280, y, 560, RSOD_DARK);
        y += 20;

        // Messaggio errore
        fb_panic_str(cx - 280, y, "Error:", RSOD_WHITE);
        fb_panic_str(cx - 280 + 56, y, message, RSOD_YELLOW);
        y += 24;

        // Codice errore
        char code_str[12];
        uint32_to_hex(error_code, code_str);
        fb_panic_str(cx - 280, y, "Code: ", RSOD_WHITE);
        fb_panic_str(cx - 280 + 48, y, code_str, RSOD_YELLOW);
        y += 24;

        // Indirizzo
        if (address != 0)
        {
            char addr_str[20];
            uint64_to_hex(address, addr_str);
            fb_panic_str(cx - 280, y, "RIP: ", RSOD_WHITE);
            fb_panic_str(cx - 280 + 72, y, addr_str, RSOD_YELLOW);
            y += 24;
        }

        // CR2 (solo da eccezione CPU; ha senso per Page Fault)
        if (panic_fault_vector == 14)
        {
            char cr2_str[20];
            uint64_to_hex(panic_fault_cr2, cr2_str);
            fb_panic_str(cx - 280, y, "CR2: ", RSOD_WHITE);
            fb_panic_str(cx - 280 + 72, y, cr2_str, RSOD_YELLOW);
            y += 24;
        }

        y += 20;
        fb_hline(cx - 280, y, 560, RSOD_DARK);
        y += 20;

        fb_panic_str_centered(y, "Press ENTER to reboot", RSOD_WHITE);
    }
    else
    {
        // Fallback VGA
        vga_red_screen();
        vga_print_centered(3,  "=========================================", 0x4F);
        vga_print_centered(4,  "FIRE LOOM GOT FUCKED!", 0x4E);
        vga_print_centered(5,  "=========================================", 0x4F);
        vga_print(8,  10, "Error:   ", 0x4F);
        vga_print(8,  17, message,    0x4E);
        char code_str[12];
        uint32_to_hex(error_code, code_str);
        vga_print(10, 10, "Code: ",   0x4F);
        vga_print(10, 16, code_str,   0x4E);
        if (address != 0)
        {
            char addr_str[20];
            uint64_to_hex(address, addr_str);
            vga_print(11, 10, "RIP: ", 0x4F);
            vga_print(11, 19, addr_str,   0x4E);
        }
        if (panic_fault_vector == 14)
        {
            char cr2_str[20];
            uint64_to_hex(panic_fault_cr2, cr2_str);
            vga_print(12, 10, "CR2: ", 0x4F);
            vga_print(12, 19, cr2_str,   0x4E);
        }
        vga_print_centered(20, "Press ENTER to reboot...", 0x4F);
    }

    // Poll della tastiera normale: include USB/xHCI oltre a PS/2. La RSOD
    // disabilita gli interrupt, quindi deve consumare i report HID in polling.
    while (1)
    {
        char key = 0;
        if (keyboard_poll_char(&key) && (key == '\n' || key == '\r'))
            system_reboot();
    }
}
