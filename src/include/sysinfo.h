// Fire Loom sysinfo - sonde hardware oneste per il task manager.
// CPUID (nome/core), TSC (MHz, uso via halt), MSR coretemp (solo Intel
// bare-metal: sotto hypervisor le temp sono fuffa -> n/d), PCI (VGA),
// exFAT (uso disco). Niente driver = niente stime inventate.
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

void     cpu_idle_wait(void);  // sti;hlt con conteggio TSC (uso CPU reale)
int      cpu_usage_pct(void);  // 0..100 dall'ultima chiamata, -1 se presto
uint64_t cpu_tsc_us(void);    // microsecondi da boot (timer fine per FPS)
void     cpu_brand(char *out, size_t n); // sempre NUL-terminata
int      cpu_cores(void);      // >= 1 (best effort via CPUID)
uint32_t cpu_mhz(void);        // 0 se TSC non ancora calibrato
bool     cpu_temp_c(int *out_c); // False se non leggibile (VM/AMD/niente DTS)
// vram=0 se la memoria dedicata non e' leggibile senza driver del vendor.
bool     gpu_info(char *name, size_t n, uint64_t *vram); // False se no VGA
bool     sysdisk_usage(uint64_t *total, uint64_t *used); // False se non montato
