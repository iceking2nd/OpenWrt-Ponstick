/* SPDX-License-Identifier: GPL-2.0+ */
/* Use only a subset of the observed BL2 span. Keep the simulated argument
 * window and both stack allocations outside all loaded and zeroed sections. */
OUTPUT_ARCH(mips)
ENTRY(_start)
MEMORY {
	sram (rwx) : ORIGIN = 0x98055000, LENGTH = 0x1a000
	fault (rw) : ORIGIN = 0x9806f000, LENGTH = 0x1000
	args (rw)  : ORIGIN = 0x98070000, LENGTH = 0x200
	stack (rw) : ORIGIN = 0x98070200, LENGTH = 0x1000
}
SECTIONS {
	.text : {
		KEEP(*(.entry))
		*(.text .text.*)
	} >sram
	.rodata : { *(.rodata .rodata.*) } >sram
	.data : { *(.data .data.* .sdata .sdata.*) } >sram
	__image_end = .;
	.bss (NOLOAD) : {
		. = ALIGN(16);
		__bss_start = .;
		*(.bss .bss.* .sbss .sbss.* COMMON)
		. = ALIGN(16);
		__bss_end = .;
	} >sram
	__fault_guard = ORIGIN(fault);
	__fault_top = ORIGIN(fault) + LENGTH(fault);
	__args_base = ORIGIN(args);
	__args_end = ORIGIN(args) + LENGTH(args);
	__stack_guard = ORIGIN(stack);
	__stack_top = ORIGIN(stack) + LENGTH(stack);
	ASSERT(__bss_end <= __fault_guard, "SPL overlaps exception stack")
	ASSERT(__fault_top <= __args_base && __args_end <= __stack_guard, "argument overlap")
	ASSERT(__stack_top == 0x98071200, "unexpected SRAM stack top")
	ASSERT(_start == ORIGIN(sram), "bad entry")
	/DISCARD/ : { *(.MIPS.abiflags .reginfo .pdr .comment .gnu.attributes .note.*) }
}
