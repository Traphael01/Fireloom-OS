// Fire Loom sw3d v0 - rasterizer software (CPU): contesti con pixel
// buffer, clear, triangolo piatto, present nel backbuffer flwm.
// Passo 1 della roadmap grafica (poi: 3D con depth, FSR1, modesetting).
#pragma once

#include <stdint.h>
#include <stdbool.h>

// id contesto o -1. Dimensioni in pixel, cap 640x480.
int  sw3d_create(int w, int h);
void sw3d_destroy(int id);
// r,g,b 0..255.
void sw3d_clear(int id, uint8_t r, uint8_t g, uint8_t b);
// Triangolo piatto, colore 0x00RRGGBB, coordinate pixel (clippato).
void sw3d_tri(int id, int x0, int y0, int x1, int y1, int x2, int y2,
              uint32_t color);
// Pulisce il depth buffer (default lontano: 0x7FFFFFFF).
void sw3d_clear_depth(int id, int32_t depth);
// Triangolo 3D con z-test (z minore = piu' vicino).
void sw3d_tri3(int id, int x0, int y0, int32_t z0,
               int x1, int y1, int32_t z1,
               int x2, int y2, int32_t z2, uint32_t color);
// Blit 1:1 del buffer in (sx,sy) schermo, solo dentro frame flwm aperto.
void sw3d_present(int id, int sx, int sy);
bool sw3d_valid(int id);
// Puntatore diretto ai pixel (per FSR): False se id non valido.
bool sw3d_pixels(int id, uint32_t **px, int *w, int *h);
