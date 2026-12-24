OUTPUT_FORMAT("elf32-littlearm")

MEMORY
{
    PAYLOAD (rx) : ORIGIN = 0x88EFA000, LENGTH = 24K
}

SECTIONS
{
    . = 0x88EFA000;

    .text : ALIGN(4)
    {
        *(.text*)
        . = ALIGN(4);
        *(.rodata*)
        . = ALIGN(4);
    } > PAYLOAD

    .ARM.exidx : { *(.ARM.exidx*) } > PAYLOAD
    .ARM.extab : { *(.ARM.extab*) } > PAYLOAD

    .data :
    {
        _data_start = .;
        *(.data*)
        _data_end = .;
    } > PAYLOAD

    .bss :
    {
        _bss_start = .;
        *(.bss*)
        *(COMMON)
        _bss_end = .;
    } > PAYLOAD

    ASSERT(_data_start == _data_end, "ERROR: .data must be empty (0x88EFA000 is ROM-only)")
    ASSERT(_bss_start  == _bss_end,  "ERROR: .bss must be empty (use heap runtime via 0x81912880)")

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.ARM.attributes)
    }
}
