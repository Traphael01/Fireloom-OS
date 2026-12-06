// Fire Loom Paging Helper - identity-map di regioni alte (>4GB)
//
// Il boot mappa solo i primi 4GB. Su PC reali con tanta RAM il firmware
// mette framebuffer GOP e BAR PCI (es. xHCI) sopra i 4GB: toccarli senza
// mapping darebbe page fault -> panic -> triple fault -> reset.
// Questa helper aggiunge pagine da 2MB leggendo il CR3 corrente.
// Sicura da chiamare piu' volte: le voci gia' presenti vengono saltate.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

// Mappa [phys, phys+size) in identity mapping (pagine 2MB, P+RW).
// Se il pool di tabelle si esaurisce, mappa il possibile senza corrompere.
void paging_map_range(uint64_t phys_addr, uint64_t size);

// Mappa [phys, phys+size) in Write-Combining (PAT1=WC) per framebuffer MMIO.
void paging_map_wc(uint64_t phys_addr, uint64_t size);

// True se l'intervallo e' interamente sotto i 4GB (gia' mappato dal boot).
static inline bool paging_is_low(uint64_t phys_addr, uint64_t size)
{
    return size == 0 || (phys_addr + size <= 0x100000000ull);
}
