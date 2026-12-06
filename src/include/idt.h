// Fire Loom IDT (Interrupt Descriptor Table)
// Handles hardware interrupts (keyboard, timer, etc)
#pragma once

#include <stdint.h>

// IDT entry structure
struct idt_entry
{
    uint16_t base_low;  // Lower 16 bits of handler address
    uint16_t selector;  // Kernel segment selector
    uint8_t ist;        // Interrupt Stack Table offset (0 for now)
    uint8_t flags;      // Type and attributes
    uint16_t base_mid;  // Middle 16 bits of handler address
    uint32_t base_high; // Upper 32 bits of handler address
    uint32_t reserved;  // Always 0
} __attribute__((packed));

// IDT pointer structure
struct idt_ptr
{
    uint16_t limit; // Size of IDT - 1
    uint64_t base;  // Address of first IDT entry
} __attribute__((packed));

// IDT with 256 entries (standard x86-64)
extern struct idt_entry idt[256];
extern struct idt_ptr idtp;

// Initialize IDT
void idt_init(void);

// Set IDT gate (register interrupt handler)
void idt_set_gate(uint8_t num, uint64_t handler, uint16_t selector, uint8_t flags);

// Set IDT gate con IST (per il double fault: stack dedicato, mai reset muti)
void idt_set_gate_ist(uint8_t num, uint64_t handler, uint16_t selector,
                      uint8_t flags, uint8_t ist);

// Inizializza GDT con TSS (IST1 = stack del double fault). Va chiamata
// prima di idt_init: senza, un double fault a stack rotto fa triple reset.
void tss_init(void);

// ─── Seriale COM1 (debug post-mortem: sopravvive al reset su file host) ──────
// Polled, senza heap/stack/interrupt: sicura da chiamare ovunque.
void serial_init(void);
void serial_putc(char c);
void serial_puts(const char *s);
void serial_puthex(uint64_t v);