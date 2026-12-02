/*
 * ikarosu firmware in Bank 2 of the STM32L072 (archived-docs/20261202/spec/platform.md, "Memory map and section placement").
 * Bank 1 (0x08000000-0x0800FFFF) is PFU's updater and is never part of this image. Nothing goes into the
 * data EEPROM. No heap: every object is static.
 *
 * SPDX-License-Identifier: MIT
 */
ENTRY(Reset_Handler)

MEMORY
{
    BANK2 (rx)  : ORIGIN = 0x08010000, LENGTH = 64K
    RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 20K
}

_estack = ORIGIN(RAM) + LENGTH(RAM);   /* 0x20005000: vector word 0 */
_msp_reserve = 2048;                   /* main stack: at least this much between .bss and the top of RAM */

SECTIONS
{
    /* 48-word vector table at the start of Bank 2: 0x08010000-0x080100BF. */
    .isr_vector ORIGIN(BANK2) :
    {
        KEEP(*(.isr_vector))
    } > BANK2

    .text :
    {
        *(.text .text.*)
        *(.glue_7) *(.glue_7t) *(.vfp11_veneer) *(.v4_bx)
    } > BANK2

    .rodata :
    {
        . = ALIGN(4);
        KEEP(*(.rodata.ikarosu_identity))
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > BANK2

    .ARM.exidx :
    {
        *(.ARM.exidx* .gnu.linkonce.armexidx.*)
    } > BANK2

    /* Initialised data and RAM code, copied by the reset handler (word copies: aligned both ends). */
    .data : ALIGN(4)
    {
        _sdata = .;
        *(.RamFunc) *(.RamFunc.*)
        *(.data .data.*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > BANK2
    _sidata = LOADADDR(.data);

    .bss (NOLOAD) : ALIGN(4)
    {
        _sbss = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > RAM

    /* Not cleared by the reset handler: survives a reset, not a power loss (usb.md 7.5 sub 0x05, the radio
     * record, which checks itself with a magic word and a CRC). Bank 1's own RAM use is unknown: firmware/
     * QUESTIONS.md "radio record 2026-12-01". */
    .noinit (NOLOAD) : ALIGN(4)
    {
        _snoinit = .;
        *(.noinit .noinit.*)
        . = ALIGN(4);
        _enoinit = .;
    } > RAM

    _image_end = LOADADDR(.data) + SIZEOF(.data);

    /DISCARD/ :
    {
        *(.init) *(.fini) *(.init_array*) *(.fini_array*) *(.preinit_array*) *(.ctors) *(.dtors)
    }
}

ASSERT(_image_end <= ORIGIN(BANK2) + LENGTH(BANK2), "image does not fit Bank 2 (64 KiB)")
ASSERT(_enoinit + _msp_reserve <= _estack, "less than 2048 B of RAM left for the main stack")
ASSERT(_snoinit == _ebss, ".noinit must follow .bss")
ASSERT(vector_table == ORIGIN(BANK2), "vector table must be at 0x08010000")
