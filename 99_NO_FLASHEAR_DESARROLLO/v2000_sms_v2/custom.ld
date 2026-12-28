OUTPUT_FORMAT("elf32-littlearm")
ENTRY(sms_v2_cold_boot_init)

MEMORY
{
    PAYLOAD (rx) : ORIGIN = 0x88D24000, LENGTH = 512K
}

SECTIONS
{
    . = 0x88D24000;

    .text : ALIGN(4)
    {
        *(.text*)
        *(.doc.text*)
        *(.pdf.text*)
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

    ASSERT(_data_start == _data_end, "ERROR: .data must be empty (0x88D24000 is ROM-only)")
    ASSERT(_bss_start  == _bss_end,  "ERROR: .bss must be empty (use runtime @ 0x81AD0890)")

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.ARM.attributes)
    }
}
