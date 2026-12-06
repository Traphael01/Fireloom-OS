// Splash boot FireLoom: logo PNG (convertito in build) + spinner + fade 3s.
#include "splash.h"
#include "framebuffer.h"
#include "scheduler.h"
#include "splash_logo.h"

static int splash_step = 0;
static uint32_t splash_dw = 0, splash_dh = 0;
static uint32_t splash_x0 = 0, splash_y0 = 0;

static void splash_geom(void)
{
    uint32_t sw = fb_width(), sh = fb_height();
    uint32_t dw = SPLASH_W, dh = SPLASH_H;
    uint32_t maxw = sw * 4 / 5, maxh = sh * 3 / 5;
    if (dw > maxw && maxw > 8)
    {
        dh = dh * maxw / dw;
        dw = maxw;
    }
    if (dh > maxh && maxh > 8)
    {
        dw = dw * maxh / dh;
        dh = maxh;
    }
    if (dw < 8) dw = 8;
    if (dh < 8) dh = 8;
    splash_dw = dw;
    splash_dh = dh;
    splash_x0 = (sw > dw) ? (sw - dw) / 2 : 0;
    splash_y0 = (sh > dh) ? (sh - dh) / 2 : 0;
    if (splash_y0 > 30) splash_y0 -= 30; // spazio per lo spinner sotto
}

static void splash_blit(uint8_t alpha)
{
    uint32_t dw = splash_dw, dh = splash_dh;
    if (!dw || !dh) return;
    for (uint32_t dy = 0; dy < dh; dy++)
    {
        uint32_t sy = dy * (uint32_t)SPLASH_H / dh;
        for (uint32_t dx = 0; dx < dw; dx++)
        {
            uint32_t sx = dx * (uint32_t)SPLASH_W / dw;
            size_t o = ((size_t)sy * SPLASH_W + sx) * 3;
            uint32_t c = ((uint32_t)splash_logo[o] << 16) |
                         ((uint32_t)splash_logo[o + 1] << 8) |
                         (uint32_t)splash_logo[o + 2];
            if (alpha == 255)
                fb_put_pixel(splash_x0 + dx, splash_y0 + dy, c);
            else if (alpha)
                fb_put_pixel_alpha(splash_x0 + dx, splash_y0 + dy, c, alpha);
        }
    }
}

static void splash_line(int x0, int y0, int x1, int y1, uint32_t color)
{
    int dx = x1 >= x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = y1 >= y0 ? y0 - y1 : y1 - y0;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;)
    {
        if (x0 >= 0 && y0 >= 0)
            fb_put_pixel((uint32_t)x0, (uint32_t)y0, color);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void splash_show(void)
{
    if (!fb_width() || !fb_height()) return;
    fb_clear(0x000000);
    splash_geom();
    splash_blit(255);
    splash_step = 0;
    splash_spin();
}

void splash_spin(void)
{
    if (!fb_width() || !fb_height()) return;
    if (!splash_dw) splash_geom();
    int cx = (int)(splash_x0 + splash_dw / 2);
    int cy = (int)(splash_y0 + splash_dh + 44);
    if (cy + 24 >= (int)fb_height()) cy = (int)fb_height() - 30;
    fb_fill_rect((uint32_t)(cx - 26), (uint32_t)(cy - 26), 52, 52, 0x000000);
    static const int8_t dir[8][2] = {
        {0, -1}, {1, -1}, {1, 0}, {1, 1},
        {0, 1}, {-1, 1}, {-1, 0}, {-1, -1},
    };
    for (int i = 0; i < 8; i++)
    {
        int hot = ((i + splash_step) % 8 == 0);
        uint32_t c = hot ? 0x3DAEE9 : 0x2A3348; // accento Breeze
        int r0 = hot ? 6 : 10, r1 = 22;
        splash_line(cx + dir[i][0] * r0, cy + dir[i][1] * r0,
                    cx + dir[i][0] * r1, cy + dir[i][1] * r1, c);
    }
    splash_step++;
}

void splash_fade(void)
{
    if (!fb_width() || !fb_height()) return;
    if (!splash_dw) splash_geom();
    // Pulisci titlebar e spinner: resta solo il logo che svanisce.
    fb_fill_rect(0, 0, fb_width(), 40, 0x000000);
    int cx = (int)(splash_x0 + splash_dw / 2);
    int cy = (int)(splash_y0 + splash_dh + 44);
    if (cy + 26 < (int)fb_height())
        fb_fill_rect((uint32_t)(cx - 28), (uint32_t)(cy - 28), 56, 56, 0x000000);
    uint64_t t0 = scheduler_get_ticks();
    uint32_t frames = 0;
    uint32_t slot_done = 0xFFFFFFFFu;
    for (;;)
    {
        uint64_t el = scheduler_get_ticks() - t0; // 300 Hz
        if (el >= 300 || frames > 600) break;
        // Un solo redraw per slot da 60fps: passi regolari, niente scatti.
        uint32_t slot = (uint32_t)(el * 60 / 300);
        if (slot == slot_done)
        {
            __asm__ volatile("pause" ::: "memory");
            continue;
        }
        slot_done = slot;
        // Ricomponi su nero ogni frame: alpha calante esatta.
        fb_fill_rect(splash_x0, splash_y0, splash_dw, splash_dh, 0x000000);
        uint8_t a = (uint8_t)(255 - el * 255 / 300);
        splash_blit(a);
        frames++;
    }
    fb_clear(0x000000);
}
