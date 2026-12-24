/* SPDX-License-Identifier: GPL-2.0-only */
ENTRY(_start)

SECTIONS
{
  . = 0x60000000;
  .literal.start : { *(.literal.start) }

  . = 0x60000180;
  .text.start : { *(.text.start) }

  /* C literal pool sits after the reset stub so the pool can grow
   * without crossing the fixed reset vector at 0x60000000. */
  . = 0x600002c0;
  .literal : { *(.literal .literal.*) }

  . = ALIGN(256);
  .text : { *(.text .text.*) }

  . = ALIGN(16);
  .rodata : { *(.rodata .rodata.*) }

  . = ALIGN(16);
  .data : { *(.data .data.*) *(.sdata .sdata.*) }

  . = ALIGN(16);
  . = ALIGN(4);
  _bss_start = .;
  .bss (NOLOAD) : { *(.bss .bss.*) *(.sbss .sbss.*) *(COMMON) . = ALIGN(4); }
  _bss_end = .;
}
