/* mps2-an500: code and data in the SSRAM at 0, the stack alone in the SSRAM at 0x20000000. */
MEMORY
{
  RAM (rwx) : ORIGIN = 0x00000000, LENGTH = 2M
  STACK (rw) : ORIGIN = 0x20000000, LENGTH = 32K
}
ENTRY(Reset)
SECTIONS
{
  .text : { KEEP(*(.isr_vector)) *(.text*) *(.rodata*) *(.init) *(.fini) . = ALIGN(4);
            __preinit_array_start = .; KEEP(*(.preinit_array)) __preinit_array_end = .;
            __init_array_start = .; KEEP(*(SORT(.init_array.*))) KEEP(*(.init_array)) __init_array_end = .;
            __fini_array_start = .; KEEP(*(.fini_array)) __fini_array_end = .; } > RAM
  .ARM.exidx : { *(.ARM.exidx*) } > RAM
  .data : { *(.data*) . = ALIGN(8); } > RAM
  .bss (NOLOAD) : { . = ALIGN(8); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(8); _ebss = .; } > RAM
  /* Where newlib's _sbrk would start a heap: some builds of it link _sbrk in. */
  PROVIDE(end = .);
  .stack (NOLOAD) : { . = ALIGN(8); _stack_bottom = .; . += 32K; _estack = .; } > STACK
}
