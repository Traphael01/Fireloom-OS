// Fire Loom IDT Implementation
#include "idt.h"
#include "pic.h"
#include "string.h"
#include "panic.h"

struct idt_entry idt[256];
struct idt_ptr idtp;

static inline void idt_load_internal(struct idt_ptr *ptr)
{
    __asm__ volatile("lidt (%0)" : : "r"(ptr) : "memory");
}

void idt_set_gate(uint8_t num, uint64_t handler, uint16_t selector, uint8_t flags)
{
    idt_set_gate_ist(num, handler, selector, flags, 0);
}

void idt_set_gate_ist(uint8_t num, uint64_t handler, uint16_t selector,
                      uint8_t flags, uint8_t ist)
{
    idt[num].base_low  = handler & 0xFFFF;
    idt[num].base_mid  = (handler >> 16) & 0xFFFF;
    idt[num].base_high = (handler >> 32) & 0xFFFFFFFF;
    idt[num].selector  = selector;
    idt[num].ist       = ist & 0x7;
    idt[num].flags     = flags;
    idt[num].reserved  = 0;
}

// ─── Seriale COM1 (polled, zero dipendenze) ────────────────────────────────────
#define COM1 0x3F8
static inline void com_outb(uint16_t port, uint8_t v)
{
    __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(port));
}
static inline uint8_t com_inb(uint16_t port)
{
    uint8_t v;
    __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}
void serial_init(void)
{
    com_outb(COM1 + 1, 0x00);
    com_outb(COM1 + 3, 0x80);
    com_outb(COM1 + 0, 0x03);
    com_outb(COM1 + 1, 0x00);
    com_outb(COM1 + 3, 0x03);
    com_outb(COM1 + 2, 0xC7);
    com_outb(COM1 + 4, 0x0B);
}
void serial_putc(char c)
{
    if (c == '\n')
        serial_putc('\r');
    for (int i = 0; i < 1000000; i++)
        if (com_inb(COM1 + 5) & 0x20)
            break;
    com_outb(COM1, (uint8_t)c);
}
void serial_puts(const char *s)
{
    if (!s) return;
    while (*s) serial_putc(*s++);
}
void serial_puthex(uint64_t v)
{
    static const char h[] = "0123456789ABCDEF";
    serial_puts("0x");
    for (int i = 60; i >= 0; i -= 4)
        serial_putc(h[(v >> i) & 0xF]);
}

// ─── GDT + TSS (stack dedicato al double fault) ─────────────────────────────
// Senza IST, un #DF con RSP rotto non puo' pushare il frame e la CPU fa
// triple fault = reset muto. Con IST1 il #DF gira su stack suo e mostra
// la schermata rossa con il RIP colpevole.
#define DF_STACK_SIZE 16384

static uint8_t df_stack[DF_STACK_SIZE] __attribute__((aligned(16)));

typedef struct __attribute__((packed)) {
    uint32_t reserved0;
    uint64_t rsp[3];
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iomap_base;
} tss_t;

static tss_t df_tss = {0};

// GDT piatta a 64 bit: null, code, data (come il boot) + descrittore TSS.
static uint64_t tss_gdt[7];

struct __attribute__((packed)) gdt_ptr {
    uint16_t limit;
    uint64_t base;
};
static struct gdt_ptr tss_gdt_ptr;

void tss_init(void)
{
    __asm__ volatile("cli");
    df_tss.ist[0] = (uint64_t)(df_stack + DF_STACK_SIZE);
    df_tss.iomap_base = sizeof(tss_t);

    tss_gdt[0] = 0x0000000000000000ull; // null
    tss_gdt[1] = 0x00AF9A000000FFFFull; // code 64 bit (selettore 0x08)
    tss_gdt[2] = 0x00CF92000000FFFFull; // data (selettore 0x10)

    // Descrittore TSS a 16 byte (selettore 0x18): type 0x9, present.
    uint64_t base = (uint64_t)&df_tss;
    uint32_t limit = sizeof(tss_t) - 1;
    uint64_t lo = (uint64_t)(limit & 0xFFFF)
        | ((base & 0xFFFF) << 16)
        | ((uint64_t)0x89 << 40)
        | (((uint64_t)(limit >> 16) & 0xF) << 48)
        | (((base >> 16) & 0xFF) << 56);
    uint64_t hi = ((base >> 32) & 0xFFFFFFFFull);
    tss_gdt[3] = lo;
    tss_gdt[4] = hi;
    tss_gdt[5] = 0;
    tss_gdt[6] = 0;

    tss_gdt_ptr.limit = sizeof(tss_gdt) - 1;
    tss_gdt_ptr.base = (uint64_t)tss_gdt;

    __asm__ volatile(
        "lgdt (%0)\n"
        "mov $0x10, %%ax\n"
        "mov %%ax, %%ds\n"
        "mov %%ax, %%es\n"
        "mov %%ax, %%fs\n"
        "mov %%ax, %%gs\n"
        "mov %%ax, %%ss\n"
        "mov $0x18, %%ax\n"
        "ltr %%ax\n"
        : : "r"(&tss_gdt_ptr) : "rax", "memory");
}

// ─── Exception stubs ──────────────────────────────────────────────────────────
#define EXCEPTION_STUB_NOERR(name, vec) \
    __asm__( \
        ".global " #name "\n" \
        #name ":\n" \
        "push $0\n" \
        "push $" #vec "\n" \
        "jmp exception_common\n" \
    );

#define EXCEPTION_STUB_ERR(name, vec) \
    __asm__( \
        ".global " #name "\n" \
        #name ":\n" \
        "push $" #vec "\n" \
        "jmp exception_common\n" \
    );

__asm__(
    ".global exception_common\n"
    "exception_common:\n"
    "push %rax\n" "push %rbx\n" "push %rcx\n" "push %rdx\n"
    "push %rsi\n" "push %rdi\n" "push %rbp\n"
    "push %r8\n"  "push %r9\n"  "push %r10\n" "push %r11\n"
    "push %r12\n" "push %r13\n" "push %r14\n" "push %r15\n"
    "mov 120(%rsp), %rdi\n"
    "mov 128(%rsp), %rsi\n"
    "mov 136(%rsp), %rdx\n"
    "mov %cr2, %rcx\n"
    "mov %rsp, %r8\n"
    "call exception_handler\n"
    "pop %r15\n" "pop %r14\n" "pop %r13\n" "pop %r12\n"
    "pop %r11\n" "pop %r10\n" "pop %r9\n"  "pop %r8\n"
    "pop %rbp\n" "pop %rdi\n" "pop %rsi\n" "pop %rdx\n"
    "pop %rcx\n" "pop %rbx\n" "pop %rax\n"
    "add $16, %rsp\n"
    "iretq\n"
);

void exception_handler(uint64_t vector, uint64_t error_code, uint64_t rip, uint64_t cr2, uint64_t regs_rsp)
{
    static const char *msgs[] = {
        "Division by Zero", "Debug", "Non-Maskable Interrupt", "Breakpoint",
        "Overflow", "Bound Range Exceeded", "Invalid Opcode", "Device Not Available",
        "Double Fault", "Coprocessor Segment Overrun", "Invalid TSS",
        "Segment Not Present", "Stack Segment Fault", "General Protection Fault",
        "Page Fault", "Reserved", "x87 FPU Error", "Alignment Check",
        "Machine Check", "SIMD Floating-Point Error",
    };
    const char *msg = (vector < 20) ? msgs[vector] : "Unknown Exception";
    panic_fault_vector = (int)vector;
    panic_fault_cr2 = cr2;
    serial_puts("\nEXC vec=");
    serial_puthex(vector);
    serial_puts(" err=");
    serial_puthex(error_code);
    serial_puts(" rip=");
    serial_puthex(rip);
    serial_puts(" cr2=");
    serial_puthex(cr2);
    // Stack del fault: base+160 = RSP salvato dalla CPU, poi return address
    // del chiamante (chi ha fatto la call selvaggia) + parole seguenti.
    {
        uint64_t frsp = *(volatile uint64_t *)(regs_rsp + 160);
        serial_puts(" rsp=");
        serial_puthex(frsp);
        serial_puts(" stk=");
        for (int i = 0; i < 6; i++)
        {
            uint64_t w = 0;
            // leggi solo se sembra kernel (evita altri fault in handler)
            uint64_t a = frsp + (uint64_t)i * 8;
            if (a >= 0x1000ull)
                w = *(volatile uint64_t *)a;
            serial_puthex(w);
            serial_puts(" ");
        }
    }
    serial_puts("\n");
    kernel_panic(msg, (uint32_t)error_code, rip);
}

EXCEPTION_STUB_NOERR(isr0,  0)  EXCEPTION_STUB_NOERR(isr1,  1)
EXCEPTION_STUB_NOERR(isr2,  2)  EXCEPTION_STUB_NOERR(isr3,  3)
EXCEPTION_STUB_NOERR(isr4,  4)  EXCEPTION_STUB_NOERR(isr5,  5)
EXCEPTION_STUB_NOERR(isr6,  6)  EXCEPTION_STUB_NOERR(isr7,  7)
EXCEPTION_STUB_ERR(isr8,    8)   EXCEPTION_STUB_NOERR(isr9,  9)
EXCEPTION_STUB_ERR(isr10,  10)   EXCEPTION_STUB_ERR(isr11,  11)
EXCEPTION_STUB_ERR(isr12,  12)   EXCEPTION_STUB_ERR(isr13,  13)
EXCEPTION_STUB_ERR(isr14,  14)   EXCEPTION_STUB_NOERR(isr15, 15)
EXCEPTION_STUB_NOERR(isr16, 16)  EXCEPTION_STUB_ERR(isr17,  17)
EXCEPTION_STUB_NOERR(isr18, 18)  EXCEPTION_STUB_NOERR(isr19, 19)

extern void isr0(void);  extern void isr1(void);  extern void isr2(void);
extern void isr3(void);  extern void isr4(void);  extern void isr5(void);
extern void isr6(void);  extern void isr7(void);  extern void isr8(void);
extern void isr9(void);  extern void isr10(void); extern void isr11(void);
extern void isr12(void); extern void isr13(void); extern void isr14(void);
extern void isr15(void); extern void isr16(void); extern void isr17(void);
extern void isr18(void); extern void isr19(void);

// Stub per IRQ spurious (vettori 32-47 non gestiti) — solo iretq
__asm__(
    ".global irq_spurious\n"
    "irq_spurious:\n"
    "push %rax\n"
    "movb $0x20, %al\n"
    "outb %al, $0x20\n"   // EOI al master PIC
    "pop %rax\n"
    "iretq\n"
);
extern void irq_spurious(void);

void idt_init(void)
{
    memset(&idt, 0, sizeof(struct idt_entry) * 256);
    idtp.limit = (sizeof(struct idt_entry) * 256) - 1;
    idtp.base  = (uint64_t)&idt;
    idt_load_internal(&idtp);

    // Init PIC — remap IRQ 0-15 a vettori 32-47
    pic_init();

    // Maschera TUTTI gli IRQ — li abilitano singolarmente scheduler e keyboard
    __asm__ volatile("cli");
    uint8_t mask_all = 0xFF;
    // Master PIC: maschera tutto
    __asm__ volatile("outb %0, $0x21" : : "a"(mask_all));
    // Slave PIC: maschera tutto
    __asm__ volatile("outb %0, $0xA1" : : "a"(mask_all));

    // Registra exception handlers (CPU exceptions 0-19)
    idt_set_gate(0,  (uint64_t)isr0,  0x08, 0x8E);
    idt_set_gate(1,  (uint64_t)isr1,  0x08, 0x8E);
    idt_set_gate(2,  (uint64_t)isr2,  0x08, 0x8E);
    idt_set_gate(3,  (uint64_t)isr3,  0x08, 0x8E);
    idt_set_gate(4,  (uint64_t)isr4,  0x08, 0x8E);
    idt_set_gate(5,  (uint64_t)isr5,  0x08, 0x8E);
    idt_set_gate(6,  (uint64_t)isr6,  0x08, 0x8E);
    idt_set_gate(7,  (uint64_t)isr7,  0x08, 0x8E);
    idt_set_gate(8,  (uint64_t)isr8,  0x08, 0x8E);
    idt[8].ist = 1; // double fault su stack dedicato (vedi tss_init)
    idt_set_gate(9,  (uint64_t)isr9,  0x08, 0x8E);
    idt_set_gate(10, (uint64_t)isr10, 0x08, 0x8E);
    idt_set_gate(11, (uint64_t)isr11, 0x08, 0x8E);
    idt_set_gate(12, (uint64_t)isr12, 0x08, 0x8E);
    idt_set_gate(13, (uint64_t)isr13, 0x08, 0x8E);
    idt_set_gate(14, (uint64_t)isr14, 0x08, 0x8E);
    idt_set_gate(15, (uint64_t)isr15, 0x08, 0x8E);
    idt_set_gate(16, (uint64_t)isr16, 0x08, 0x8E);
    idt_set_gate(17, (uint64_t)isr17, 0x08, 0x8E);
    idt_set_gate(18, (uint64_t)isr18, 0x08, 0x8E);
    idt_set_gate(19, (uint64_t)isr19, 0x08, 0x8E);

    // Vettori 32-47: stub spurious per IRQ non gestiti
    for (int i = 32; i < 48; i++)
        idt_set_gate(i, (uint64_t)irq_spurious, 0x08, 0x8E);

    // NON fare sti qui — lo fa scheduler_init dopo aver registrato il timer
}
