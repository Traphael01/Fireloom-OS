// Fire Loom sw3d v0 - vedi sw3d.h.
#include "sw3d.h"
#include "framebuffer.h"
#include "malloc.h"
#include "string.h"

#define SW3D_MAX 4
#define SW3D_MAX_W 640
#define SW3D_MAX_H 480

typedef struct {
    bool used;
    int w, h;
    uint32_t *px;
    int32_t *zb; // depth: minore = piu' vicino
} sw3d_ctx_t;

static sw3d_ctx_t ctxs[SW3D_MAX];

bool sw3d_valid(int id)
{
    return id >= 0 && id < SW3D_MAX && ctxs[id].used &&
           ctxs[id].px && ctxs[id].zb;
}

bool sw3d_pixels(int id, uint32_t **px, int *w, int *h)
{
    if (!sw3d_valid(id)) return false;
    if (px) *px = ctxs[id].px;
    if (w) *w = ctxs[id].w;
    if (h) *h = ctxs[id].h;
    return true;
}

int sw3d_create(int w, int h)
{
    if (w <= 0 || h <= 0 || w > SW3D_MAX_W || h > SW3D_MAX_H) return -1;
    for (int i = 0; i < SW3D_MAX; i++)
    {
        if (ctxs[i].used) continue;
        size_t n = (size_t)w * (size_t)h;
        uint32_t *px = malloc(n * sizeof(uint32_t));
        if (!px) return -1;
        int32_t *zb = malloc(n * sizeof(int32_t));
        if (!zb) { free(px); return -1; }
        memset(px, 0, n * sizeof(uint32_t));
        for (size_t k = 0; k < n; k++) zb[k] = 0x7FFFFFFF;
        ctxs[i].used = true;
        ctxs[i].w = w;
        ctxs[i].h = h;
        ctxs[i].px = px;
        ctxs[i].zb = zb;
        return i;
    }
    return -1;
}

void sw3d_destroy(int id)
{
    if (id < 0 || id >= SW3D_MAX || !ctxs[id].used) return;
    free(ctxs[id].px);
    free(ctxs[id].zb);
    ctxs[id].px = NULL;
    ctxs[id].zb = NULL;
    ctxs[id].used = false;
}

void sw3d_clear(int id, uint8_t r, uint8_t g, uint8_t b)
{
    if (!sw3d_valid(id)) return;
    uint32_t c = ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    size_t n = (size_t)ctxs[id].w * (size_t)ctxs[id].h;
    for (size_t i = 0; i < n; i++) ctxs[id].px[i] = c;
}

void sw3d_clear_depth(int id, int32_t depth)
{
    if (!sw3d_valid(id)) return;
    size_t n = (size_t)ctxs[id].w * (size_t)ctxs[id].h;
    for (size_t i = 0; i < n; i++) ctxs[id].zb[i] = depth;
}

static int edge(int ax, int ay, int bx, int by, int x, int y)
{
    return (x - ax) * (by - ay) - (y - ay) * (bx - ax);
}

void sw3d_tri(int id, int x0, int y0, int x1, int y1, int x2, int y2,
              uint32_t color)
{
    sw3d_tri3(id, x0, y0, 0, x1, y1, 0, x2, y2, 0, color);
}

// Triangolo 3D: z intero (minore = piu' vicino), z-test per pixel.
// Interpolazione baricentrica in int64 (sicura fino ai cap).
void sw3d_tri3(int id, int x0, int y0, int32_t z0,
               int x1, int y1, int32_t z1,
               int x2, int y2, int32_t z2, uint32_t color)
{
    if (!sw3d_valid(id)) return;
    int w = ctxs[id].w, h = ctxs[id].h;
    int minx = x0, maxx = x0, miny = y0, maxy = y0;
    if (x1 < minx) minx = x1;
    if (x1 > maxx) maxx = x1;
    if (x2 < minx) minx = x2;
    if (x2 > maxx) maxx = x2;
    if (y1 < miny) miny = y1;
    if (y1 > maxy) maxy = y1;
    if (y2 < miny) miny = y2;
    if (y2 > maxy) maxy = y2;
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= w) maxx = w - 1;
    if (maxy >= h) maxy = h - 1;
    if (minx > maxx || miny > maxy) return;
    int area = edge(x0, y0, x1, y1, x2, y2);
    if (area == 0) return;
    uint32_t c = color & 0xFFFFFFu;
    int64_t iarea = area;
    for (int y = miny; y <= maxy; y++)
    {
        for (int x = minx; x <= maxx; x++)
        {
            int e0 = edge(x1, y1, x2, y2, x, y);
            int e1 = edge(x2, y2, x0, y0, x, y);
            int e2 = edge(x0, y0, x1, y1, x, y);
            if (area > 0)
            {
                if (e0 < 0 || e1 < 0 || e2 < 0) continue;
            }
            else
            {
                if (e0 > 0 || e1 > 0 || e2 > 0) continue;
            }
            int64_t z = ((int64_t)e0 * z0 + (int64_t)e1 * z1 +
                         (int64_t)e2 * z2) / iarea;
            size_t idx = (size_t)y * w + x;
            if ((int32_t)z < ctxs[id].zb[idx])
            {
                ctxs[id].zb[idx] = (int32_t)z;
                ctxs[id].px[idx] = c;
            }
        }
    }
}

void sw3d_present(int id, int sx, int sy)
{
    if (!sw3d_valid(id)) return;
    if (!fb_is_frame_open()) return;
    uint32_t *dst;
    uint32_t sw, sh;
    if (!fb_active_buffer(&dst, &sw, &sh) || !dst) return;
    int w = ctxs[id].w, h = ctxs[id].h;
    for (int row = 0; row < h; row++)
    {
        int dy = sy + row;
        if (dy < 0 || (uint32_t)dy >= sh) continue;
        int dx = sx;
        int col0 = 0, n = w;
        if (dx < 0) { col0 = -dx; n -= col0; dx = 0; if (n <= 0) continue; }
        if ((uint32_t)dx >= sw) continue;
        if ((uint32_t)dx + (uint32_t)n > sw) n = (int)(sw - (uint32_t)dx);
        if (n <= 0) continue;
        memcpy(dst + (size_t)dy * sw + dx,
               ctxs[id].px + (size_t)row * w + col0,
               (size_t)n * sizeof(uint32_t));
    }
}
