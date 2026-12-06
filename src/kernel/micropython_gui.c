#ifndef HAVE_MICROPY
#define HAVE_MICROPY 0
#endif

#if HAVE_MICROPY

#include <stdint.h>
#include "framebuffer.h"
#include "intel_display_sync.h"
#include "keyboard.h"
#include "mouse.h"
#include "malloc.h"
#include "scheduler.h"
#include "python.h"
#include "ata.h"
#include "disk.h"
#include "exfat.h"
#include "doom_flwm.h"
#include "power.h"
#include "string.h"
#include "sysinfo.h"
#include "sw3d.h"
#include "fsr1.h"
#include "bga.h"
#include "paging.h"
#include "libc/stdio.h"
#include "py/obj.h"
#include "py/runtime.h"

#define GUI_CURSOR_WIDTH 8
#define GUI_CURSOR_HEIGHT 12

static const uint8_t gui_cursor_rows[GUI_CURSOR_HEIGHT] = {
    0x01, 0x03, 0x07, 0x0F, 0x1F, 0x3F,
    0x7F, 0xFF, 0x7C, 0x38, 0x38, 0x30,
};
static uint32_t gui_cursor_saved[GUI_CURSOR_HEIGHT][GUI_CURSOR_WIDTH];
static int32_t gui_cursor_x, gui_cursor_y;
static bool gui_cursor_visible;
static bool gui_cursor_position_initialized;
static int32_t gui_last_mouse_x, gui_last_mouse_y;
static bool gui_last_mouse_valid;
static int32_t gui_mouse_event_x, gui_mouse_event_y;
static uint8_t gui_mouse_event_buttons;
static bool gui_mouse_event_pending;
static uint32_t *gui_frame_buffer;
static size_t gui_frame_capacity;
// True da quando uno script prende lo schermo (begin_frame riuscito).
// Serve a python_run_file per ripristinare la console solo se serve.
static bool gui_screen_taken;

bool gui_screen_was_taken(void) { return gui_screen_taken; }
void gui_screen_release(void) { gui_screen_taken = false; }

static void gui_cursor_hide_internal(void);
static void gui_cursor_show_internal(int32_t x, int32_t y);

static mp_obj_t gui_begin_frame_impl(bool full_repaint)
{
    size_t width = fb_width(), height = fb_height();
    if (!width || !height || height > SIZE_MAX / width) return mp_const_false;
    size_t pixels = width * height;
    if (!gui_frame_buffer || gui_frame_capacity < pixels) {
        uint32_t *new_buffer = malloc(pixels * sizeof(uint32_t));
        if (!new_buffer) return mp_const_false;
        if (gui_frame_buffer) free(gui_frame_buffer);
        gui_frame_buffer = new_buffer;
        gui_frame_capacity = pixels;
    }
    bool opened = full_repaint
        ? fb_begin_frame_full(gui_frame_buffer, gui_frame_capacity)
        : fb_begin_frame(gui_frame_buffer, gui_frame_capacity);
    if (!opened)
        return mp_const_false;
    gui_screen_taken = true;
    if (full_repaint) {
        // The old pointer remains on the visible framebuffer until present;
        // the complete new frame replaces it. Do not restore stale saved pixels
        // into the fresh backbuffer.
        gui_cursor_visible = false;
    } else {
        // Preserve-mode frames include the old pointer in their screen copy.
        gui_cursor_hide_internal();
    }
    return mp_const_true;
}
static mp_obj_t gui_begin_frame(void) { return gui_begin_frame_impl(false); }
static MP_DEFINE_CONST_FUN_OBJ_0(gui_begin_frame_obj, gui_begin_frame);
static mp_obj_t gui_begin_frame_full(void) { return gui_begin_frame_impl(true); }
static MP_DEFINE_CONST_FUN_OBJ_0(gui_begin_frame_full_obj, gui_begin_frame_full);

static mp_obj_t gui_present_frame(void)
{
    proc_yield();

    // Componi SEMPRE il cursore nel backbuffer (RAM) prima di presentare il frame:
    // sia con page flip hardware che con shadow dirty-span + WC, il display vede
    // un solo aggiornamento atomico sincronizzato col vblank, zero flash e zero scie.
    if (fb_is_frame_open()) {
        if (gui_last_mouse_valid && fb_width() && fb_height()) {
            gui_cursor_show_internal(gui_last_mouse_x, gui_last_mouse_y);
        } else if (!gui_cursor_visible && fb_width() && fb_height()) {
            int32_t cx = gui_cursor_position_initialized
                ? gui_cursor_x : (int32_t)fb_width() / 2;
            int32_t cy = gui_cursor_position_initialized
                ? gui_cursor_y : (int32_t)fb_height() / 2;
            gui_cursor_show_internal(cx, cy);
        }
        fb_present_frame();
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_present_frame_obj, gui_present_frame);

static uint32_t gui_cursor_read_pixel(int32_t x, int32_t y)
{
    if (x < 0 || y < 0) return 0;
    return fb_get_pixel((uint32_t)x, (uint32_t)y);
}

static void gui_cursor_hide_internal(void)
{
    if (gui_cursor_visible) {
        for (int32_t y = 0; y < GUI_CURSOR_HEIGHT; ++y)
            for (int32_t x = 0; x < GUI_CURSOR_WIDTH; ++x)
                fb_put_pixel((uint32_t)(gui_cursor_x + x),
                             (uint32_t)(gui_cursor_y + y),
                             gui_cursor_saved[y][x]);
        gui_cursor_visible = false;
    }
}

static mp_obj_t gui_cursor_hide(void)
{
    gui_cursor_hide_internal();
    // Quit esplicito (fine mainloop): invalida l'ultima posizione cosi'
    // present_frame non ridisegna il cursore dopo la chiusura della GUI.
    // Durante i redraw a 30Hz invece begin_frame usa hide_internal che
    // conserva last_mouse e il cursore resta visibile.
    gui_last_mouse_valid = false;
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_cursor_hide_obj, gui_cursor_hide);

static void gui_cursor_show_internal(int32_t x, int32_t y)
{
    gui_cursor_x = x;
    gui_cursor_y = y;
    gui_cursor_position_initialized = true;
    gui_last_mouse_x = x;
    gui_last_mouse_y = y;
    gui_last_mouse_valid = true;
    for (int32_t row = 0; row < GUI_CURSOR_HEIGHT; ++row) {
        for (int32_t col = 0; col < GUI_CURSOR_WIDTH; ++col) {
            gui_cursor_saved[row][col] = gui_cursor_read_pixel(x + col, y + row);
        }
    }

    for (int32_t row = 0; row < GUI_CURSOR_HEIGHT; ++row) {
        uint8_t bits = gui_cursor_rows[row];
        for (int32_t col = 0; col < GUI_CURSOR_WIDTH; ++col) {
            if (!(bits & (1u << col))) continue;
            bool edge = col == 0 || col + 1 == GUI_CURSOR_WIDTH ||
                        !(bits & (1u << (col - 1))) ||
                        !(bits & (1u << (col + 1))) || row == 0 ||
                        !(gui_cursor_rows[row - 1] & (1u << col)) ||
                        row + 1 == GUI_CURSOR_HEIGHT ||
                        !(gui_cursor_rows[row + 1] & (1u << col));
            int32_t px = x + col, py = y + row;
            if (px >= 0 && py >= 0 && px < (int32_t)fb.width &&
                py < (int32_t)fb.height)
                fb_put_pixel((uint32_t)px, (uint32_t)py,
                             edge ? 0x000000 : 0xFFFFFF);
        }
    }
    gui_cursor_visible = true;
}

static mp_obj_t gui_cursor_show(mp_obj_t x_obj, mp_obj_t y_obj)
{
    gui_cursor_show_internal(mp_obj_get_int(x_obj), mp_obj_get_int(y_obj));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_cursor_show_obj, gui_cursor_show);

// Move the pointer directly on the active framebuffer as soon as a mouse
// report arrives. Full TkLoom frames still redraw it through redraw().
static void gui_cursor_move(int32_t x, int32_t y)
{
    // Con page flip, il movimento aggiorna solo la posizione desiderata. Il
    // cursore verrà composto nel backbuffer al prossimo present_frame, mai
    // sopra il buffer che il monitor sta scansionando.
    if (intel_display_flip_active()) {
        gui_last_mouse_x = x;
        gui_last_mouse_y = y;
        gui_last_mouse_valid = true;
        gui_cursor_position_initialized = true;
        return;
    }
    if (gui_cursor_visible && gui_cursor_x == x && gui_cursor_y == y) return;
    gui_cursor_hide_internal();
    gui_cursor_show_internal(x, y);
}

static uint32_t color_arg(mp_obj_t obj)
{
    return (uint32_t)mp_obj_get_int(obj) & 0x00FFFFFF;
}

static uint8_t alpha_arg(size_t n, const mp_obj_t *args, size_t index)
{
    return n > index ? (uint8_t)MP_OBJ_SMALL_INT_VALUE(args[index]) : 255;
}

static mp_obj_t gui_size(void)
{
    mp_obj_t size[2] = {
        MP_OBJ_NEW_SMALL_INT(fb_width()),
        MP_OBJ_NEW_SMALL_INT(fb_height()),
    };
    return mp_obj_new_tuple(2, size);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_size_obj, gui_size);

static mp_obj_t gui_clear(size_t n, const mp_obj_t *args)
{
    uint32_t color = n ? color_arg(args[0]) : 0xFFFFFF;
    uint8_t alpha = alpha_arg(n, args, 1);
    if (alpha == 255) fb_clear(color);
    else for (uint32_t y = 0; y < fb_height(); ++y)
        for (uint32_t x = 0; x < fb_width(); ++x)
            fb_put_pixel_alpha(x, y, color, alpha);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_clear_obj, 0, 2, gui_clear);

static mp_obj_t gui_fill_rect(size_t n, const mp_obj_t *args)
{
    int x = mp_obj_get_int(args[0]), y = mp_obj_get_int(args[1]);
    int w = mp_obj_get_int(args[2]), h = mp_obj_get_int(args[3]);
    uint32_t color = color_arg(args[4]);
    uint8_t alpha = alpha_arg(n, args, 5);
    if (w > 0 && h > 0) {
        if (alpha == 255 && x >= 0 && y >= 0)
            fb_fill_rect(x, y, w, h, color);
        else
            for (int py = y; py < y + h; ++py)
                for (int px = x; px < x + w; ++px)
                    if (px >= 0 && py >= 0)
                        fb_put_pixel_alpha(px, py, color, alpha);
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_fill_rect_obj, 5, 6, gui_fill_rect);

static mp_obj_t gui_outline_rect(size_t n, const mp_obj_t *args)
{
    int x = mp_obj_get_int(args[0]), y = mp_obj_get_int(args[1]);
    int w = mp_obj_get_int(args[2]), h = mp_obj_get_int(args[3]);
    uint32_t color = color_arg(args[4]);
    uint8_t alpha = alpha_arg(n, args, 5);
    if (w > 0 && h > 0) {
        for (int px = x; px < x + w; ++px) {
            fb_put_pixel_alpha(px, y, color, alpha);
            fb_put_pixel_alpha(px, y + h - 1, color, alpha);
        }
        for (int py = y; py < y + h; ++py) {
            fb_put_pixel_alpha(x, py, color, alpha);
            fb_put_pixel_alpha(x + w - 1, py, color, alpha);
        }
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_outline_rect_obj, 5, 6, gui_outline_rect);

static mp_obj_t gui_round_rect(size_t n, const mp_obj_t *args)
{
    // Rettangolo pieno arrotondato (tema Breeze): x,y,w,h,r,color[,alpha].
    int x = mp_obj_get_int(args[0]), y = mp_obj_get_int(args[1]);
    int w = mp_obj_get_int(args[2]), h = mp_obj_get_int(args[3]);
    int r = mp_obj_get_int(args[4]);
    uint32_t color = color_arg(args[5]);
    uint8_t alpha = alpha_arg(n, args, 6);
    fb_round_rect(x, y, w, h, r, color, alpha);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_round_rect_obj, 6, 7, gui_round_rect);

static mp_obj_t gui_vgradient(size_t n, const mp_obj_t *args)
{
    // Sfumatura verticale opaca c1->c2 (wallpaper, titlebar, bottoni).
    (void)n;
    fb_vgradient(mp_obj_get_int(args[0]), mp_obj_get_int(args[1]),
                 mp_obj_get_int(args[2]), mp_obj_get_int(args[3]),
                 color_arg(args[4]), color_arg(args[5]));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_vgradient_obj, 6, 6, gui_vgradient);

static mp_obj_t gui_vgradient_round(size_t n, const mp_obj_t *args)
{
    // Gradiente verticale con angoli tondi: x,y,w,h,r,c1,c2[,top_only].
    (void)n;
    fb_vgradient_round(mp_obj_get_int(args[0]), mp_obj_get_int(args[1]),
                       mp_obj_get_int(args[2]), mp_obj_get_int(args[3]),
                       mp_obj_get_int(args[4]), color_arg(args[5]),
                       color_arg(args[6]),
                       n > 7 ? mp_obj_get_int(args[7]) : 0);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_vgradient_round_obj, 7, 8, gui_vgradient_round);

static mp_obj_t gui_line(size_t n, const mp_obj_t *args)
{
    int x0 = mp_obj_get_int(args[0]), y0 = mp_obj_get_int(args[1]);
    int x1 = mp_obj_get_int(args[2]), y1 = mp_obj_get_int(args[3]);
    uint32_t color = color_arg(args[4]);
    int width = n > 5 ? mp_obj_get_int(args[5]) : 1;
    uint8_t alpha = alpha_arg(n, args, 6);
    int dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = y1 >= y0 ? y0 - y1 : y1 - y0;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int radius = width > 1 ? width / 2 : 0;
    for (;;) {
        for (int oy = -radius; oy <= radius; ++oy)
            for (int ox = -radius; ox <= radius; ++ox)
                fb_put_pixel_alpha(x0 + ox, y0 + oy, color, alpha);
        if (x0 == x1 && y0 == y1) break;
        int twice = 2 * err;
        if (twice >= dy) { err += dy; x0 += sx; }
        if (twice <= dx) { err += dx; y0 += sy; }
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_line_obj, 5, 7, gui_line);

static mp_obj_t gui_ellipse(size_t n, const mp_obj_t *args)
{
    int x0 = mp_obj_get_int(args[0]), y0 = mp_obj_get_int(args[1]);
    int x1 = mp_obj_get_int(args[2]), y1 = mp_obj_get_int(args[3]);
    bool has_fill = args[4] != mp_const_none;
    bool has_outline = args[5] != mp_const_none;
    uint32_t fill = has_fill ? color_arg(args[4]) : 0;
    uint32_t outline = has_outline ? color_arg(args[5]) : 0;
    int width = mp_obj_get_int(args[6]);
    uint8_t fill_alpha = (uint8_t)mp_obj_get_int(args[7]);
    uint8_t outline_alpha = n > 8 ? (uint8_t)mp_obj_get_int(args[8]) : fill_alpha;
    int64_t cx2 = (int64_t)x0 + x1, cy2 = (int64_t)y0 + y1;
    int64_t rx = x1 > x0 ? x1 - x0 : x0 - x1;
    int64_t ry = y1 > y0 ? y1 - y0 : y0 - y1;
    if (!rx || !ry) return mp_const_none;
    // Pixel-center ellipse equation avoids floating point in the kernel.
    for (int y = y0 < y1 ? y0 : y1; y <= (y0 > y1 ? y0 : y1); ++y) {
        for (int x = x0 < x1 ? x0 : x1; x <= (x0 > x1 ? x0 : x1); ++x) {
            int64_t ax = 2 * (int64_t)x - cx2, ay = 2 * (int64_t)y - cy2;
            int64_t lhs = ax * ax * ry * ry + ay * ay * rx * rx;
            int64_t rhs = rx * rx * ry * ry;
            if (lhs <= rhs) {
                bool edge = width > 0 && lhs >= rhs - (int64_t)width * 4 * (rx + ry) * (rx + ry);
                if (has_fill && (!has_outline || !edge)) fb_put_pixel_alpha(x, y, fill, fill_alpha);
                if (has_outline && edge) fb_put_pixel_alpha(x, y, outline, outline_alpha);
            }
        }
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_ellipse_obj, 8, 9, gui_ellipse);

static mp_obj_t gui_text(size_t n, const mp_obj_t *args)
{
    int x = mp_obj_get_int(args[0]), y = mp_obj_get_int(args[1]);
    size_t len;
    const char *text = mp_obj_str_get_data(args[2], &len);
    uint32_t color = n > 3 ? color_arg(args[3]) : 0;
    uint8_t alpha = alpha_arg(n, args, 4);
    int start_x = x;
    for (size_t i = 0; i < len; ++i) {
        char c = text[i];
        if (c == '\n') { y += 16; x = start_x; }
        else { fb_put_char_alpha(x, y, c, color, alpha); x += 8; }
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_text_obj, 3, 5, gui_text);

static mp_obj_t gui_poll_key(void)
{
    // Mai bloccante: se non c'e' un tasto valido ritorna None subito.
    // Prima poll_key bloccava su shift/frecce (keyboard_getchar attendeva
    // il byte successivo) e il mainloop non raggiungeva mai poll_mouse/idle,
    // quindi il mouse si muoveva solo premendo un tasto.
    proc_yield(); // pompa input = l'app e' viva
    char key;
    if (!keyboard_poll_char(&key)) return mp_const_none;
    return mp_obj_new_str(&key, 1);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_poll_key_obj, gui_poll_key);

static mp_obj_t gui_poll_mouse(void)
{
    proc_yield();
    if (!gui_mouse_event_pending) return mp_const_none;
    int32_t x = gui_mouse_event_x, y = gui_mouse_event_y;
    uint8_t buttons = gui_mouse_event_buttons;
    gui_mouse_event_pending = false;
    mp_obj_t event[3] = {
        mp_obj_new_int(x), mp_obj_new_int(y), MP_OBJ_NEW_SMALL_INT(buttons),
    };
    return mp_obj_new_tuple(3, event);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_poll_mouse_obj, gui_poll_mouse);

static mp_obj_t gui_disks(void)
{
    // [(indice, modello, settori, is_cdrom), ...] solo per unita' presenti.
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (int i = 0; i < ATA_MAX_DRIVES; i++)
    {
        ata_drive_t *d = ata_get_drive_at(i);
        if (!d || !d->present) continue;
        const char *model = d->model[0] ? d->model : "(sconosciuto)";
        mp_obj_t item[4] = {
            MP_OBJ_NEW_SMALL_INT(i),
            mp_obj_new_str(model, strlen(model)),
            mp_obj_new_int_from_ull(d->sectors),
            d->is_cdrom ? mp_const_true : mp_const_false,
        };
        mp_obj_list_append(list, mp_obj_new_tuple(4, item));
    }
    return list;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_disks_obj, gui_disks);

static mp_obj_t gui_disk_info(mp_obj_t idx_obj)
{
    // (kind, label, settori) — kind: "empty"/"exfat"/"mbr"/"unknown".
    int idx = mp_obj_get_int(idx_obj);
    disk_probe_t p;
    if (!disk_probe(idx, &p) || !p.present)
        return mp_const_none;
    const char *kind = disk_kind_str(p.kind);
    const char *label = p.label[0] ? p.label : "";
    mp_obj_t item[3] = {
        mp_obj_new_str(kind, strlen(kind)),
        mp_obj_new_str(label, strlen(label)),
        mp_obj_new_int_from_ull(p.sectors),
    };
    return mp_obj_new_tuple(3, item);
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_disk_info_obj, gui_disk_info);

static mp_obj_t gui_disk_is_system(mp_obj_t idx_obj)
{
    return disk_is_system(mp_obj_get_int(idx_obj))
        ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_disk_is_system_obj, gui_disk_is_system);

static mp_obj_t gui_disk_is_system_partition(mp_obj_t idx_obj,
                                              mp_obj_t part_obj)
{
    return disk_is_system_partition(mp_obj_get_int(idx_obj),
                                    mp_obj_get_int(part_obj))
        ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_disk_is_system_partition_obj,
                                 gui_disk_is_system_partition);

static mp_obj_t gui_partitions(mp_obj_t idx_obj)
{
    int idx = mp_obj_get_int(idx_obj);
    int count = disk_partition_count(idx);
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (int n = 1; n <= count; ++n)
    {
        disk_partition_t p;
        if (!disk_partition_info(idx, n, &p)) continue;
        mp_obj_t item[7] = {
            mp_obj_new_int_from_ull(p.number),
            mp_obj_new_int_from_ull(p.first_sector),
            mp_obj_new_int_from_ull(p.sector_count),
            MP_OBJ_NEW_SMALL_INT(p.mbr_type),
            mp_obj_new_str(disk_fs_str(p.filesystem),
                           strlen(disk_fs_str(p.filesystem))),
            p.gpt ? mp_const_true : mp_const_false,
            p.logical ? mp_const_true : mp_const_false,
        };
        mp_obj_list_append(list, mp_obj_new_tuple(7, item));
    }
    return list;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_partitions_obj, gui_partitions);

static mp_obj_t gui_create_partition(mp_obj_t idx_obj, mp_obj_t size_obj)
{
    bool ok = disk_create_partition_mbr(mp_obj_get_int(idx_obj),
                                        mp_obj_get_int(size_obj));
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_create_partition_obj, gui_create_partition);

static mp_obj_t gui_delete_partition(mp_obj_t idx_obj, mp_obj_t part_obj)
{
    bool ok = disk_delete_partition_mbr(mp_obj_get_int(idx_obj),
                                        mp_obj_get_int(part_obj));
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_delete_partition_obj, gui_delete_partition);

static mp_obj_t gui_format_partition(mp_obj_t idx_obj, mp_obj_t part_obj,
                                     mp_obj_t label_obj)
{
    size_t len;
    const char *label = mp_obj_str_get_data(label_obj, &len);
    char safe_label[16];
    size_t n = len < sizeof(safe_label) - 1 ? len : sizeof(safe_label) - 1;
    memcpy(safe_label, label, n);
    safe_label[n] = '\0';
    bool ok = disk_format_partition_exfat(mp_obj_get_int(idx_obj),
                                          mp_obj_get_int(part_obj), safe_label);
    // Le routine disco sono sincrone e possono restare in C per piu' del
    // budget del watchdog. Rinnova il battito prima di tornare al bytecode:
    // altrimenti il primo branch successivo le classifica come hang (110).
    proc_yield();
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_3(gui_format_partition_obj, gui_format_partition);

static mp_obj_t gui_install_tree_partition(mp_obj_t idx_obj, mp_obj_t part_obj,
                                           mp_obj_t user_obj)
{
    size_t len;
    const char *user = mp_obj_str_get_data(user_obj, &len);
    char name[16];
    size_t n = len < sizeof(name) - 1 ? len : sizeof(name) - 1;
    memcpy(name, user, n);
    name[n] = '\0';
    bool ok = disk_install_tree_partition(mp_obj_get_int(idx_obj),
                                          mp_obj_get_int(part_obj), name);
    proc_yield();
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_3(gui_install_tree_partition_obj,
                                 gui_install_tree_partition);

static mp_obj_t gui_install_efi_bootloader(mp_obj_t idx_obj, mp_obj_t part_obj,
                                           mp_obj_t first_obj)
{
    bool ok = disk_install_efi_bootloader(mp_obj_get_int(idx_obj),
                                          mp_obj_get_int(part_obj),
                                          mp_obj_is_true(first_obj));
    proc_yield();
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_3(gui_install_efi_bootloader_obj,
                                 gui_install_efi_bootloader);

static mp_obj_t gui_efi_boot_available(mp_obj_t idx_obj, mp_obj_t part_obj)
{
    return disk_efi_boot_available(mp_obj_get_int(idx_obj),
                                   mp_obj_get_int(part_obj))
        ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_efi_boot_available_obj,
                                 gui_efi_boot_available);

static mp_obj_t gui_format_disk(mp_obj_t idx_obj, mp_obj_t label_obj)
{
    int idx = mp_obj_get_int(idx_obj);
    size_t len;
    const char *label = mp_obj_str_get_data(label_obj, &len);
    char lab[16];
    size_t n = len < 15 ? len : 15;
    memcpy(lab, label, n);
    lab[n] = '\0';
    bool ok = disk_format(idx, lab);
    proc_yield();
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_format_disk_obj, gui_format_disk);

static mp_obj_t gui_install_tree(mp_obj_t idx_obj, mp_obj_t user_obj)
{
    int idx = mp_obj_get_int(idx_obj);
    size_t len;
    const char *user = mp_obj_str_get_data(user_obj, &len);
    char name[16];
    size_t n = len < 15 ? len : 15;
    memcpy(name, user, n);
    name[n] = '\0';
    bool ok = disk_install_tree(idx, name);
    proc_yield();
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_install_tree_obj, gui_install_tree);

static mp_obj_t gui_install_error(void)
{
    // Ultima fase di disk_install_tree ("copy <nome>", ...). "" se ok/mai.
    const char *s = disk_install_error();
    if (!s) return mp_obj_new_str("", 0);
    return mp_obj_new_str(s, strlen(s));
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_install_error_obj, gui_install_error);

static mp_obj_t gui_reboot(void)
{
    system_reboot();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_reboot_obj, gui_reboot);

static mp_obj_t gui_shutdown(void)
{
    system_shutdown();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_shutdown_obj, gui_shutdown);

static char gui_log_buffer[8192];
static size_t gui_log_length;

static mp_obj_t gui_log(mp_obj_t msg_obj)
{
    // Keep installer diagnostics in RAM. Writing /install.log here used to
    // modify whichever exFAT volume happened to be mounted by the live OS,
    // before the user had even selected an installation target.
    size_t len;
    const char *msg = mp_obj_str_get_data(msg_obj, &len);
    if (len > 400) len = 400;
    size_t available = sizeof(gui_log_buffer) - gui_log_length;
    if (available <= 1) return mp_const_false;
    if (len > available - 1) len = available - 1;
    memcpy(gui_log_buffer + gui_log_length, msg, len);
    gui_log_length += len;
    gui_log_buffer[gui_log_length++] = '\n';
    return mp_const_true;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_log_obj, gui_log);

extern exfat_mount_t global_exfat;
extern bool exfat_available;

static mp_obj_t gui_listdir(mp_obj_t path_obj)
{
    // [(nome, is_dir), ...] nella cartella path del disco di sistema.
    // path assoluto dalla root ("user/x/desktop"); "" o "/" = root.
    // Ritorna None se disco assente o cartella inesistente.
    if (!exfat_available || !global_exfat.mounted) return mp_const_none;
    size_t plen;
    const char *pp = mp_obj_str_get_data(path_obj, &plen);
    if (plen > 200) return mp_const_none;
    char path[208];
    size_t n = plen < 200 ? plen : 200;
    memcpy(path, pp, n);
    path[n] = '\0';
    const char *rel = path;
    while (*rel == '/') rel++;
    uint32_t dir = global_exfat.boot.root_dir_cluster;
    char tail[64];
    if (!exfat_resolve_path(&global_exfat, dir, rel, &dir, tail, 64))
        return mp_const_none;
    if (tail[0])
    {
        exfat_file_info_t e;
        if (!exfat_find_in(&global_exfat, dir, tail, &e) || !e.is_directory)
            return mp_const_none;
        dir = e.first_cluster;
    }
    exfat_file_info_t files[64];
    int cnt = exfat_read_dir(&global_exfat, dir, files, 64);
    if (cnt < 0) return mp_const_none;
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (int i = 0; i < cnt; i++)
    {
        mp_obj_t item[2] = {
            mp_obj_new_str(files[i].name, strlen(files[i].name)),
            files[i].is_directory ? mp_const_true : mp_const_false,
        };
        mp_obj_list_append(list, mp_obj_new_tuple(2, item));
    }
    return list;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_listdir_obj, gui_listdir);

// Tetti lettura file da Python.
#define READFILE_STR_MAX (16u * 1024u * 1024u) // readfile intero: max 16MB in una str
#define READ_CHUNK_MAX (1u * 1024u * 1024u)    // readfile_chunk: max 1MB a chiamata
#define READFILE_ABS_MAX (20ull * 1024u * 1024u * 1024u) // mai oltre 20GB

// Risolve un path di sistema in exfat_file_info_t. True se esiste ed e'
// un file (non cartella).
static bool gui_resolve_file(const char *pp, size_t plen, exfat_file_info_t *out)
{
    if (!exfat_available || !global_exfat.mounted) return false;
    if (!pp || !plen || plen > 200 || !out) return false;
    char path[208];
    memcpy(path, pp, plen);
    path[plen] = '\0';
    const char *rel = path;
    while (*rel == '/') rel++;
    if (!*rel) return false;
    uint32_t dir = global_exfat.boot.root_dir_cluster;
    char tail[64];
    if (!exfat_resolve_path(&global_exfat, dir, rel, &dir, tail, 64) || !tail[0])
        return false;
    if (!exfat_find_in(&global_exfat, dir, tail, out) || out->is_directory)
        return false;
    return true;
}

static mp_obj_t gui_wallpaper_bmp(mp_obj_t path_obj, mp_obj_t mode_obj)
{
    // Sfondo da file BMP 24bit (max 16MB): 0=riempi 1=centra 2=affianca.
    // True se applicato. Converti prima: convert foto.jpg -resize
    // 1280x720! sfondo.bmp (solo BMP24 non compresso).
    size_t plen;
    const char *pp = mp_obj_str_get_data(path_obj, &plen);
    exfat_file_info_t e;
    if (!gui_resolve_file(pp, plen, &e)) return mp_const_false;
    if (e.size == 0 || e.size > 16u * 1024u * 1024u) return mp_const_false;
    uint8_t *buf = (uint8_t *)malloc((size_t)e.size);
    if (!buf) return mp_const_false;
    int rd = exfat_read_file(&global_exfat, &e, buf, (uint32_t)e.size);
    bool ok = false;
    if (rd > 0)
        ok = fb_wallpaper_load(buf, (size_t)rd,
                               mp_obj_get_int(mode_obj));
    free(buf);
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_wallpaper_bmp_obj, gui_wallpaper_bmp);

static mp_obj_t gui_wallpaper_clear(void)
{
    fb_wallpaper_clear();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_wallpaper_clear_obj, gui_wallpaper_clear);

static mp_obj_t gui_wallpaper_active(void)
{
    return fb_wallpaper_active() ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_wallpaper_active_obj, gui_wallpaper_active);

static mp_obj_t gui_wallpaper_draw(void)
{
    fb_wallpaper_draw();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_wallpaper_draw_obj, gui_wallpaper_draw);

static mp_obj_t gui_depth(void)
{
    return mp_obj_new_int(fb_bpp());
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_depth_obj, gui_depth);

static mp_obj_t gui_hid_info(void)
{
    // Diagnostica USB: [(vid,pid,protocol,report_size,abs)...] per capire
    // cosa vede il driver (tablet assoluto vs mouse relativo).
    uint16_t vid[8], pid[8];
    uint8_t proto[8], rsize[8], is_abs[8];
    unsigned int n = xhci_hid_info_abs(vid, pid, proto, rsize, is_abs, 8);
    mp_obj_t items[8];
    for (unsigned int i = 0; i < n; i++)
    {
        mp_obj_t f[5] = {
            mp_obj_new_int(vid[i]), mp_obj_new_int(pid[i]),
            mp_obj_new_int(proto[i]), mp_obj_new_int(rsize[i]),
            mp_obj_new_int(is_abs[i]),
        };
        items[i] = mp_obj_new_tuple(5, f);
    }
    return mp_obj_new_tuple(n, items);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_hid_info_obj, gui_hid_info);

static mp_obj_t gui_mouse_dbg(void)
{
    // (x, y, last_dx, last_dy, moving_reports): stato mouse live.
    int32_t x = 0, y = 0;
    int8_t dx = 0, dy = 0;
    uint32_t moving = 0;
    mouse_get_debug_state(&x, &y, &dx, &dy, &moving);
    mp_obj_t f[5] = {
        mp_obj_new_int(x), mp_obj_new_int(y),
        mp_obj_new_int(dx), mp_obj_new_int(dy),
        mp_obj_new_int_from_ull(moving),
    };
    return mp_obj_new_tuple(5, f);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_mouse_dbg_obj, gui_mouse_dbg);

static mp_obj_t gui_mouse_raw(void)
{
    // Byte grezzi dell'ultimo report assoluto: (len, b0..b7).
    uint8_t len = 0, bytes[8] = {0};
    usb_hid_get_last_report(&len, bytes);
    mp_obj_t f[9] = {
        mp_obj_new_int(len),
        mp_obj_new_int(bytes[0]), mp_obj_new_int(bytes[1]),
        mp_obj_new_int(bytes[2]), mp_obj_new_int(bytes[3]),
        mp_obj_new_int(bytes[4]), mp_obj_new_int(bytes[5]),
        mp_obj_new_int(bytes[6]), mp_obj_new_int(bytes[7]),
    };
    return mp_obj_new_tuple(9, f);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_mouse_raw_obj, gui_mouse_raw);

static mp_obj_t gui_hid_seen(void)
{
    // Enum HID: cosa si e' visto e come e' finita (anche i rifiutati).
    uint16_t vid[8], pid[8], replen[8];
    uint8_t sub[8], proto[8], out[8];
    unsigned int n = xhci_hid_seen(vid, pid, sub, proto, replen, out, 8);
    mp_obj_t items[8];
    for (unsigned int i = 0; i < n; i++)
    {
        mp_obj_t f[6] = {
            mp_obj_new_int(vid[i]), mp_obj_new_int(pid[i]),
            mp_obj_new_int(sub[i]), mp_obj_new_int(proto[i]),
            mp_obj_new_int(replen[i]), mp_obj_new_int(out[i]),
        };
        items[i] = mp_obj_new_tuple(6, f);
    }
    return mp_obj_new_tuple(n, items);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_hid_seen_obj, gui_hid_seen);

static mp_obj_t gui_hid_dbg(void)
{
    // Debug ultimo assoluto: (replen, epsz, comp-packed, fail).
    uint16_t replen; uint8_t epsz, fail; uint32_t comp;
    xhci_hid_dbg(&replen, &epsz, &comp, &fail);
    mp_obj_t f[4] = {
        mp_obj_new_int(replen), mp_obj_new_int(epsz),
        mp_obj_new_int(comp), mp_obj_new_int(fail),
    };
    return mp_obj_new_tuple(4, f);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_hid_dbg_obj, gui_hid_dbg);

static mp_obj_t gui_vbe_info(void)
{
    // (trovato, vram_byte, lfb_phys): BGA per cambio risoluzione a caldo.
    uint64_t vram = 0, lfb = 0;
    bool found = bga_detect(&vram, &lfb);
    mp_obj_t info[3] = {
        found ? mp_const_true : mp_const_false,
        mp_obj_new_int_from_ull(vram),
        mp_obj_new_int_from_ull(lfb),
    };
    return mp_obj_new_tuple(3, info);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_vbe_info_obj, gui_vbe_info);

static mp_obj_t gui_set_mode(mp_obj_t w_obj, mp_obj_t h_obj)
{
    // Cambio risoluzione live (BGA): ripunta il framebuffer e rimappa.
    // True se il modo e' attivo. Il re-layout e' compito Python.
    uint32_t w = (uint32_t)mp_obj_get_int(w_obj);
    uint32_t h = (uint32_t)mp_obj_get_int(h_obj);
    uint64_t vram = 0, lfb = 0;
    if (!bga_detect(&vram, &lfb))
        return mp_const_false;
    if (!bga_set_mode(w, h))
        return mp_const_false;
    uint64_t size = (uint64_t)w * 4u * (uint64_t)h;
    if (!paging_is_low(lfb, size))
        paging_map_range(lfb, size);
    if (!fb_set_mode(lfb, w, h, w * 4u, 32))
        return mp_const_false;
    return mp_const_true;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_set_mode_obj, gui_set_mode);

static mp_obj_t gui_readfile(mp_obj_t path_obj)
{
    // File intero come str, per file che ci stanno in una str (<= 16MB)
    // e nella RAM libera meno riserva (4GB quando possibile, 64MB su PC
    // con poca RAM). I file enormi si leggono a pezzi con readfile_chunk
    // o in C con exfat_read_file_at (strada di Doom per il WAD).
    size_t plen;
    const char *pp = mp_obj_str_get_data(path_obj, &plen);
    exfat_file_info_t e;
    if (!gui_resolve_file(pp, plen, &e)) return mp_const_none;
    if (e.size == 0 || e.size > READFILE_STR_MAX) return mp_const_none;
    {
        size_t l_total, l_used, l_free, h_total, h_used, h_free;
        heap_stats(&l_total, &l_used, &l_free);
        bigheap_stats(&h_total, &h_used, &h_free);
        size_t reserve = 4ull * 1024u * 1024u * 1024u;
        size_t free_all = l_free + h_free;
        (void)l_total; (void)h_total; (void)l_used; (void)h_used;
        if (free_all <= reserve)
            reserve = 64u * 1024u * 1024u;
        size_t max_allowed = (free_all > reserve) ? (free_all - reserve) : 0;
        if ((uint64_t)e.size > (uint64_t)max_allowed) return mp_const_none;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)e.size + 1);
    if (!buf) return mp_const_none;
    int rd = exfat_read_file(&global_exfat, &e, buf, (uint32_t)e.size);
    if (rd <= 0) { free(buf); return mp_const_none; }
    mp_obj_t s = mp_obj_new_str((const char *)buf, (size_t)rd);
    free(buf);
    return s;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_readfile_obj, gui_readfile);

static mp_obj_t gui_filesize(mp_obj_t path_obj)
{
    // Dimensione in byte del file (64 bit), o None. Nessun limite: serve
    // per iterare readfile_chunk sui file enormi.
    size_t plen;
    const char *pp = mp_obj_str_get_data(path_obj, &plen);
    exfat_file_info_t e;
    if (!gui_resolve_file(pp, plen, &e)) return mp_const_none;
    return mp_obj_new_int_from_ull(e.size);
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_filesize_obj, gui_filesize);

static mp_obj_t gui_readfile_chunk(mp_obj_t path_obj, mp_obj_t off_obj, mp_obj_t len_obj)
{
    // Un pezzo di file come str (max 1MB a chiamata): per i file enormi
    // si itera da Python con offset crescenti, in RAM sta solo il pezzo.
    // Cosi' un file da 12GB si legge lasciando 4GB liberi al resto.
    size_t plen;
    const char *pp = mp_obj_str_get_data(path_obj, &plen);
    exfat_file_info_t e;
    if (!gui_resolve_file(pp, plen, &e)) return mp_const_none;
    if (e.size == 0 || e.size > READFILE_ABS_MAX) return mp_const_none;
    int64_t off_in = mp_obj_get_int(off_obj);
    int64_t len_in = mp_obj_get_int(len_obj);
    if (off_in < 0 || len_in <= 0) return mp_const_none;
    uint64_t off = (uint64_t)off_in;
    uint64_t len = (uint64_t)len_in;
    if (len > READ_CHUNK_MAX) return mp_const_none;
    if (off >= e.size) return mp_const_none;
    if (off + len > e.size) len = e.size - off;
    uint8_t *buf = (uint8_t *)malloc((size_t)len + 1);
    if (!buf) return mp_const_none;
    uint64_t rd = exfat_read_file_at(&global_exfat, &e, off, buf, len);
    if (rd == 0) { free(buf); return mp_const_none; }
    mp_obj_t s = mp_obj_new_str((const char *)buf, (size_t)rd);
    free(buf);
    return s;
}
static MP_DEFINE_CONST_FUN_OBJ_3(gui_readfile_chunk_obj, gui_readfile_chunk);

static mp_obj_t gui_ram_info(void)
{
    // (bassa_tot, bassa_libera, alta_tot, alta_libera) in byte: quanta RAM
    // il kernel vede davvero, sotto e sopra i 4GB.
    size_t l_total, l_used, l_free, h_total, h_used, h_free;
    heap_stats(&l_total, &l_used, &l_free);
    bigheap_stats(&h_total, &h_used, &h_free);
    (void)l_used; (void)h_used;
    mp_obj_t info[4] = {
        mp_obj_new_int_from_ull(l_total),
        mp_obj_new_int_from_ull(l_free),
        mp_obj_new_int_from_ull(h_total),
        mp_obj_new_int_from_ull(h_free),
    };
    return mp_obj_new_tuple(4, info);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_ram_info_obj, gui_ram_info);

static mp_obj_t gui_doom_start(mp_obj_t path_obj)
{
    // Avvia DOOM dentro flwm col WAD indicato. Il disegno avviene nei
    // tick: il launcher crea la finestra e chiama doom_tick(x, y).
    size_t plen;
    const char *pp = mp_obj_str_get_data(path_obj, &plen);
    if (!plen || plen > 200) return mp_const_false;
    char path[208];
    memcpy(path, pp, plen);
    path[plen] = '\0';
    const char *rel = path;
    while (*rel == '/') rel++;
    if (!*rel) return mp_const_false;
    return doom_flwm_start(rel) ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_doom_start_obj, gui_doom_start);

static mp_obj_t gui_doom_stop(void)
{
    doom_flwm_stop();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_doom_stop_obj, gui_doom_stop);

static mp_obj_t gui_doom_tick(size_t n, const mp_obj_t *args)
{
    // Un frame di gioco + blit scalato in (x, y, w, h). False se non gira.
    // NOTA BENE: VAR_BETWEEN chiama con (n, args), MAI con arg separati:
    // la firma fissa (x,y,w,h) leggeva spazzatura e saltava a caso (#UD).
    (void)n;
    bool ok = doom_flwm_tick_at(mp_obj_get_int(args[0]),
                                mp_obj_get_int(args[1]),
                                (uint32_t)mp_obj_get_int(args[2]),
                                (uint32_t)mp_obj_get_int(args[3]));
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_doom_tick_obj, 4, 4, gui_doom_tick);

static mp_obj_t gui_doom_present(size_t n, const mp_obj_t *args)
{
    // Solo ri-blit dell'ultimo frame, senza avanzare il gioco.
    (void)n;
    bool ok = doom_flwm_present_at(mp_obj_get_int(args[0]),
                                   mp_obj_get_int(args[1]),
                                   (uint32_t)mp_obj_get_int(args[2]),
                                   (uint32_t)mp_obj_get_int(args[3]));
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_doom_present_obj, 4, 4, gui_doom_present);

static mp_obj_t gui_doom_running(void)
{
    return doom_flwm_running() ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_doom_running_obj, gui_doom_running);

static mp_obj_t gui_doom_error(void)
{
    // Motivo dell'ultimo avvio fallito ("" = nessun errore / mai provato).
    const char *s = doom_flwm_error();
    if (!s) return mp_obj_new_str("", 0);
    return mp_obj_new_str(s, strlen(s));
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_doom_error_obj, gui_doom_error);

static mp_obj_t gui_doom_frame(void)
{
    // Frame presentati dal motore (battito per la diagnostica).
    return mp_obj_new_int_from_ull(doom_flwm_frame());
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_doom_frame_obj, gui_doom_frame);

static mp_obj_t gui_proc_begin(mp_obj_t name_obj)
{
    // Registra il programma come processo (PID) e arma il watchdog.
    // Da chiamare prima di eseguire payload .py/.fly, proc_end dopo.
    size_t len;
    const char *nm = mp_obj_str_get_data(name_obj, &len);
    char name[24];
    size_t n = len < 23 ? len : 23;
    memcpy(name, nm, n);
    name[n] = '\0';
    int pid = proc_spawn(name);
    if (pid < 0) return mp_const_none;
    proc_enter(pid);
    return MP_OBJ_NEW_SMALL_INT(pid);
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_proc_begin_obj, gui_proc_begin);

static mp_obj_t gui_proc_end(void)
{
    // Chiude il processo armato (conserva KILLED + motivo per `ps`).
    int pid = proc_current();
    proc_leave();
    if (pid >= 0) proc_exit(pid);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_proc_end_obj, gui_proc_end);

static mp_obj_t gui_proc_reg(mp_obj_t name_obj)
{
    // Registra un nome in tabella senza armare il watchdog (es. mouse).
    size_t len;
    const char *nm = mp_obj_str_get_data(name_obj, &len);
    char name[24];
    size_t n = len < 23 ? len : 23;
    memcpy(name, nm, n);
    name[n] = '\0';
    int pid = proc_spawn(name);
    if (pid < 0) return mp_const_none;
    return MP_OBJ_NEW_SMALL_INT(pid);
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_proc_reg_obj, gui_proc_reg);

static mp_obj_t gui_proc_list(void)
{
    // [(pid, nome, stato, motivo)] dei processi non morti, per il task
    // manager. stato: "run"/"killed"; motivo: ""/"hang"/"user".
    mp_obj_t list = mp_obj_new_list(0, NULL);
    for (int i = 0; i < PROC_MAX; i++)
    {
        uint32_t pid;
        const char *name;
        int state, why;
        if (!proc_info(i, &pid, &name, &state, &why)) continue;
        const char *ss = (state == PROC_RUNNING) ? "run" : "killed";
        const char *ws = "";
        if (state != PROC_RUNNING)
            ws = (why == PROC_KILL_USER) ? "user" : "hang";
        if (!name) name = "";
        mp_obj_t item[4] = {
            mp_obj_new_int_from_ull(pid),
            mp_obj_new_str(name, strlen(name)),
            mp_obj_new_str(ss, strlen(ss)),
            mp_obj_new_str(ws, strlen(ws)),
        };
        mp_obj_list_append(list, mp_obj_new_tuple(4, item));
    }
    return list;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_proc_list_obj, gui_proc_list);

static mp_obj_t gui_proc_kill(mp_obj_t pid_obj)
{
    // Termina un processo: True se registrato (la sua finestra si chiude
    // al prossimo yield). Rifiuta kernel, pid morti e te stesso.
    int pid = (int)mp_obj_get_int(pid_obj);
    return proc_request_kill(pid) ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_proc_kill_obj, gui_proc_kill);

static mp_obj_t gui_proc_enter(mp_obj_t pid_obj)
{
    // Arma il watchdog sul PID dato per una callback. True se armato
    // (RUNNING), False se morto/ucciso/sconosciuto (non eseguire).
    int pid = (int)mp_obj_get_int(pid_obj);
    return proc_enter_existing(pid) ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_proc_enter_obj, gui_proc_enter);

static mp_obj_t gui_proc_leave(void)
{
    // Disarma dopo la callback (torna al processo precedente).
    proc_leave();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_proc_leave_obj, gui_proc_leave);

static mp_obj_t gui_proc_exit(mp_obj_t pid_obj)
{
    // Chiude un PID preciso (finestra chiusa). True se chiuso.
    int pid = (int)mp_obj_get_int(pid_obj);
    return proc_exit_pid(pid) ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_proc_exit_obj, gui_proc_exit);

static mp_obj_t gui_cpu_info(void)
{
    // (nome, core, mhz). mhz 0 = TSC non ancora calibrato.
    char brand[52];
    cpu_brand(brand, sizeof(brand));
    mp_obj_t info[3] = {
        mp_obj_new_str(brand, strlen(brand)),
        MP_OBJ_NEW_SMALL_INT(cpu_cores()),
        MP_OBJ_NEW_SMALL_INT((int)cpu_mhz()),
    };
    return mp_obj_new_tuple(3, info);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_cpu_info_obj, gui_cpu_info);

static mp_obj_t gui_cpu_usage(void)
{
    // % uso CPU dall'ultima chiamata (finestra task manager). None alla
    // prima (serve la baseline).
    int u = cpu_usage_pct();
    if (u < 0) return mp_const_none;
    return MP_OBJ_NEW_SMALL_INT(u);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_cpu_usage_obj, gui_cpu_usage);

static mp_obj_t gui_ticks_us(void)
{
    // Microsecondi da boot (TSC): timer fine per misurare gli FPS.
    return mp_obj_new_int_from_ull(cpu_tsc_us());
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_ticks_us_obj, gui_ticks_us);

static mp_obj_t gui_cpu_temp(void)
{
    // Decimi di grado (451 = 45.1C). None se non leggibile (VM/AMD/senza
    // sensore): niente numeri inventati.
    int c;
    if (!cpu_temp_c(&c)) return mp_const_none;
    return MP_OBJ_NEW_SMALL_INT(c * 10);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_cpu_temp_obj, gui_cpu_temp);

static mp_obj_t gui_disk_usage(void)
{
    // (totale, usati) in byte del disco di sistema. None se non montato.
    uint64_t total, used;
    if (!sysdisk_usage(&total, &used)) return mp_const_none;
    mp_obj_t info[2] = {
        mp_obj_new_int_from_ull(total),
        mp_obj_new_int_from_ull(used),
    };
    return mp_obj_new_tuple(2, info);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_disk_usage_obj, gui_disk_usage);

static mp_obj_t gui_gpu_info(void)
{
    // (nome, vram_byte). vram 0 = BAR non mappato. Uso/temp GPU senza
    // driver non esistono: il task manager mostra n/d (onesto).
    char name[64];
    uint64_t vram = 0;
    if (!gpu_info(name, sizeof(name), &vram)) return mp_const_none;
    mp_obj_t info[2] = {
        mp_obj_new_str(name, strlen(name)),
        mp_obj_new_int_from_ull(vram),
    };
    return mp_obj_new_tuple(2, info);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_gpu_info_obj, gui_gpu_info);

static mp_obj_t gui_display_sync_info(void)
{
    bool active;
    uint32_t pipe, height;
    uint64_t waits, timeouts;
    intel_display_sync_get_status(&active, &pipe, &height, &waits, &timeouts);
    mp_obj_t info[5] = {
        active ? mp_const_true : mp_const_false,
        mp_obj_new_int(pipe), mp_obj_new_int(height),
        mp_obj_new_int_from_ull(waits), mp_obj_new_int_from_ull(timeouts),
    };
    return mp_obj_new_tuple(5, info);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_display_sync_info_obj, gui_display_sync_info);

static mp_obj_t gui_gl_create(mp_obj_t w_obj, mp_obj_t h_obj)
{
    // Contesto sw3d (passo 1 roadmap grafica). id o None.
    int id = sw3d_create((int)mp_obj_get_int(w_obj),
                         (int)mp_obj_get_int(h_obj));
    if (id < 0) return mp_const_none;
    return MP_OBJ_NEW_SMALL_INT(id);
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_gl_create_obj, gui_gl_create);

static mp_obj_t gui_gl_destroy(mp_obj_t id_obj)
{
    sw3d_destroy((int)mp_obj_get_int(id_obj));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_gl_destroy_obj, gui_gl_destroy);

static mp_obj_t gui_gl_clear(size_t n, const mp_obj_t *args)
{
    // (id, r, g, b). VAR_BETWEEN: firma (n, args), mai arg separati.
    (void)n;
    sw3d_clear((int)mp_obj_get_int(args[0]),
               (uint8_t)mp_obj_get_int(args[1]),
               (uint8_t)mp_obj_get_int(args[2]),
               (uint8_t)mp_obj_get_int(args[3]));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_gl_clear_obj, 4, 4, gui_gl_clear);

static mp_obj_t gui_gl_tri(size_t n, const mp_obj_t *args)
{
    // (id, x0,y0, x1,y1, x2,y2, colore 0xRRGGBB).
    (void)n;
    sw3d_tri((int)mp_obj_get_int(args[0]),
             (int)mp_obj_get_int(args[1]), (int)mp_obj_get_int(args[2]),
             (int)mp_obj_get_int(args[3]), (int)mp_obj_get_int(args[4]),
             (int)mp_obj_get_int(args[5]), (int)mp_obj_get_int(args[6]),
             (uint32_t)mp_obj_get_int(args[7]));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_gl_tri_obj, 8, 8, gui_gl_tri);

static mp_obj_t gui_gl_present(size_t n, const mp_obj_t *args)
{
    // (id, schermo_x, schermo_y): blit nel backbuffer flwm.
    (void)n;
    sw3d_present((int)mp_obj_get_int(args[0]),
                 (int)mp_obj_get_int(args[1]),
                 (int)mp_obj_get_int(args[2]));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_gl_present_obj, 3, 3, gui_gl_present);

static mp_obj_t gui_gl_clear_depth(mp_obj_t id_obj)
{
    // Pulisce il depth buffer (lontano). Da chiamare ogni frame 3D.
    sw3d_clear_depth((int)mp_obj_get_int(id_obj), 0x7FFFFFFF);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_gl_clear_depth_obj, gui_gl_clear_depth);

static mp_obj_t gui_gl_tri3(size_t n, const mp_obj_t *args)
{
    // (id, x0,y0,z0, x1,y1,z1, x2,y2,z2, colore). z intero qualunque
    // (minore = piu' vicino): il demo usa il divisore prospettico.
    (void)n;
    sw3d_tri3((int)mp_obj_get_int(args[0]),
              (int)mp_obj_get_int(args[1]), (int)mp_obj_get_int(args[2]),
              (int)mp_obj_get_int(args[3]),
              (int)mp_obj_get_int(args[4]), (int)mp_obj_get_int(args[5]),
              (int)mp_obj_get_int(args[6]),
              (int)mp_obj_get_int(args[7]), (int)mp_obj_get_int(args[8]),
              (int)mp_obj_get_int(args[9]),
              (uint32_t)mp_obj_get_int(args[10]));
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_gl_tri3_obj, 11, 11, gui_gl_tri3);

static mp_obj_t gui_gl_fsr(mp_obj_t src_obj, mp_obj_t dst_obj)
{
    // EASU upscale src->dst. True se fatto.
    bool ok = fsr_easu((int)mp_obj_get_int(src_obj),
                       (int)mp_obj_get_int(dst_obj));
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_gl_fsr_obj, gui_gl_fsr);

static mp_obj_t gui_gl_rcas(size_t n, const mp_obj_t *args)
{
    // (id, sharp decimi di stop, 0 = max). Sharpen in-place.
    (void)n;
    bool ok = fsr_rcas((int)mp_obj_get_int(args[0]),
                       (int)mp_obj_get_int(args[1]));
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(gui_gl_rcas_obj, 2, 2, gui_gl_rcas);

static mp_obj_t gui_gl_bilinear(mp_obj_t src_obj, mp_obj_t dst_obj)
{
    // Bilineare di riferimento per il confronto. True se fatto.
    bool ok = fsr_bilinear((int)mp_obj_get_int(src_obj),
                           (int)mp_obj_get_int(dst_obj));
    return ok ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_gl_bilinear_obj, gui_gl_bilinear);

static mp_obj_t gui_writefile(mp_obj_t path_obj, mp_obj_t data_obj)
{
    // Scrive (sovrascrive) il file path sul disco di sistema. Cap 128KB.
    // True/False, mai eccezioni (le app mostrano alert).
    if (!exfat_available || !global_exfat.mounted) return mp_const_false;
    size_t plen;
    const char *pp = mp_obj_str_get_data(path_obj, &plen);
    if (!plen || plen > 200) return mp_const_false;
    size_t dlen;
    const char *dp = mp_obj_str_get_data(data_obj, &dlen);
    if (dlen > 128u * 1024u) return mp_const_false;
    char path[208];
    memcpy(path, pp, plen);
    path[plen] = '\0';
    const char *rel = path;
    while (*rel == '/') rel++;
    if (!*rel) return mp_const_false;
    uint32_t dir = global_exfat.boot.root_dir_cluster;
    char tail[64];
    if (!exfat_resolve_path(&global_exfat, dir, rel, &dir, tail, 64) || !tail[0])
        return mp_const_false;
    if (!exfat_write_file_in(&global_exfat, dir, tail,
                             (const uint8_t *)dp, (uint32_t)dlen))
        return mp_const_false;
    return mp_const_true;
}
static MP_DEFINE_CONST_FUN_OBJ_2(gui_writefile_obj, gui_writefile);

static mp_obj_t gui_mkdir(mp_obj_t path_obj)
{
    // Crea la cartella path (idempotente: se esiste gia' -> True).
    if (!exfat_available || !global_exfat.mounted) return mp_const_false;
    size_t plen;
    const char *pp = mp_obj_str_get_data(path_obj, &plen);
    if (!plen || plen > 200) return mp_const_false;
    char path[208];
    memcpy(path, pp, plen);
    path[plen] = '\0';
    const char *rel = path;
    while (*rel == '/') rel++;
    if (!*rel) return mp_const_false;
    uint32_t dir = global_exfat.boot.root_dir_cluster;
    char tail[64];
    if (!exfat_resolve_path(&global_exfat, dir, rel, &dir, tail, 64))
        return mp_const_false;
    if (!tail[0]) return mp_const_true; // la cartella stessa esiste
    exfat_file_info_t e;
    if (exfat_find_in(&global_exfat, dir, tail, &e))
        return e.is_directory ? mp_const_true : mp_const_false;
    return exfat_create_dir_in(&global_exfat, dir, tail)
        ? mp_const_true : mp_const_false;
}
static MP_DEFINE_CONST_FUN_OBJ_1(gui_mkdir_obj, gui_mkdir);

static mp_obj_t gui_ticks_ms(void)
{
    return mp_obj_new_int_from_ull(scheduler_get_ticks() * 1000 / 300);
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_ticks_ms_obj, gui_ticks_ms);

static mp_obj_t gui_idle(void)
{
    // C owns mouse polling and pointer rendering. Python only drains the
    // latest input packet to dispatch it to TkLoom widgets.
    // Poll SEMPRE, anche senza tastiera: xhci_poll() dentro mouse_poll()
    // consuma gli event USB e aggiorna il cursore a ogni iterazione.
    proc_yield(); // l'app pompa l'hardware = viva
    int32_t x, y;
    uint8_t buttons;
    if (mouse_poll(&x, &y, &buttons)) {
        gui_cursor_move(x, y);
        gui_last_mouse_x = x;
        gui_last_mouse_y = y;
        gui_last_mouse_valid = true;
        gui_mouse_event_x = x;
        gui_mouse_event_y = y;
        gui_mouse_event_buttons = buttons;
        gui_mouse_event_pending = true;
    } else if (!gui_cursor_visible && fb_width() && fb_height()) {
        int32_t cursor_x = gui_last_mouse_valid ? gui_last_mouse_x :
            (gui_cursor_position_initialized
             ? gui_cursor_x : (int32_t)fb_width() / 2);
        int32_t cursor_y = gui_last_mouse_valid ? gui_last_mouse_y :
            (gui_cursor_position_initialized
             ? gui_cursor_y : (int32_t)fb_height() / 2);
        gui_cursor_show_internal(cursor_x, cursor_y);
    }
    cpu_idle_wait(); // hlt: la CPU dorme davvero (uso CPU reale)
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_0(gui_idle_obj, gui_idle);

static const mp_rom_map_elem_t gui_globals_table[] = {
    { MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_fireloom) },
    { MP_ROM_QSTR(MP_QSTR_size), MP_ROM_PTR(&gui_size_obj) },
    { MP_ROM_QSTR(MP_QSTR_clear), MP_ROM_PTR(&gui_clear_obj) },
    { MP_ROM_QSTR(MP_QSTR_fill_rect), MP_ROM_PTR(&gui_fill_rect_obj) },
    { MP_ROM_QSTR(MP_QSTR_outline_rect), MP_ROM_PTR(&gui_outline_rect_obj) },
    { MP_ROM_QSTR(MP_QSTR_round_rect), MP_ROM_PTR(&gui_round_rect_obj) },
    { MP_ROM_QSTR(MP_QSTR_vgradient), MP_ROM_PTR(&gui_vgradient_obj) },
    { MP_ROM_QSTR(MP_QSTR_vgradient_round), MP_ROM_PTR(&gui_vgradient_round_obj) },
    { MP_ROM_QSTR(MP_QSTR_wallpaper_bmp), MP_ROM_PTR(&gui_wallpaper_bmp_obj) },
    { MP_ROM_QSTR(MP_QSTR_wallpaper_clear), MP_ROM_PTR(&gui_wallpaper_clear_obj) },
    { MP_ROM_QSTR(MP_QSTR_wallpaper_active), MP_ROM_PTR(&gui_wallpaper_active_obj) },
    { MP_ROM_QSTR(MP_QSTR_wallpaper_draw), MP_ROM_PTR(&gui_wallpaper_draw_obj) },
    { MP_ROM_QSTR(MP_QSTR_depth), MP_ROM_PTR(&gui_depth_obj) },
    { MP_ROM_QSTR(MP_QSTR_hid_info), MP_ROM_PTR(&gui_hid_info_obj) },
    { MP_ROM_QSTR(MP_QSTR_mouse_dbg), MP_ROM_PTR(&gui_mouse_dbg_obj) },
    { MP_ROM_QSTR(MP_QSTR_hid_seen), MP_ROM_PTR(&gui_hid_seen_obj) },
    { MP_ROM_QSTR(MP_QSTR_hid_dbg), MP_ROM_PTR(&gui_hid_dbg_obj) },
    { MP_ROM_QSTR(MP_QSTR_mouse_raw), MP_ROM_PTR(&gui_mouse_raw_obj) },
    { MP_ROM_QSTR(MP_QSTR_vbe_info), MP_ROM_PTR(&gui_vbe_info_obj) },
    { MP_ROM_QSTR(MP_QSTR_set_mode), MP_ROM_PTR(&gui_set_mode_obj) },
    { MP_ROM_QSTR(MP_QSTR_line), MP_ROM_PTR(&gui_line_obj) },
    { MP_ROM_QSTR(MP_QSTR_ellipse), MP_ROM_PTR(&gui_ellipse_obj) },
    { MP_ROM_QSTR(MP_QSTR_text), MP_ROM_PTR(&gui_text_obj) },
    { MP_ROM_QSTR(MP_QSTR_begin_frame), MP_ROM_PTR(&gui_begin_frame_obj) },
    { MP_ROM_QSTR(MP_QSTR_begin_frame_full), MP_ROM_PTR(&gui_begin_frame_full_obj) },
    { MP_ROM_QSTR(MP_QSTR_present_frame), MP_ROM_PTR(&gui_present_frame_obj) },
    { MP_ROM_QSTR(MP_QSTR_cursor_hide), MP_ROM_PTR(&gui_cursor_hide_obj) },
    { MP_ROM_QSTR(MP_QSTR_cursor_show), MP_ROM_PTR(&gui_cursor_show_obj) },
    { MP_ROM_QSTR(MP_QSTR_poll_key), MP_ROM_PTR(&gui_poll_key_obj) },
    { MP_ROM_QSTR(MP_QSTR_poll_mouse), MP_ROM_PTR(&gui_poll_mouse_obj) },
    { MP_ROM_QSTR(MP_QSTR_ticks_ms), MP_ROM_PTR(&gui_ticks_ms_obj) },
    { MP_ROM_QSTR(MP_QSTR_idle), MP_ROM_PTR(&gui_idle_obj) },
    { MP_ROM_QSTR(MP_QSTR_disks), MP_ROM_PTR(&gui_disks_obj) },
    { MP_ROM_QSTR(MP_QSTR_disk_info), MP_ROM_PTR(&gui_disk_info_obj) },
    { MP_ROM_QSTR(MP_QSTR_disk_is_system), MP_ROM_PTR(&gui_disk_is_system_obj) },
    { MP_ROM_QSTR(MP_QSTR_disk_is_system_partition), MP_ROM_PTR(&gui_disk_is_system_partition_obj) },
    { MP_ROM_QSTR(MP_QSTR_partitions), MP_ROM_PTR(&gui_partitions_obj) },
    { MP_ROM_QSTR(MP_QSTR_create_partition), MP_ROM_PTR(&gui_create_partition_obj) },
    { MP_ROM_QSTR(MP_QSTR_delete_partition), MP_ROM_PTR(&gui_delete_partition_obj) },
    { MP_ROM_QSTR(MP_QSTR_format_partition), MP_ROM_PTR(&gui_format_partition_obj) },
    { MP_ROM_QSTR(MP_QSTR_install_tree_partition), MP_ROM_PTR(&gui_install_tree_partition_obj) },
    { MP_ROM_QSTR(MP_QSTR_install_efi_bootloader), MP_ROM_PTR(&gui_install_efi_bootloader_obj) },
    { MP_ROM_QSTR(MP_QSTR_efi_boot_available), MP_ROM_PTR(&gui_efi_boot_available_obj) },
    { MP_ROM_QSTR(MP_QSTR_format_disk), MP_ROM_PTR(&gui_format_disk_obj) },
    { MP_ROM_QSTR(MP_QSTR_install_tree), MP_ROM_PTR(&gui_install_tree_obj) },
    { MP_ROM_QSTR(MP_QSTR_install_error), MP_ROM_PTR(&gui_install_error_obj) },
    { MP_ROM_QSTR(MP_QSTR_reboot), MP_ROM_PTR(&gui_reboot_obj) },
    { MP_ROM_QSTR(MP_QSTR_shutdown), MP_ROM_PTR(&gui_shutdown_obj) },
    { MP_ROM_QSTR(MP_QSTR_log), MP_ROM_PTR(&gui_log_obj) },
    { MP_ROM_QSTR(MP_QSTR_listdir), MP_ROM_PTR(&gui_listdir_obj) },
    { MP_ROM_QSTR(MP_QSTR_readfile), MP_ROM_PTR(&gui_readfile_obj) },
    { MP_ROM_QSTR(MP_QSTR_filesize), MP_ROM_PTR(&gui_filesize_obj) },
    { MP_ROM_QSTR(MP_QSTR_readfile_chunk), MP_ROM_PTR(&gui_readfile_chunk_obj) },
    { MP_ROM_QSTR(MP_QSTR_ram_info), MP_ROM_PTR(&gui_ram_info_obj) },
    { MP_ROM_QSTR(MP_QSTR_doom_start), MP_ROM_PTR(&gui_doom_start_obj) },
    { MP_ROM_QSTR(MP_QSTR_doom_stop), MP_ROM_PTR(&gui_doom_stop_obj) },
    { MP_ROM_QSTR(MP_QSTR_doom_tick), MP_ROM_PTR(&gui_doom_tick_obj) },
    { MP_ROM_QSTR(MP_QSTR_doom_present), MP_ROM_PTR(&gui_doom_present_obj) },
    { MP_ROM_QSTR(MP_QSTR_doom_running), MP_ROM_PTR(&gui_doom_running_obj) },
    { MP_ROM_QSTR(MP_QSTR_doom_error), MP_ROM_PTR(&gui_doom_error_obj) },
    { MP_ROM_QSTR(MP_QSTR_doom_frame), MP_ROM_PTR(&gui_doom_frame_obj) },
    { MP_ROM_QSTR(MP_QSTR_proc_begin), MP_ROM_PTR(&gui_proc_begin_obj) },
    { MP_ROM_QSTR(MP_QSTR_proc_end), MP_ROM_PTR(&gui_proc_end_obj) },
    { MP_ROM_QSTR(MP_QSTR_proc_reg), MP_ROM_PTR(&gui_proc_reg_obj) },
    { MP_ROM_QSTR(MP_QSTR_proc_list), MP_ROM_PTR(&gui_proc_list_obj) },
    { MP_ROM_QSTR(MP_QSTR_proc_kill), MP_ROM_PTR(&gui_proc_kill_obj) },
    { MP_ROM_QSTR(MP_QSTR_proc_enter), MP_ROM_PTR(&gui_proc_enter_obj) },
    { MP_ROM_QSTR(MP_QSTR_proc_leave), MP_ROM_PTR(&gui_proc_leave_obj) },
    { MP_ROM_QSTR(MP_QSTR_proc_exit), MP_ROM_PTR(&gui_proc_exit_obj) },
    { MP_ROM_QSTR(MP_QSTR_cpu_info), MP_ROM_PTR(&gui_cpu_info_obj) },
    { MP_ROM_QSTR(MP_QSTR_cpu_usage), MP_ROM_PTR(&gui_cpu_usage_obj) },
    { MP_ROM_QSTR(MP_QSTR_ticks_us), MP_ROM_PTR(&gui_ticks_us_obj) },
    { MP_ROM_QSTR(MP_QSTR_cpu_temp), MP_ROM_PTR(&gui_cpu_temp_obj) },
    { MP_ROM_QSTR(MP_QSTR_disk_usage), MP_ROM_PTR(&gui_disk_usage_obj) },
    { MP_ROM_QSTR(MP_QSTR_gpu_info), MP_ROM_PTR(&gui_gpu_info_obj) },
    { MP_ROM_QSTR(MP_QSTR_display_sync_info), MP_ROM_PTR(&gui_display_sync_info_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_create), MP_ROM_PTR(&gui_gl_create_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_destroy), MP_ROM_PTR(&gui_gl_destroy_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_clear), MP_ROM_PTR(&gui_gl_clear_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_tri), MP_ROM_PTR(&gui_gl_tri_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_present), MP_ROM_PTR(&gui_gl_present_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_clear_depth), MP_ROM_PTR(&gui_gl_clear_depth_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_tri3), MP_ROM_PTR(&gui_gl_tri3_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_fsr), MP_ROM_PTR(&gui_gl_fsr_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_rcas), MP_ROM_PTR(&gui_gl_rcas_obj) },
    { MP_ROM_QSTR(MP_QSTR_gl_bilinear), MP_ROM_PTR(&gui_gl_bilinear_obj) },
    { MP_ROM_QSTR(MP_QSTR_writefile), MP_ROM_PTR(&gui_writefile_obj) },
    { MP_ROM_QSTR(MP_QSTR_mkdir), MP_ROM_PTR(&gui_mkdir_obj) },
};
static MP_DEFINE_CONST_DICT(gui_globals, gui_globals_table);

const mp_obj_module_t mp_module_fireloom = {
    .base = { &mp_type_module },
    .globals = (mp_obj_dict_t *)&gui_globals,
};
MP_REGISTER_MODULE(MP_QSTR_fireloom, mp_module_fireloom);

#endif
