// Fire Loom PIC (Programmable Interrupt Controller)
#pragma once

#include <stdint.h>
#include "io.h"

#define PIC1_COMMAND 0x20
#define PIC1_DATA    0x21
#define PIC2_COMMAND 0xA0
#define PIC2_DATA    0xA1
#define PIC_EOI      0x20

// Small delay needed between PIC writes
static inline void io_wait(void)
{
    outb(0x80, 0); // write to unused port = ~1us delay
}

void pic_init(void);
void pic_send_eoi(uint8_t irq);
void pic_enable_irq(uint8_t irq);
void pic_disable_irq(uint8_t irq);
