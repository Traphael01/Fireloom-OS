section .multiboot_header
header_start:
	; magic number
	dd 0xe85250d6 ; multiboot2
	; architecture
	dd 0 ; protected mode i386
	; header length
	dd header_end - header_start
	; checksum
	dd 0x100000000 - (0xe85250d6 + 0 + (header_end - header_start))

	; framebuffer tag — ask GRUB for a pixel framebuffer
	align 8
	dw 5        ; type = framebuffer
	dw 0        ; flags
	dd 20       ; size
	dd 1280     ; width
	dd 720      ; height
	dd 32       ; depth (bits per pixel)

	; end tag
	align 8
	dw 0
	dw 0
	dd 8
header_end:
