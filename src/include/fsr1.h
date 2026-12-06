// Fire Loom FSR1 - EASU upscale + RCAS sharpen su contesti sw3d.
// Algoritmi AMD FidelityFX SR 1 (MIT, vedi fsr1.c per la licenza).
#pragma once

#include <stdint.h>
#include <stdbool.h>

// EASU: upscale src in dst (dimensioni qualunque). True se fatto.
bool fsr_easu(int src_id, int dst_id);
// RCAS in-place: sharp in decimi di stop (0 = massimo).
bool fsr_rcas(int id, int sharp_tenths);
// Bilineare di riferimento per il confronto demo.
bool fsr_bilinear(int src_id, int dst_id);
