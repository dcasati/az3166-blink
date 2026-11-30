/* SPDX-License-Identifier: Apache-2.0
 * Adapted from NuttX boards/arm/stm32f4/nucleo-f412zg/scripts/f412zg.ld.
 * Preserve vendor boot sectors, the legacy settings sector, and boot RAM.
 */
MEMORY
{
  flash (rx) : ORIGIN = 0x0800c000, LENGTH = 0xb4000
  sram (rwx) : ORIGIN = 0x20000200, LENGTH = 0x3fe00
}
OUTPUT_ARCH(arm)
EXTERN(_vectors)
ENTRY(_stext)
SECTIONS
{
  .text : {
    _stext = ABSOLUTE(.);
    KEEP(*(.vectors))
    *(.text .text.* .fixup .gnu.warning)
    *(.rodata .rodata.* .gnu.linkonce.t.* .gnu.linkonce.r.*)
    *(.glue_7 .glue_7t .got .gcc_except_table)
    *(.wlan_nvram_image .wlan_firmware_image)
    _etext = ABSOLUTE(.);
  } > flash
  .init_section (READONLY) : {
    _sinit = ABSOLUTE(.);
    KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) SORT_BY_INIT_PRIORITY(.ctors.*)))
    KEEP(*(.init_array EXCLUDE_FILE(*crtbegin.o *crtbegin?.o *crtend.o *crtend?.o) .ctors))
    _einit = ABSOLUTE(.);
  } > flash
  .ARM.extab : { *(.ARM.extab*) } > flash
  __exidx_start = ABSOLUTE(.);
  .ARM.exidx : { *(.ARM.exidx*) } > flash
  __exidx_end = ABSOLUTE(.);
  .tdata : {
    _stdata = ABSOLUTE(.);
    *(.tdata .tdata.* .gnu.linkonce.td.*)
    _etdata = ABSOLUTE(.);
  } > flash
  .tbss : {
    _stbss = ABSOLUTE(.);
    *(.tbss .tbss.* .gnu.linkonce.tb.* .tcommon)
    _etbss = ABSOLUTE(.);
  } > flash
  _eronly = ABSOLUTE(.);
  .data : {
    _sdata = ABSOLUTE(.);
    *(.data .data.* .gnu.linkonce.d.*)
    CONSTRUCTORS
    . = ALIGN(4);
    _edata = ABSOLUTE(.);
  } > sram AT > flash
  .bss : {
    _sbss = ABSOLUTE(.);
    *(.bss .bss.* .gnu.linkonce.b.*)
    *(COMMON)
    . = ALIGN(8);
    _ebss = ABSOLUTE(.);
  } > sram
}
