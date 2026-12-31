ENTRY(Reset_Handler)
MEMORY { FLASH (rx) : ORIGIN = 0x08000000, LENGTH = 2M
         AXI (rwx)  : ORIGIN = 0x24000000, LENGTH = 512K
         DTCM (rw)  : ORIGIN = 0x20000000, LENGTH = 128K }
SECTIONS {
  .text : { KEEP(*(.vectors)) *(.text*) *(.rodata*) . = ALIGN(8); } > FLASH
  .ARM.exidx : { *(.ARM.exidx*) } > FLASH
  _sidata = LOADADDR(.data);
  .data : { . = ALIGN(4); _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > AXI AT > FLASH
  .bss (NOLOAD) : { . = ALIGN(4); _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > AXI
  .stack (NOLOAD) : { . = ALIGN(8); _stack_low = .; . += 128K; _stack_top = .; } > AXI
  .heap (NOLOAD) : { . = ALIGN(8); _heap = .; . += 200K; } > AXI
  .dtcm (NOLOAD) : { *(.dtcm) } > DTCM
}
