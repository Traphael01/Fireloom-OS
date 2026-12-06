// Fire Loom Syscall Implementation
// Configura MSR STAR/LSTAR/SFMASK e gestisce il dispatcher
#include "syscall.h"
#include "print.h"
#include "keyboard.h"
#include "malloc.h"
#include "string.h"
#include "io.h"

// ─── MSR addresses ────────────────────────────────────────────────────────────
#define MSR_EFER    0xC0000080   // Extended Feature Enable Register
#define MSR_STAR    0xC0000081   // Syscall segment selectors
#define MSR_LSTAR   0xC0000082   // Syscall entry point (64-bit)
#define MSR_SFMASK  0xC0000084   // Syscall flag mask (RFLAGS bits to clear)

static inline void wrmsr(uint32_t msr, uint64_t value)
{
    uint32_t lo = (uint32_t)(value & 0xFFFFFFFF);
    uint32_t hi = (uint32_t)(value >> 32);
    __asm__ volatile("wrmsr" : : "c"(msr), "a"(lo), "d"(hi));
}

static inline uint64_t rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}

// ─── Tick counter (aggiornato dal timer ISR) ──────────────────────────────────
extern volatile uint64_t tick_count;  // definito in scheduler.c... ma è static
// Usiamo un nostro contatore locale per ora
static volatile uint64_t syscall_ticks = 0;

// ─── Syscall entry point in assembly ─────────────────────────────────────────
// Quando userspace esegue `syscall`:
//   CPU salva RIP in RCX, RFLAGS in R11
//   CPU carica RIP da LSTAR (= syscall_entry)
//   CPU non salva RSP — dobbiamo farlo noi
//
// ABI x86-64 syscall:
//   rax = numero syscall
//   rdi = arg0
//   rsi = arg1
//   rdx = arg2
//   ritorno in rax
__asm__(
    ".global syscall_entry\n"
    "syscall_entry:\n"

    // Salva registri caller-saved che potrebbero essere usati da syscall_dispatch
    "push %rbp\n"
    "push %rbx\n"
    "push %r12\n"
    "push %r13\n"
    "push %r14\n"
    "push %r15\n"
    // rcx e r11 sono già stati sovrascritti dalla CPU (RIP e RFLAGS salvati lì)
    // li salviamo comunque per poter fare sysret
    "push %rcx\n"   // RIP da ripristinare con sysret
    "push %r11\n"   // RFLAGS da ripristinare con sysret

    // Chiama il dispatcher C:
    // syscall_dispatch(num=rax, arg0=rdi, arg1=rsi, arg2=rdx)
    // ABI: rdi=primo arg, rsi=secondo, rdx=terzo, rcx=quarto
    // Ma rcx è già occupato dalla CPU... usiamo r10 per il quarto arg se serve
    // Per ora: spostiamo rax in rdi come primo arg, e shiftiamo gli altri
    "mov %rax, %rdi\n"    // num
    // arg0 era in rdi — ora è perso! Dobbiamo salvarlo prima
    // FIX: salviamo rdi prima di sovrascriverlo
    // Riorganizziamo:
    //   rdi -> r8 (arg0 temporaneo)
    //   rax -> rdi (num)
    //   r8  -> rsi (arg0)
    //   rsi -> rdx (arg1) -- ma rdx è già arg2!
    // Più semplice: passare tutto via stack o usare registri scratch
    // Usiamo r8,r9,r10 come scratch:
    "mov %rdi, %r8\n"     // salva arg0
    "mov %rsi, %r9\n"     // salva arg1
    "mov %rdx, %r10\n"    // salva arg2
    "mov %rax, %rdi\n"    // num -> rdi (1° param C)
    "mov %r8,  %rsi\n"    // arg0 -> rsi (2° param C)
    "mov %r9,  %rdx\n"    // arg1 -> rdx (3° param C)
    "mov %r10, %rcx\n"    // arg2 -> rcx (4° param C)
    "call syscall_dispatch\n"
    // rax ora contiene il valore di ritorno

    // Ripristina
    "pop %r11\n"
    "pop %rcx\n"
    "pop %r15\n"
    "pop %r14\n"
    "pop %r13\n"
    "pop %r12\n"
    "pop %rbx\n"
    "pop %rbp\n"

    // Torna a userspace
    "sysretq\n"
);
extern void syscall_entry(void);

// ─── syscall_init ─────────────────────────────────────────────────────────────
void syscall_init(void)
{
    // 1. Abilita syscall/sysret nell'EFER (bit SCE = 0)
    uint64_t efer = rdmsr(MSR_EFER);
    efer |= (1 << 0); // SCE bit
    wrmsr(MSR_EFER, efer);

    // 2. STAR: configura i segment selectors
    // bits 63:48 = sysret CS/SS (userspace, non usati per ora)
    // bits 47:32 = syscall CS/SS (kernel)
    // Il kernel usa CS = 0x08 (GDT entry 1 = code), SS = 0x10 (GDT entry 2 = data)
    // STAR[47:32] = kernel CS → 0x08
    // Quando CPU fa syscall, carica CS = STAR[47:32], SS = STAR[47:32]+8
    uint64_t star = 0;
    star |= ((uint64_t)0x08 << 32);   // kernel CS
    star |= ((uint64_t)0x13 << 48);   // userspace CS (per sysret, non usato ora)
    wrmsr(MSR_STAR, star);

    // 3. LSTAR: entry point della syscall
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);

    // 4. SFMASK: maschera i flag da pulire all'entrata
    // Pulisce IF (interrupt flag) = bit 9 → disabilita interrupt durante syscall
    wrmsr(MSR_SFMASK, (1 << 9));
}

// ─── syscall_dispatch ─────────────────────────────────────────────────────────
int64_t syscall_dispatch(uint64_t num, uint64_t arg0, uint64_t arg1, uint64_t arg2)
{
    switch (num)
    {
        // SYS_WRITE: scrive una stringa a schermo
        // arg0 = ptr alla stringa, arg1 = lunghezza (0 = auto con strlen)
        case SYS_WRITE:
        {
            const char *str = (const char *)arg0;
            if (!str) return SYS_EINVAL;
            size_t len = arg1 ? (size_t)arg1 : strlen(str);
            for (size_t i = 0; i < len; i++)
                print_char(str[i]);
            return (int64_t)len;
        }

        // SYS_READ: legge un carattere dalla tastiera
        // arg0 = ptr buffer, arg1 = max bytes
        case SYS_READ:
        {
            char *buf = (char *)arg0;
            size_t max = (size_t)arg1;
            if (!buf || max == 0) return SYS_EINVAL;

            size_t i = 0;
            while (i < max - 1)
            {
                char c = keyboard_getchar();
                print_char(c);
                if (c == '\n') break;
                if (c == '\b') { if (i > 0) i--; continue; }
                buf[i++] = c;
            }
            buf[i] = '\0';
            return (int64_t)i;
        }

        // SYS_EXIT: termina — per ora non fa nulla di speciale
        // (quando avremo processi veri, libererà le risorse)
        case SYS_EXIT:
        {
            // Per ora torna solo al caller con il codice
            // Quando avremo processi, qui faremo process_exit(arg0)
            return (int64_t)arg0;
        }

        // SYS_MALLOC: alloca memoria
        // arg0 = size → ritorna ptr (come uint64_t)
        case SYS_MALLOC:
        {
            if (arg0 == 0) return SYS_EINVAL;
            void *ptr = malloc((size_t)arg0);
            if (!ptr) return SYS_ENOMEM;
            return (int64_t)(uint64_t)ptr;
        }

        // SYS_FREE: libera memoria
        // arg0 = ptr
        case SYS_FREE:
        {
            if (arg0 == 0) return SYS_EINVAL;
            free((void *)arg0);
            return SYS_OK;
        }

        // SYS_GET_TICKS: ritorna il numero di tick dal boot
        case SYS_GET_TICKS:
        {
            return (int64_t)syscall_ticks;
        }

        // SYS_CLEAR: pulisce lo schermo
        case SYS_CLEAR:
        {
            print_clear();
            return SYS_OK;
        }

        // SYS_SET_COLOR: imposta colore testo
        // arg0 = foreground, arg1 = background
        case SYS_SET_COLOR:
        {
            print_set_color((uint8_t)arg0, (uint8_t)arg1);
            return SYS_OK;
        }

        default:
            return SYS_ENOSYS;
    }
}
