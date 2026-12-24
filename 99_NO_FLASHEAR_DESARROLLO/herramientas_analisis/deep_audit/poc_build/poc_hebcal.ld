ENTRY(heb_greg_to_hebrew)

MEMORY {
    ROM_EXP (rx) : ORIGIN = 0x88D50000, LENGTH = 64K
}

SECTIONS {
    .text : {
        *(.text*)
        *(.rodata*)
    } > ROM_EXP

    .data : { *(.data*) } > ROM_EXP
    .bss  : { *(.bss*) *(COMMON) } > ROM_EXP

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.extab*)
        *(.ARM.attributes*)
        *(.comment*)
        *(.note*)
    }
}
