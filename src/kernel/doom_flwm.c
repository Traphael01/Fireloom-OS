// DOOM su FireLoom dentro flwm - implementazione backend doomgeneric.
#include "doom_flwm.h"

#include "doomgeneric.h"
#include "doomkeys.h"
#include "framebuffer.h"
#include "keyboard.h"
#include "scheduler.h"
#include "exfat.h"
#include "string.h"
#include "print.h"
#include "libc/stdio.h"

#ifndef DOOMGENERIC_RESX
#define DOOMGENERIC_RESX 640
#endif
// I nomi KEY_* esistono in DUE header con valori diversi: keyboard.h
// (console ASCII: ENTER=0x0A, BACKSPACE=0x08) e doomkeys.h (Doom: 13,
// 0x7f). keyboard.h e' incluso dopo e vinceva: l'INVIO arrivava al
// motore come 10 e il menu lo ignorava. Qui dentro servono quelli Doom.
#undef KEY_ENTER
#undef KEY_BACKSPACE
#define KEY_ENTER 13
#define KEY_BACKSPACE 0x7f
#ifndef DOOMGENERIC_RESY
#define DOOMGENERIC_RESY 400
#endif

// Coda eventi Doom (pressed<<8 | key), come gli altri backend.
// 256 slot + drop-oldest: il release deve sempre passare, altrimenti il
// tasto resta incastrato su "premuto" e la pressione dopo viene ignorata.
#define DOOM_KEYQUEUE_SIZE 256

extern exfat_mount_t global_exfat;
extern bool exfat_available;

static bool doom_running = false;
static int32_t doom_dst_x = 0, doom_dst_y = 0;
static uint32_t doom_dst_w = DOOMGENERIC_RESX, doom_dst_h = DOOMGENERIC_RESY;
// Frame presentati da DG_DrawFrame (battito: se avanza, il gioco gira).
static uint32_t doom_frames = 0;
// Tick consecutivi oltre 2s: gioco incastrato -> stop pulito (la finestra
// si chiude, il resto vive). Un loop infinito in C non e' interrompibile
// senza scheduler preemptive: questo copre i casi lenti-ma-vivi.
static unsigned int doom_slow_ticks = 0;
static char doom_title[64] = "DOOM";
// Ultimo motivo di avvio fallito (per l'alert, niente freeze muti).
static char doom_err[64] = "";

const char *doom_flwm_error(void)
{
    return doom_err;
}

// Coda eventi Doom (pressed<<8 | key), come gli altri backend.
static uint16_t doom_queue[DOOM_KEYQUEUE_SIZE];
static unsigned int doom_q_read, doom_q_write;
static bool doom_down[512];

static void doom_key_reset(void)
{
    doom_q_read = doom_q_write = 0;
    for (unsigned int i = 0; i < 512; i++) doom_down[i] = false;
}

static void doom_push(bool pressed, uint16_t key)
{
    if (key == 0 || key >= 512) return;
    if (pressed)
    {
        if (doom_down[key]) return; // antiripetizione PS/2
        doom_down[key] = true;
    }
    else
    {
        if (!doom_down[key]) return; // release senza press: scarta
        doom_down[key] = false;
    }
    unsigned int next = (doom_q_write + 1) % DOOM_KEYQUEUE_SIZE;
    if (next == doom_q_read)
        doom_q_read = (doom_q_read + 1) % DOOM_KEYQUEUE_SIZE; // full: drop oldest
    doom_queue[doom_q_write] = (uint16_t)(((pressed ? 1u : 0u) << 8) | (key & 0xFFu));
    doom_q_write = next;
}

// ─── Traduttori in keycode Doom ─────────────────────────────────────────────
// PS/2 set-1 (+ flag E0). Lettere gia' minuscole (i_input gestisce shift).
static uint16_t doom_ps2(bool e0, uint8_t code)
{
    if (!e0)
    {
        switch (code)
        {
        case 0x01: return KEY_ESCAPE;
        case 0x0E: return KEY_BACKSPACE;
        case 0x0F: return KEY_TAB;
        case 0x1C: return KEY_ENTER;
        case 0x1D: return KEY_FIRE;   // CTRL spara
        case 0x38: return KEY_LALT;   // ALT strafe
        case 0x39: return KEY_USE;    // SPAZIO usa/apri
        case 0x2A: case 0x36: return KEY_RSHIFT;
        case 0x3A: return KEY_CAPSLOCK;
        case 0x0C: return KEY_MINUS;
        case 0x0D: return KEY_EQUALS;
        case 0x3B: return KEY_F1;
        case 0x3C: return KEY_F2;
        case 0x3D: return KEY_F3;
        case 0x3E: return KEY_F4;
        case 0x3F: return KEY_F5;
        case 0x40: return KEY_F6;
        case 0x41: return KEY_F7;
        case 0x42: return KEY_F8;
        case 0x43: return KEY_F9;
        case 0x44: return KEY_F10;
        case 0x57: return KEY_F11;
        case 0x58: return KEY_F12;
        default: break;
        }
        if ((code >= 0x02 && code <= 0x0B)) // 1..0
        {
            static const char digits[] = "1234567890";
            return (uint16_t)digits[code - 0x02];
        }
        if (code >= 0x10 && code <= 0x19) return (uint16_t)('q' + code - 0x10);
        if (code >= 0x1E && code <= 0x26) return (uint16_t)('a' + code - 0x1E);
        if (code >= 0x2C && code <= 0x32) return (uint16_t)('z' + code - 0x2C);
        switch (code)
        {
        case 0x1A: return '[';
        case 0x1B: return ']';
        case 0x27: return ';';
        case 0x28: return '\'';
        case 0x29: return '`';
        case 0x2B: return '\\';
        case 0x33: return ',';
        case 0x34: return '.';
        case 0x35: return '/';
        default: return 0;
        }
    }
    switch (code) // prefisso E0: frecce e tasti estesi
    {
    case 0x48: return KEY_UPARROW;
    case 0x50: return KEY_DOWNARROW;
    case 0x4B: return KEY_LEFTARROW;
    case 0x4D: return KEY_RIGHTARROW;
    case 0x1C: return KEY_ENTER;
    case 0x35: return '/';
    case 0x1D: return KEY_FIRE;
    case 0x38: return KEY_LALT;
    case 0x52: return KEY_INS;
    case 0x53: return KEY_DEL;
    case 0x47: return KEY_HOME;
    case 0x4F: return KEY_END;
    case 0x49: return KEY_PGUP;
    case 0x51: return KEY_PGDN;
    default: return 0;
    }
}

// HID boot-protocol usage (+ 0xE0|bit per i modifier).
static uint16_t doom_hid(uint8_t code)
{
    if (code >= 0xE0) // modifier: bit0 LCTRL..bit7 RGUI
    {
        switch (code & 0x07)
        {
        case 0: case 4: return KEY_FIRE;   // CTRL spara
        case 1: case 5: return KEY_RSHIFT; // SHIFT corre
        case 2: case 6: return KEY_LALT;   // ALT strafe
        default: return 0;
        }
    }
    switch (code)
    {
    case 0x28: return KEY_ENTER;
    case 0x29: return KEY_ESCAPE;
    case 0x2A: return KEY_BACKSPACE;
    case 0x2B: return KEY_TAB;
    case 0x2C: return KEY_USE;
    case 0x2D: return KEY_MINUS;
    case 0x2E: return KEY_EQUALS;
    case 0x2F: return '[';
    case 0x30: return ']';
    case 0x31: return '\\';
    case 0x33: return ';';
    case 0x34: return '\'';
    case 0x35: return '`';
    case 0x36: return ',';
    case 0x37: return '.';
    case 0x38: return '/';
    case 0x39: return KEY_CAPSLOCK;
    case 0x44: return KEY_F11;
    case 0x45: return KEY_F12;
    case 0x46: return KEY_PRTSCR;
    case 0x48: return KEY_PAUSE;
    case 0x4F: return KEY_RIGHTARROW;
    case 0x50: return KEY_LEFTARROW;
    case 0x51: return KEY_DOWNARROW;
    case 0x52: return KEY_UPARROW;
    default: break;
    }
    if (code >= 0x04 && code <= 0x1D) return (uint16_t)('a' + code - 0x04);
    if (code >= 0x1E && code <= 0x27)
    {
        static const char digits[] = "1234567890";
        return (uint16_t)digits[code - 0x1E];
    }
    if (code >= 0x3A && code <= 0x43) // F1..F10
        return (uint16_t)(0x80 + 0x3B + (code - 0x3A));
    return 0;
}

// Drena la coda raw (USB+PS/2) nella coda Doom. La pompa PS/2 consuma UN
// byte a chiamata: itera cosi' sequenze E0/F0 arrivano intere. Drena fino
// a coda vuota (cap alto): a 60Hz bastano pochi eventi, ma non bisogna
// mai lasciare indietro un release (tasto incastrato).
static void doom_pump_input(void)
{
    for (int i = 0; i < 128; i++)
    {
        uint16_t ev;
        if (!keyboard_poll_raw(&ev)) break;
        bool pressed = (ev >> 15) & 1u;
        bool usb = (ev >> 14) & 1u;
        bool e0 = (ev >> 13) & 1u;
        uint8_t code = (uint8_t)(ev & 0xFFu);
        uint16_t d = usb ? doom_hid(code) : doom_ps2(e0, code);
        doom_push(pressed, d);
    }
}

// Scarta gli eventi raw precedenti all'avvio: la shell e il desktop usano
// solo il percorso ASCII, quindi i loro press/release resterebbero in coda
// e Doom li vedrebbe come tasti fantasma (o mezzi: press senza release =
// tasto incastrato). Chiamata a start e a stop.
static void doom_flush_raw(void)
{
    uint16_t ev;
    for (int i = 0; i < 512 && keyboard_poll_raw(&ev); i++)
        (void)ev;
}

// ─── doomgeneric API ────────────────────────────────────────────────────────
void DG_Init(void)
{
    doom_key_reset();
    doom_title[0] = '\0';
}

void DG_DrawFrame(void)
{
    if (!DG_ScreenBuffer) return;
    // Solo dentro un frame flwm: fuori (es. tick interno di avvio) il
    // backbuffer non esiste e scriveremmo diretto sullo schermo visibile.
    if (!fb_is_frame_open()) return;
    doom_frames++;
    uint32_t *dst;
    uint32_t sw, sh;
    if (!fb_active_buffer(&dst, &sw, &sh) || !dst) return;
    uint32_t dw = doom_dst_w, dh = doom_dst_h;
    if (!dw || !dh) return;
    // Blit 640x400 scalato all'area contenuto della finestra (fullscreen =
    // upscale), clippato allo schermo. Nearest-neighbor, tutto in C.
    for (uint32_t row = 0; row < dh; row++)
    {
        int32_t dy = doom_dst_y + (int32_t)row;
        if (dy < 0 || (uint32_t)dy >= sh) continue;
        uint32_t sy = row * DOOMGENERIC_RESY / dh;
        uint32_t *srow = DG_ScreenBuffer + (size_t)sy * DOOMGENERIC_RESX;
        uint32_t *drow = dst + (size_t)dy * sw;
        int32_t dx0 = doom_dst_x;
        uint32_t col0 = 0;
        uint32_t n = dw;
        if (dx0 < 0)
        {
            uint32_t skip = (uint32_t)(-dx0);
            if (skip >= n) continue;
            col0 = skip;
            n -= skip;
            dx0 = 0;
        }
        if ((uint32_t)dx0 >= sw) continue;
        if ((uint32_t)dx0 + n > sw) n = sw - (uint32_t)dx0;
        if (!n) continue;
        if (dw == DOOMGENERIC_RESX && dh == DOOMGENERIC_RESY &&
            dx0 >= 0 && col0 == 0 && n == dw)
        {
            memcpy(drow + dx0, srow, (size_t)n * sizeof(uint32_t));
            continue;
        }
        for (uint32_t i = 0; i < n; i++)
        {
            uint32_t sx = (col0 + i) * DOOMGENERIC_RESX / dw;
            drow[dx0 + i] = srow[sx];
        }
    }
}

void DG_SleepMs(uint32_t ms)
{
    if (!ms) return;
    uint64_t target = scheduler_get_ticks() + (uint64_t)ms * 300u / 1000u;
    while (scheduler_get_ticks() < target)
        __asm__ volatile("pause" ::: "memory");
}

uint32_t DG_GetTicksMs(void)
{
    return (uint32_t)(scheduler_get_ticks() * 1000u / 300u);
}

int DG_GetKey(int *pressed, unsigned char *key)
{
    if (doom_q_read == doom_q_write)
        doom_pump_input();
    if (doom_q_read == doom_q_write) return 0;
    uint16_t v = doom_queue[doom_q_read];
    doom_q_read = (doom_q_read + 1) % DOOM_KEYQUEUE_SIZE;
    if (pressed) *pressed = (v >> 8) & 1;
    if (key) *key = (unsigned char)(v & 0xFFu);
    return 1;
}

void DG_SetWindowTitle(const char *title)
{
    if (!title) return;
    unsigned int i = 0;
    while (title[i] && i < sizeof(doom_title) - 1)
    {
        doom_title[i] = title[i];
        i++;
    }
    doom_title[i] = '\0';
}

// ─── Controllo da Python (fireloom.doom_*) ─────────────────────────────────
static bool wad_usable(const char *path)
{
    if (!exfat_available || !global_exfat.mounted || !path || !path[0])
    {
        snprintf(doom_err, sizeof(doom_err), "no-mount");
        return false;
    }
    while (*path == '/') path++;
    if (!*path)
    {
        snprintf(doom_err, sizeof(doom_err), "bad-path");
        return false;
    }
    uint32_t dir = global_exfat.boot.root_dir_cluster;
    char tail[64];
    if (!exfat_resolve_path(&global_exfat, dir, path, &dir, tail, 64) || !tail[0])
    {
        snprintf(doom_err, sizeof(doom_err), "non-trovato");
        return false;
    }
    exfat_file_info_t e;
    if (!exfat_find_in(&global_exfat, dir, tail, &e) || e.is_directory)
    {
        snprintf(doom_err, sizeof(doom_err), "non-trovato");
        return false;
    }
    if (e.size < 1024 || e.size > 64ull * 1024u * 1024u)
    {
        snprintf(doom_err, sizeof(doom_err), "size=%llu",
                 (unsigned long long)e.size);
        return false;
    }
    // Firma IWAD nei primi 4 byte: evita di avviare file corrotti
    // (Doom morirebbe in I_Error = freeze).
    uint8_t magic[4];
    if (exfat_read_file_at(&global_exfat, &e, 0, magic, 4) != 4)
    {
        snprintf(doom_err, sizeof(doom_err), "leggo-magic");
        return false;
    }
    if (magic[0] != 'I' || magic[1] != 'W' ||
        magic[2] != 'A' || magic[3] != 'D')
    {
        snprintf(doom_err, sizeof(doom_err), "no-IWAD");
        return false;
    }
    return true;
}

bool doom_flwm_start(const char *wadpath)
{
    if (doom_running) return true;
    doom_err[0] = '\0';
    if (!wadpath || !wad_usable(wadpath))
    {
        print_str("doom: WAD non usabile: ");
        print_str(wadpath ? wadpath : "(null)");
        print_str(" (");
        print_str(doom_err);
        print_str(")\n");
        return false;
    }
    static char a0[] = "doom";
    static char a1[] = "-iwad";
    static char a2[256];
    unsigned int i = 0;
    while (wadpath[i] && i < sizeof(a2) - 1) { a2[i] = wadpath[i]; i++; }
    a2[i] = '\0';
    char *argv[3];
    argv[0] = a0; argv[1] = a1; argv[2] = a2;
    doom_dst_x = 0;
    doom_dst_y = 0;
    doom_dst_w = DOOMGENERIC_RESX;
    doom_dst_h = DOOMGENERIC_RESY;
    doom_slow_ticks = 0;
    // Avvio MUTO: il motore stampa decine di righe di log (WAD, init...)
    // che finirebbero sul desktop dietro la finestra. Muta il framebuffer
    // PRIMA del Create: niente righe sul desktop. Gli errori veri restano
    // visibili (I_Error smuta da solo + alert del launcher via doom_err).
    // Pulisci gli eventi raw pre-avvio (INVIO della shell/menu): senza
    // flush Doom vedrebbe press/release fantasma o mezzi (tasto incastrato).
    print_fb_mute(true);
    doom_key_reset();
    doom_flush_raw();
    I_ResetAtExit(); // via i nodi atexit della partita precedente (heap)
    doomgeneric_Create(3, argv);
    if (!DG_ScreenBuffer)
    {
        // OOM: il framebuffer Doom non esiste. Fallire qui con alert del
        // launcher invece di dereferenziare NULL al primo tick.
        print_fb_mute(false);
        doom_running = false;
        return false;
    }
    doom_running = true;
    proc_yield(); // la start e' una call C lunga: rinfresca il watchdog
    return true;
}

void doom_flwm_stop(void)
{
    doom_running = false;
    doom_key_reset();
    doom_flush_raw();
    print_fb_mute(false);
}

// Dal motore (I_Quit): il tick corrente finisce, il prossimo ritorna
// false e il launcher chiude la finestra. Niente atexit, niente exit().
void doom_flwm_request_stop(void)
{
    doom_running = false;
}

bool doom_flwm_running(void)
{
    return doom_running;
}

uint32_t doom_flwm_frame(void)
{
    return doom_frames;
}

bool doom_flwm_tick_at(int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    if (!doom_running) return false;
    doom_dst_x = x;
    doom_dst_y = y;
    if (w) doom_dst_w = w;
    if (h) doom_dst_h = h;
    doom_pump_input();
    uint64_t t0 = scheduler_get_ticks();
    doomgeneric_Tick();
    if (scheduler_get_ticks() - t0 > 2u * 300u)
    {
        if (++doom_slow_ticks >= 3)
        {
            snprintf(doom_err, sizeof(doom_err), "non-risponde");
            doom_flwm_stop();
            return false;
        }
    }
    else doom_slow_ticks = 0;
    proc_yield(); // tick potenzialmente lento: rinfresca il watchdog
    return doom_running;
}

// Solo blit dell'ultimo frame (vedi sopra): per il limitatore FPS.
bool doom_flwm_present_at(int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    if (!doom_running) return false;
    doom_dst_x = x;
    doom_dst_y = y;
    if (w) doom_dst_w = w;
    if (h) doom_dst_h = h;
    doom_pump_input(); // code fresche per il prossimo tick vero
    DG_DrawFrame();    // riusa DG_ScreenBuffer: niente buchi a video
    proc_yield();
    return doom_running;
}
