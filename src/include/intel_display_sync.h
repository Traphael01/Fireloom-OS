#pragma once

#include <stdbool.h>
#include <stdint.h>

// Inizializza la sincronizzazione del present con il blank verticale Intel.
// Non cambia la modalita' video e non scrive nei registri di configurazione.
bool intel_display_sync_init(void);

// Attende il blank verticale del pipe attivo. Ritorna false se il driver
// non e' disponibile o se il contatore non avanza entro il timeout.
bool intel_display_sync_wait_vblank(void);

// Attiva il page flip Intel solo se firmware plane, formato, stride e GGTT
// sono coerenti. Se non e' supportato ritorna false senza cambiare scanout.
bool intel_display_flip_init(void);
bool intel_display_flip_active(void);

// Copia il frame in uno scanout inattivo e arma il flip. Ritorna il buffer
// CPU diventato visibile; NULL significa che il flip non e' disponibile.
uint32_t *intel_display_flip_present(const uint32_t *src, uint32_t src_pitch);

// Diagnostica: (active, pipe_index, height, successful_waits, timeouts).
void intel_display_sync_get_status(bool *active, uint32_t *pipe_index,
                                   uint32_t *height, uint64_t *waits,
                                   uint64_t *timeouts);

