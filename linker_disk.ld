OUTPUT_FORMAT(binary)
ENTRY(disk_start)
SECTIONS
{
    . = 0x100000;
    .text : { *(.text.entry) *(.text) }
    .rodata : { *(.rodata) }
    .data : { *(.data) }
    .bss  : { *(.bss) }
}
