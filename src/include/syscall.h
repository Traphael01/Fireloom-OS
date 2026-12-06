// Fire Loom Syscall Interface
// Usato sia dal kernel (dispatcher) che dai programmi futuri
#pragma once

#include <stdint.h>
#include <stddef.h>

// ─── Syscall numbers ──────────────────────────────────────────────────────────
#define SYS_WRITE       0   // write(const char *str, size_t len) -> bytes written
#define SYS_READ        1   // read(char *buf, size_t len) -> bytes read
#define SYS_EXIT        2   // exit(int code) -> no return
#define SYS_MALLOC      3   // malloc(size_t size) -> ptr
#define SYS_FREE        4   // free(void *ptr) -> 0
#define SYS_GET_TICKS   5   // get_ticks() -> uint64_t ticks
#define SYS_CLEAR       6   // clear() -> 0  (clear screen)
#define SYS_SET_COLOR   7   // set_color(uint8_t fg, uint8_t bg) -> 0

#define SYSCALL_COUNT   8

// ─── Return codes ─────────────────────────────────────────────────────────────
#define SYS_OK          0
#define SYS_ERR        -1
#define SYS_ENOSYS     -2   // syscall non implementata
#define SYS_EINVAL     -3   // parametro non valido
#define SYS_ENOMEM     -4   // out of memory

// ─── Kernel: inizializza il syscall layer (MSR STAR/LSTAR/SFMASK) ─────────────
void syscall_init(void);

// ─── Kernel: dispatcher C (chiamato dall'entry point assembly) ────────────────
int64_t syscall_dispatch(uint64_t num, uint64_t arg0, uint64_t arg1, uint64_t arg2);

// ─── Macro per chiamare una syscall da codice kernel/userspace ────────────────
// Quando avremo processi userspace, useranno queste macro con l'istruzione syscall
static inline int64_t sys_call0(uint64_t num)
{
    int64_t ret;
    __asm__ volatile(
        "syscall"
        : "=a"(ret)
        : "0"(num)
        : "rcx", "r11", "memory"
    );
    return ret;
}

static inline int64_t sys_call1(uint64_t num, uint64_t a0)
{
    int64_t ret;
    __asm__ volatile(
        "syscall"
        : "=a"(ret)
        : "0"(num), "D"(a0)
        : "rcx", "r11", "memory"
    );
    return ret;
}

static inline int64_t sys_call2(uint64_t num, uint64_t a0, uint64_t a1)
{
    int64_t ret;
    __asm__ volatile(
        "syscall"
        : "=a"(ret)
        : "0"(num), "D"(a0), "S"(a1)
        : "rcx", "r11", "memory"
    );
    return ret;
}

static inline int64_t sys_call3(uint64_t num, uint64_t a0, uint64_t a1, uint64_t a2)
{
    int64_t ret;
    __asm__ volatile(
        "syscall"
        : "=a"(ret)
        : "0"(num), "D"(a0), "S"(a1), "d"(a2)
        : "rcx", "r11", "memory"
    );
    return ret;
}
