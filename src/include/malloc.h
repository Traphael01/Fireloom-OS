// Fire Loom Memory Allocator
// Simple first-fit heap allocator
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// Initialize heap. Se mb_info (Multiboot2) e' fornito, l'heap viene
// dimensionato sulla RAM davvero disponibile (sicuro su PC reali);
// altrimenti si usa un fallback conservativo.
void heap_init(void *mb_info);

// Allocate memory
void *malloc(size_t size);

// Free memory
void free(void *ptr);

// Reallocate memory
void *realloc(void *ptr, size_t size);

// Allocate zeroed memory
void *calloc(size_t num, size_t size);

// Get heap statistics
void heap_stats(size_t *total, size_t *used, size_t *free_mem);

// --- High heap: RAM sopra i 4GB (mappata via paging, NON DMA-safe) ---
// Inizializza dalle regioni AVAILABLE >= 4GB della memory map Multiboot2.
// Su QEMU/PC con poca RAM resta vuoto (total 0): tutto resta graceful.
// I buffer DMA (xHCI) devono restare su malloc() basso, mai qui.
void bigheap_init(void *mb_info);

// Allocate/free nella RAM alta (per file grossi, heap Python, Doom).
// Ritorna NULL se non c'e' RAM alta o non basta.
void *big_malloc(size_t size);
void big_free(void *ptr);

void bigheap_stats(size_t *total, size_t *used, size_t *free_mem);