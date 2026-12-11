OUTPUT_FORMAT(elf64-littleriscv)
ENTRY(_start)

SECTIONS
{
    .text 0x1000000 :
    {
        *(.text .text.*)
        . = ALIGN(4096);
    }

    .data :
    {
        *(.data .data.*)
        . = ALIGN(4096);
    }

    .rodata :
    {
        *(.rodata .rodata.*)
        . = ALIGN(4096);
    }

    .sdata :
    {
        __global_pointer$ = . + 0x800;
        *(.sdata .sdata.*)
        . = ALIGN(4096);
    }

    .bss :
    {
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4096);
    }

    /DISCARD/ :
    {
        *(.eh_frame)
        *(.eh_frame_hdr)
        *(.comment)
        *(.note .note.*)
        *(.riscv.attributes)
    }
}
