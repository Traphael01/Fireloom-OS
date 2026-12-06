; Fire Loom setjmp.asm
; Implementa setjmp/longjmp per x86_64
; 
; Layout jmp_buf (da setjmp.h):
;   offset  0: rbx
;   offset  8: rbp
;   offset 16: r12
;   offset 24: r13
;   offset 32: r14
;   offset 40: r15
;   offset 48: rsp
;   offset 56: rip

section .text

; ─── setjmp(jmp_buf env) → int ────────────────────────────────────────────────
; Salva il contesto corrente in env, ritorna 0
; Chiamata convention x86_64: rdi = env
global setjmp
global _setjmp
global sigsetjmp
setjmp:
_setjmp:
sigsetjmp:
    ; rdi = puntatore a jmp_buf
    mov  [rdi +  0], rbx
    mov  [rdi +  8], rbp
    mov  [rdi + 16], r12
    mov  [rdi + 24], r13
    mov  [rdi + 32], r14
    mov  [rdi + 40], r15

    ; salva rsp: al momento di setjmp, rsp punta alla return address
    ; vogliamo il rsp del chiamante (dopo il return)
    lea  rax, [rsp + 8]
    mov  [rdi + 48], rax

    ; salva rip: il return address è in [rsp]
    mov  rax, [rsp]
    mov  [rdi + 56], rax

    ; ritorna 0
    xor  eax, eax
    ret

; ─── longjmp(jmp_buf env, int val) → noreturn ─────────────────────────────────
; Ripristina il contesto salvato da setjmp e "ritorna" con val
; rdi = env, esi = val
global longjmp
global siglongjmp
longjmp:
siglongjmp:
    ; val non può essere 0 (setjmp lo userebbe come "prima chiamata")
    ; se val == 0, usa 1
    test esi, esi
    jnz  .nonzero
    mov  esi, 1
.nonzero:
    ; ripristina registri callee-saved
    mov  rbx, [rdi +  0]
    mov  rbp, [rdi +  8]
    mov  r12, [rdi + 16]
    mov  r13, [rdi + 24]
    mov  r14, [rdi + 32]
    mov  r15, [rdi + 40]

    ; ripristina rsp
    mov  rsp, [rdi + 48]

    ; ritorna val in rax (come se fosse il return di setjmp)
    mov  eax, esi

    ; salta a rip salvato (che è il return address di setjmp)
    jmp  qword [rdi + 56]

; Dichiara stack non-eseguibile (zittisce il warning ld .note.GNU-stack)
section .note.GNU-stack noalloc noexec nowrite progbits