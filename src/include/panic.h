// Fire Loom Panic Handler - RED SCREEN OF DEATH
#pragma once

#include <stdint.h>

// Panic codes
#define PANIC_GENERIC 0x00
#define PANIC_PAGE_FAULT 0x0E
#define PANIC_DIVIDE_BY_ZERO 0x00
#define PANIC_OUT_OF_MEMORY 0x01
#define PANIC_STACK_OVERFLOW 0x02
#define PANIC_ASSERTION_FAILED 0x03

// Trigger kernel panic (does not return)
void kernel_panic(const char *message, uint32_t error_code, uint64_t address);

// Vettore dell'eccezione che ha causato il panic (-1 se panic manuale).
// kernel_panic lo suona in beep all'avvio (0 -> 1 lungo, n -> n corti)
// cosi' il fault e' identificabile anche a schermo nero/cieco.
extern int panic_fault_vector;

// CR2 campionato nell'ISR (valido per Page Fault).
extern uint64_t panic_fault_cr2;

// Assertion with panic
#define ASSERT(condition) \
    if (!(condition)) \
    { \
        kernel_panic("Assertion failed: " #condition, PANIC_ASSERTION_FAILED, 0); \
    }
