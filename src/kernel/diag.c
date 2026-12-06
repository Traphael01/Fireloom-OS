// Fire Loom Boot Diagnostics - implementazione (solo port I/O, no heap/IRQ)
#include "diag.h"
#include "io.h"
#include <stdbool.h>
#include <stdint.h>

#define KBD_STATUS 0x64
#define KBD_DATA   0x60

static void diag_delay(void)
{
    for (volatile unsigned long i = 0; i < 300000ul; i++)
        __asm__ volatile("pause");
}

static bool kbd_in_empty(void)
{
    for (int i = 0; i < 200000; i++)
    {
        uint8_t s = inb(KBD_STATUS);
        if (s == 0xFF)
            return false; // nessun controller
        if ((s & 2) == 0)
            return true;
    }
    return false;
}

static bool kbd_out_full(void)
{
    for (int i = 0; i < 200000; i++)
    {
        uint8_t s = inb(KBD_STATUS);
        if (s == 0xFF)
            return false;
        if (s & 1)
            return true;
    }
    return false;
}

// Imposta i LED (bit1=CapsLock 0x04). Ritorna false se assente/occupato.
static bool kbd_set_led(uint8_t mask)
{
    if (!kbd_in_empty())
        return false;
    outb(KBD_DATA, 0xED);
    if (!kbd_out_full() || inb(KBD_DATA) != 0xFA)
        return false;
    if (!kbd_in_empty())
        return false;
    outb(KBD_DATA, mask);
    if (!kbd_out_full() || inb(KBD_DATA) != 0xFA)
        return false;
    return true;
}

void diag_stage(int n)
{
    // Codice sempre visibile su VGA legacy (innocuo sotto GOP).
    // Manteniamo il feedback visivo, ma niente beep: i portatili possono
    // riprodurli ad alto volume durante ogni fase del boot.
    ((volatile uint16_t *)0xb8000)[0] = (uint16_t)((0x1Fu << 8) | (uint8_t)('0' + n));
    for (int i = 0; i < n; i++)
    {
        kbd_set_led(0x04); // CapsLock on
        diag_delay();
        kbd_set_led(0x00); // tutti spenti
        diag_delay();
    }
    kbd_set_led(0x00);
}

void diag_alert(void)
{
    ((volatile uint16_t *)0xb8000)[0] = (uint16_t)((0x4Fu << 8) | (uint8_t)'!');
    for (int i = 0; i < 3; i++)
    {
        kbd_set_led(0x07); // tutti i LED
        diag_delay(); diag_delay(); diag_delay(); diag_delay();
        kbd_set_led(0x00);
        diag_delay();
    }
    kbd_set_led(0x00);
}
