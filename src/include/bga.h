// Driver Bochs Graphics Adapter (estensioni VBE BGA) - cambio
// risoluzione a caldo via porte I/O. Funziona su QEMU (-vga std,
// default) e VirtualBox (VBoxVGA): niente BIOS, niente reboot.
//
// Registri DISPI (porte 0x1CE indice / 0x1CF dati). L'interfaccia BGA non
// espone i timing/Hz effettivi del display. Solo 32bpp (coerente col kernel).
#pragma once

#include <stdint.h>
#include <stdbool.h>

// true se c'e' un BGA; vram_bytes e lfb_phys validi solo se true.
bool bga_detect(uint64_t *vram_bytes, uint64_t *lfb_phys);
// Imposta w*h 32bpp (pitch = w*4). Ritorna false se non supportato
// (BGA assente, dimensioni assurde o oltre la VRAM).
bool bga_set_mode(uint32_t w, uint32_t h);
