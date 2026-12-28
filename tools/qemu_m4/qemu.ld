/* mps2-an386 (QEMU): everything in the 4 MB SSRAM at 0, stack at the top of 0x20000000 */
MEMORY { RAM0 (rwx) : ORIGIN = 0x00000000, LENGTH = 4M
         RAM1 (rwx) : ORIGIN = 0x20000000, LENGTH = 4M }
ENTRY(reset)
SECTIONS {
  .text : { KEEP(*(.vectors)) *(.text*) *(.rodata*) KEEP(*(.init)) KEEP(*(.fini))
            . = ALIGN(4); __preinit_array_start = .; KEEP(*(.preinit_array)) __preinit_array_end = .;
            __init_array_start = .; KEEP(*(.init_array*)) __init_array_end = .;
            __fini_array_start = .; KEEP(*(.fini_array*)) __fini_array_end = .; } > RAM0
  .ARM.exidx : { *(.ARM.exidx*) } > RAM0
  .data : { . = ALIGN(8); *(.data*) } > RAM0
  .bss (NOLOAD) : { . = ALIGN(8); __bss_start__ = .; *(.bss*) *(COMMON) . = ALIGN(8); __bss_end__ = .; } > RAM0
  . = ALIGN(8); end = .; PROVIDE(_end = .); PROVIDE(__end__ = .); PROVIDE(__heap_limit = ORIGIN(RAM0) + LENGTH(RAM0));
  __stack = ORIGIN(RAM1) + LENGTH(RAM1);
  PROVIDE(__stack_top = __stack);
}
