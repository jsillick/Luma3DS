OUTPUT_FORMAT("elf32-littlearm", "elf32-bigarm", "elf32-littlearm")
OUTPUT_ARCH(arm)
ENTRY(run)

/* __run_start__ comes from CMakeLists.txt. */
SECTIONS
{
    . = __run_start__;

    /* .info must follow directly. The others are for starting without nds-bootstrap. */
    .header : { KEEP(*(.header)) KEEP(*(.info)) *(.boot) . = ALIGN(4); }
    .text   : { *(.text*) *(.glue_7*) *(.v4_bx) . = ALIGN(4); }
    .rodata : { *(.rodata*) . = ALIGN(4); }
    .data   : { *(.data*) . = ALIGN(4); }
    __data_end__ = .;
    .bss (NOLOAD) : ALIGN(8) { *(.bss*) *(COMMON) . = ALIGN(8); }
    __run_end__ = .;
    /* nds-bootstrap's cache starts there (dev_CACHE_ADRESS_START_TWLSDK_SMALL). Beyond it, the variables overwrite it
       and the core doesn't start (seen with a debug build). */
    ASSERT(__run_end__ <= 0x0DFE0000, "The core is too big: it must end before 0x0DFE0000 for nds-bootstrap")

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.comment) }
}
