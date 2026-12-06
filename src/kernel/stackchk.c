// Stack protector per -fstack-protector-strong (hardening permanente).
// Il guard e' globale (niente TLS/fs nel kernel: -mstack-protector-guard=global).
// Se una funzione sborda un buffer stack, l'epilogo salta qui invece di
// ritornare su indirizzi spazzatura (triple fault muti): mostriamo DOVE.
#include <stdint.h>

uintptr_t __stack_chk_guard = (uintptr_t)0x595E4123u;

static uint8_t emg_stack[4096] __attribute__((aligned(16)));

static void puthex(uint64_t v)
{
    extern void serial_puts(const char *s);
    char out[19];
    static const char h[] = "0123456789ABCDEF";
    out[0] = '0'; out[1] = 'x';
    for (int i = 0; i < 16; i++)
        out[2 + i] = h[(v >> (60 - i * 4)) & 0xF];
    out[18] = '\0';
    serial_puts(out);
}

void __attribute__((noreturn)) __stack_chk_fail(void)
{
    uint64_t retaddr = 0;
    // [rsp] = indirizzo di ritorno nell'epilogo della funzione che ha
    // sbordato (la smash non l'ha ancora consumato): leggilo PRIMA di
    // cambiare stack (lo stack corrente e' inaffidabile).
    __asm__ volatile("movq (%%rsp), %0" : "=r"(retaddr));
    __asm__ volatile("movq %0, %%rsp" ::
                     "r"((uint64_t)(emg_stack + sizeof(emg_stack))) : "memory");
    {
        extern void serial_puts(const char *s);
        extern void print_str(const char *s);
        extern void print_fb_mute(_Bool m);
        serial_puts("\r\nSTACK-SMASH at ");
        puthex(retaddr);
        serial_puts("\r\n");
        print_fb_mute(0);
        print_str("\n[FireLoom] STACK SMASH: buffer oltre lo stack, sistema fermo.\n");
    }
    __asm__ volatile("cli");
    for (;;)
        __asm__ volatile("hlt");
}
