/* The achievements module (ractl.h): one block in the DSi's WRAM-B from RA_MOD_BASE, its heap
   after it, its stack at the top of the room (RA_LIMIT less RA_STACK_SIZE). */
OUTPUT_FORMAT("elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(_start)

MEMORY { wram : ORIGIN = 0x03750400, LENGTH = 0x03780000 - 0x03750400 }

__stack_top = 0x03780000;
__heap_end  = 0x03780000 - 0x800;

SECTIONS
{
	.text : {
		KEEP(*(.init))
		*(.text .text.* .glue_7 .glue_7t .vfp11_veneer .v4_bx)
		*(.rodata .rodata.*)
		. = ALIGN(4);
	} > wram
	.data : { *(.data .data.*) . = ALIGN(4); } > wram
	.bss (NOLOAD) : {
		__bss_start = .;
		*(.bss .bss.* COMMON)
		. = ALIGN(4);
		__bss_end = .;
	} > wram
	__end = .;
	/DISCARD/ : { *(.ARM.exidx* .ARM.extab* .comment .note*) }
}
