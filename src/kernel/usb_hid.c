#include "usb_hid.h"
#include "mouse.h"

#define HID_KEY_QUEUE_SIZE 64
// Raw ampia + drop-oldest: i release non devono mai perdersi (con 64 slot
// e drop-newest un release perso = tasto incastrato su "premuto" in Doom).
#define HID_RAW_QUEUE_SIZE 256

// Evento raw uint16_t: bit15 pressed, bit14 sorgente (1=USB), bit7..0 codice.
// USB: usage HID (0x04..) oppure 0xE0|bit per i modifier (0=LCTRL..7=RGUI).
static char key_queue[HID_KEY_QUEUE_SIZE];
static volatile unsigned int key_read, key_write;
static uint16_t raw_queue[HID_RAW_QUEUE_SIZE];
static volatile unsigned int raw_read, raw_write;
static uint8_t previous_keys[6];
static uint8_t previous_mods;
static bool caps_lock_state;
// Ultimo report assoluto ricevuto (diagnostica mouse_raw()).
static uint8_t last_abs_report[8];
static uint8_t last_abs_len;

void usb_hid_get_last_report(uint8_t *len, uint8_t *bytes)
{
    if (len) *len = last_abs_len;
    if (bytes)
        for (unsigned int i = 0; i < 8; i++) bytes[i] = last_abs_report[i];
}

static bool key_was_down(uint8_t usage)
{
    for (unsigned int i = 0; i < 6; ++i)
        if (previous_keys[i] == usage) return true;
    return false;
}

static char usage_to_ascii(uint8_t usage, bool shift)
{
    if (usage >= 0x04 && usage <= 0x1D) {
        char c = (char)('a' + usage - 0x04);
        return (shift != caps_lock_state) ? (char)(c - 'a' + 'A') : c;
    }
    if (usage >= 0x1E && usage <= 0x27) {
        static const char normal[] = "1234567890";
        static const char shifted[] = "!@#$%^&*()";
        unsigned int i = usage - 0x1E;
        return shift ? shifted[i] : normal[i];
    }
    switch (usage) {
    case 0x28: return '\n';
    case 0x29: return 0x1B;
    case 0x2A: return '\b';
    case 0x2B: return '\t';
    case 0x2C: return ' ';
    case 0x2D: return shift ? '_' : '-';
    case 0x2E: return shift ? '+' : '=';
    case 0x2F: return shift ? '{' : '[';
    case 0x30: return shift ? '}' : ']';
    case 0x31: return shift ? '|' : '\\';
    case 0x33: return shift ? ':' : ';';
    case 0x34: return shift ? '"' : '\'';
    case 0x35: return shift ? '~' : '`';
    case 0x36: return shift ? '<' : ',';
    case 0x37: return shift ? '>' : '.';
    case 0x38: return shift ? '?' : '/';
    default: return 0;
    }
}

static void enqueue_key(char c)
{
    unsigned int next = (key_write + 1) % HID_KEY_QUEUE_SIZE;
    if (next == key_read) return; // Drop newest on overflow.
    key_queue[key_write] = c;
    key_write = next;
}

static void enqueue_raw(bool pressed, uint8_t code)
{
    unsigned int next = (raw_write + 1) % HID_RAW_QUEUE_SIZE;
    if (next == raw_read)
        raw_read = (raw_read + 1) % HID_RAW_QUEUE_SIZE; // full: drop oldest
    raw_queue[raw_write] = (uint16_t)(((pressed ? 1u : 0u) << 15) |
                                      (1u << 14) | code);
    raw_write = next;
}

static bool usage_in_report(const uint8_t *report, uint8_t usage)
{
    for (unsigned int i = 2; i < 8; ++i)
        if (report[i] == usage) return true;
    return false;
}

void usb_hid_init(void)
{
    key_read = key_write = 0;
    raw_read = raw_write = 0;
    previous_mods = 0;
    caps_lock_state = false;
    for (unsigned int i = 0; i < 6; ++i) previous_keys[i] = 0;
}

void usb_hid_keyboard_report(const uint8_t *report, size_t length)
{
    // USB HID boot keyboard report: modifier, reserved, six key usages.
    if (!report || length < 8) return;
    bool shift = (report[0] & 0x22) != 0;
    bool caps_down = false;
    for (unsigned int i = 2; i < 8; ++i)
        if (report[i] == 0x39) caps_down = true;
    if (caps_down && !key_was_down(0x39)) caps_lock_state = !caps_lock_state;

    // Raw: transizioni modifier (per Doom: ctrl/alt/shift + press/release).
    uint8_t mods = report[0];
    uint8_t changed = (uint8_t)(mods ^ previous_mods);
    for (unsigned int b = 0; b < 8; ++b)
        if (changed & (1u << b))
            enqueue_raw((mods & (1u << b)) != 0, (uint8_t)(0xE0 | b));
    previous_mods = mods;

    for (unsigned int i = 2; i < 8; ++i) {
        uint8_t usage = report[i];
        if (!usage || usage == 0x01) continue;
        if (!key_was_down(usage))
        {
            enqueue_raw(true, usage);
            char c = usage_to_ascii(usage, shift);
            if (c) enqueue_key(c);
        }
    }
    // Raw: release = usage spariti rispetto al report precedente.
    for (unsigned int i = 0; i < 6; ++i) {
        uint8_t usage = previous_keys[i];
        if (usage && usage != 0x01 && !usage_in_report(report, usage))
            enqueue_raw(false, usage);
    }
    for (unsigned int i = 0; i < 6; ++i) previous_keys[i] = report[i + 2];
}

void usb_hid_mouse_report(const uint8_t *report, size_t length)
{
    // USB HID boot mouse report: buttons, signed X, signed Y, optional wheel.
    if (!report || length < 3) return;
    mouse_usb_report((int8_t)report[1], (int8_t)report[2], report[0] & 0x07);
}

static int32_t abs_field(const uint8_t *report, size_t length,
                         uint16_t bit_off, uint8_t bits, int32_t lo)
{
    // Lettore LE a bit generico (campi 8/16/32 allineati e non).
    if (!bits || bits > 32) return lo;
    if ((size_t)(bit_off + bits) > length * 8u) return lo;
    uint32_t v = 0;
    for (uint8_t i = 0; i < bits; i++)
    {
        uint16_t b = (uint16_t)(bit_off + i);
        if (report[b / 8u] & (uint8_t)(1u << (b % 8u)))
            v |= (uint32_t)1u << i;
    }
    // Sign-extend se il minimo logico e' negativo.
    if (lo < 0 && bits < 32 && (v & ((uint32_t)1u << (bits - 1u))))
        v |= (uint32_t)(0xFFFFFFFFu << bits);
    return (int32_t)v;
}

void usb_hid_mouse_absolute(const uint8_t *report, size_t length,
                            uint16_t ax_off, uint8_t ax_bits,
                            int32_t ax_min, int32_t ax_max,
                            uint16_t ay_off, uint8_t ay_bits,
                            int32_t ay_min, int32_t ay_max,
                            uint16_t btn_off, uint8_t btn_bits)
{
    if (!report || !length) return;
    {
        unsigned int n = length < 8 ? length : 8;
        for (unsigned int i = 0; i < n; i++) last_abs_report[i] = report[i];
        last_abs_len = (uint8_t)length;
    }
    int32_t x = abs_field(report, length, ax_off, ax_bits, ax_min);
    int32_t y = abs_field(report, length, ay_off, ay_bits, ay_min);
    uint8_t buttons = 0;
    if (btn_bits)
    {
        uint32_t b = (uint32_t)abs_field(report, length, btn_off,
                                         btn_bits > 32 ? 32 : btn_bits, 0);
        buttons = (uint8_t)(b & 0x07u);
    }
    mouse_usb_absolute(x, ax_min, ax_max, y, ay_min, ay_max, buttons);
}

bool usb_hid_getchar(char *out)
{
    if (!out || key_read == key_write) return false;
    *out = key_queue[key_read];
    key_read = (key_read + 1) % HID_KEY_QUEUE_SIZE;
    return true;
}

// Un evento raw senza blocco (per Doom: frecce, ctrl/alt, release).
// True + *out se c'e' un evento, false se coda vuota.
bool usb_hid_poll_raw(uint16_t *out)
{
    if (!out || raw_read == raw_write) return false;
    *out = raw_queue[raw_read];
    raw_read = (raw_read + 1) % HID_RAW_QUEUE_SIZE;
    return true;
}

bool usb_hid_haschar(void)
{
    return key_read != key_write;
}
