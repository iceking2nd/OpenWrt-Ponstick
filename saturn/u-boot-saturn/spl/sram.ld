/* SPDX-License-Identifier: GPL-2.0+ */
/* Conservative subset of the observed BL2 image/stack range. */
OUTPUT_ARCH(mips)
ENTRY(_start)
MEMORY { sram (rwx) : ORIGIN = 0x98055000, LENGTH = 0x1c200 }
SECTIONS {
	.text : {
		KEEP(*(.entry))
		*(.text .text.*)
	} >sram
	.rodata : { *(.rodata .rodata.*) } >sram
	.data : { *(.data .data.* .sdata .sdata.*) } >sram
	.bss (NOLOAD) : {
		. = ALIGN(16);
		__bss_start = .;
		*(.bss .bss.* .sbss .sbss.* COMMON)
		. = ALIGN(16);
		__bss_end = .;
	} >sram
	__stack_top = ORIGIN(sram) + LENGTH(sram);
	__stack_guard = __stack_top - 0x1000;
	__fault_top = __stack_guard;
	ASSERT(__bss_end + 0x800 <= __fault_top, "SPL overlaps exception stack")
	ASSERT(_start == ORIGIN(sram), "bad entry")
	/DISCARD/ : { *(.MIPS.abiflags .reginfo .pdr .comment .gnu.attributes .note.*) }
}
