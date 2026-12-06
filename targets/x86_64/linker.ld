ENTRY(start)

SECTIONS
{
	. = 1M;

	.boot :
	{
		KEEP(*(.multiboot_header))
	}

	.text :
	{
		*(.text .text.*)
	}

	.rodata :
	{
		*(.rodata .rodata.*)
		*(.eh_frame .eh_frame.*)
	}

	.data :
	{
		*(.data)
	}

	.bss :
	{
		*(.bss .bss.*)
		*(COMMON)
	}

	. = ALIGN(4096);
	__kernel_end = .;
}
