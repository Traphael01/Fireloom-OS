#pragma once
// Fire Loom setjmp.h — CRITICO per CPython (gestione eccezioni C)

#include <stdint.h>

// Salva: rbx, rbp, r12, r13, r14, r15, rsp, rip + fpu state
typedef struct {
    uint64_t rbx, rbp;
    uint64_t r12, r13, r14, r15;
    uint64_t rsp, rip;
    // x87/SSE state per operazioni float in CPython
    uint32_t mxcsr;
    uint16_t x87cw;
} __fl_jmp_buf_t;

typedef __fl_jmp_buf_t jmp_buf[1];
typedef __fl_jmp_buf_t sigjmp_buf[1];

// Implementate in assembly in setjmp.asm
int  setjmp(jmp_buf env);
void longjmp(jmp_buf env, int val);

// sigsetjmp/siglongjmp — CPython li usa su POSIX
// Su FireLoom non gestiamo segnali reali, quindi sono alias
int  sigsetjmp(sigjmp_buf env, int savemask);
void siglongjmp(sigjmp_buf env, int val);
