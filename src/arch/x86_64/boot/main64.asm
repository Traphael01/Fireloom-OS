global long_mode_start
extern kernel_main
extern multiboot_info_ptr

section .text
bits 64
long_mode_start:
    ; set up segment registers
    mov ax, 0x10
    mov ss, ax
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; zero the stack
    mov rsp, stack_top
    xor rbp, rbp

    ; Enable SSE before compiler-generated C code can use XMM instructions.
    mov rax, cr0
    and eax, ~(1 << 2)        ; Clear EM
    or eax, 1 << 1            ; Set MP
    mov cr0, rax
    mov rax, cr4
    or eax, (1 << 9) | (1 << 10) ; OSFXSR and OSXMMEXCPT
    mov cr4, rax

    ; pass multiboot2 info pointer to kernel_main as first argument (rdi)
    xor rdi, rdi
    mov edi, dword [multiboot_info_ptr]
    call kernel_main
.halt:
    hlt
    jmp .halt

section .bss
align 16
stack_bottom:
    ; Lo stack a 4KB traboccava: MicroPython + exFAT in scrittura usano
    ; frame profondi con buffer da 512B (triple fault silenziosi, mai RSOD).
    ; 64KB non bastano: dopo format+install_tree (I/O pesante + interrupt
    ; sullo stesso stack) lo stato MP si corrompe e `install` muore in uscita.
    ; 256KB: margine per Doom dentro Python (shell->run_file->VM->Doom).
    resb 262144
stack_top:
stack_end:
