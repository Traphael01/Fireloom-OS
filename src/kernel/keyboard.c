// Fire Loom Keyboard Driver - POLLING VERSION
#include "keyboard.h"
#include "pic.h"
#include "io.h"
#include "usb_hid.h"
#include "xhci.h"
#include "sysinfo.h"

bool shift_pressed = false;
bool ctrl_pressed  = false;
bool alt_pressed   = false;
bool caps_lock     = false;

static const char scancode_to_ascii[] = {
    0,   0,   '1','2','3','4','5','6','7','8','9','0','-','=','\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n',
    0,   'a','s','d','f','g','h','j','k','l',';','\'','`',
    0,   '\\','z','x','c','v','b','n','m',',','.','/', 0,
    '*', 0,  ' '
};

static const char scancode_to_ascii_shift[] = {
    0,   0,   '!','@','#','$','%','^','&','*','(',')',  '_','+','\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n',
    0,   'A','S','D','F','G','H','J','K','L',':','"', '~',
    0,   '|','Z','X','C','V','B','N','M','<','>','?', 0,
    '*', 0,  ' '
};

// Su PC reali senza controller i8042 il bus fluttua a 0xFF: in quel caso
// si usa solo USB e si ignorano le porte PS/2 (evita loop infiniti).
static bool ps2_available = true;

// Coda eventi raw PS/2 (per Doom): bit15 pressed, bit14 0=PS/2,
// bit13 flag E0 (tasto esteso: frecce, RCTRL...), bit7..0 scancode set-1.
// Convive con il percorso ASCII: stesso byte, due code.
// 256 slot + drop-oldest: un release non deve mai perdersi (tasto
// incastrato su "premuto"), meglio buttare l'evento piu' vecchio.
#define KB_RAW_QUEUE_SIZE 256
static uint16_t kb_raw_queue[KB_RAW_QUEUE_SIZE];
static volatile unsigned int kb_raw_read, kb_raw_write;
static bool ps2_e0, ps2_f0;

static void kb_push_raw(bool pressed, uint8_t code, bool e0)
{
    unsigned int next = (kb_raw_write + 1) % KB_RAW_QUEUE_SIZE;
    if (next == kb_raw_read)
        kb_raw_read = (kb_raw_read + 1) % KB_RAW_QUEUE_SIZE; // full: drop oldest
    kb_raw_queue[kb_raw_write] = (uint16_t)(((pressed ? 1u : 0u) << 15) |
                                            ((e0 ? 1u : 0u) << 13) | code);
    kb_raw_write = next;
}

// Processa UN byte PS/2 (gia' letto dalla porta, non mouse).
// Aggiorna modificatori, accoda l'evento raw e, se e' un tasto ASCII
// premuto, lo scrive in *out e ritorna true. Stesso comportamento ASCII
// di prima: i prefissi E0/F0 da soli non producono nulla.
static bool kb_handle_byte(uint8_t sc, char *out)
{
    if (sc == 0xE0) { ps2_e0 = true; return false; }
    if (sc == 0xF0) { ps2_f0 = true; return false; }
    bool e0 = ps2_e0;
    bool release = ps2_f0 || (sc & 0x80);
    uint8_t code = (uint8_t)(sc & 0x7F);
    ps2_e0 = ps2_f0 = false;

    kb_push_raw(!release, code, e0);
    if (e0) return false; // tasti estesi: solo raw, mai ASCII

    if (release)
    {
        if (code == 0x2A || code == 0x36) shift_pressed = false;
        else if (code == 0x1D) ctrl_pressed = false;
        else if (code == 0x38) alt_pressed  = false;
        return false;
    }

    if (code == 0x2A || code == 0x36) { shift_pressed = true;  return false; }
    if (code == 0x1D)                 { ctrl_pressed  = true;  return false; }
    if (code == 0x38)                 { alt_pressed   = true;  return false; }
    if (code == 0x3A)                 { caps_lock = !caps_lock; return false; }

    if (code < sizeof(scancode_to_ascii))
    {
        char c = shift_pressed
            ? scancode_to_ascii_shift[code]
            : scancode_to_ascii[code];

        if (!shift_pressed && caps_lock && c >= 'a' && c <= 'z')
            c = c - 'a' + 'A';

        if (c != 0)
        {
            if (out) *out = c;
            return true;
        }
    }
    return false;
}

// Un evento raw senza blocco (per Doom). True + *out se presente.
bool keyboard_poll_raw(uint16_t *out)
{
    xhci_poll();
    uint16_t ev;
    if (usb_hid_poll_raw(&ev))
    {
        if (out) *out = ev;
        return true;
    }
    if (!ps2_available) return false;
    uint8_t status = inb(KEYBOARD_STATUS_PORT);
    if (status == 0xFF) { ps2_available = false; return false; }
    // Pompa UN byte PS/2 nella coda raw (e ASCII), poi drena la raw.
    if ((status & 1) && !(status & 0x20))
    {
        uint8_t sc = inb(KEYBOARD_DATA_PORT);
        char ignored;
        kb_handle_byte(sc, &ignored);
    }
    if (kb_raw_read == kb_raw_write) return false;
    if (out) *out = kb_raw_queue[kb_raw_read];
    kb_raw_read = (kb_raw_read + 1) % KB_RAW_QUEUE_SIZE;
    return true;
}

void keyboard_init(void)
{
    // Abilita IRQ1 sul PIC così non rimane pending e non causa GPF
    pic_enable_irq(1);
    // Svuota eventuali byte stantii e rileva l'assenza del controller.
    for (int i = 0; i < 1000; i++)
    {
        uint8_t status = inb(KEYBOARD_STATUS_PORT);
        if (status == 0xFF) { ps2_available = false; break; }
        if ((status & 1) == 0) break;
        (void)inb(KEYBOARD_DATA_PORT);
    }
    if (inb(KEYBOARD_STATUS_PORT) == 0xFF) ps2_available = false;
}

char keyboard_getchar(void)
{
    while (1)
    {
        char usb_char;
        xhci_poll();
        if (usb_hid_getchar(&usb_char)) return usb_char;
        if (!ps2_available) { cpu_idle_wait(); continue; }
        // Aspetta che ci sia un byte disponibile
        uint8_t status;
        while (((status = inb(KEYBOARD_STATUS_PORT)) & 1) == 0) {
            xhci_poll();
            if (usb_hid_getchar(&usb_char)) return usb_char;
            cpu_idle_wait(); // hlt: sveglia subito su IRQ tastiera/PIT
        }
        if (status == 0xFF) { ps2_available = false; continue; }

        uint8_t scancode = inb(KEYBOARD_DATA_PORT);
        if (status & 0x20) continue; // Ignore auxiliary-device (mouse) bytes.

        char c;
        if (kb_handle_byte(scancode, &c)) return c;
    }
}

bool keyboard_poll_char(char *out)
{
    char usb_char;
    xhci_poll();
    if (usb_hid_getchar(&usb_char))
    {
        if (out) *out = usb_char;
        return true;
    }

    // Single non-blocking PS/2 check: never wait for the next byte.
    // This keeps GUI loops (TkLoom 30Hz) running even without keys,
    // so mouse_poll()/xhci_poll() in idle() keep updating the pointer.
    if (!ps2_available) return false;
    uint8_t status = inb(KEYBOARD_STATUS_PORT);
    if (status == 0xFF) { ps2_available = false; return false; }
    if ((status & 1) == 0) return false;   // no data
    if (status & 0x20) return false;       // mouse byte: leave it to mouse.c

    uint8_t scancode = inb(KEYBOARD_DATA_PORT);

    char c;
    if (kb_handle_byte(scancode, &c))
    {
        if (out) *out = c;
        return true;
    }
    return false;
}

bool keyboard_haschar(void)
{
    // HID completions are consumed by polling, so poll xHCI before checking
    // the USB keyboard queue (also used by MicroPython/TkLoom).
    xhci_poll();
    if (usb_hid_haschar()) return true;
    if (!ps2_available) return false;
    uint8_t status = inb(KEYBOARD_STATUS_PORT);
    if (status == 0xFF) { ps2_available = false; return false; }
    return ((status & 1) != 0 && (status & 0x20) == 0);
}
