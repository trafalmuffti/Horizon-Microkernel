OUTPUT_FORMAT(elf64-littleriscv)
ENTRY(_start)

/* QEMU's virt machine loads the kernel image at 2 MiB into RAM
 * (0x80000000) via OpenSBI. The kernel runs in the top Sv39 half,
 * with all of physical memory aliased at _KERNEL_VIRT_BASE + phys,
 * mirroring the i586 port's high-half layout. */
_KERNEL_PHYS_ADDR = 0x80200000;
_KERNEL_VIRT_BASE = 0xFFFFFFC000000000;
_KERNEL_VIRT_ADDR = _KERNEL_VIRT_BASE + _KERNEL_PHYS_ADDR;

SECTIONS
{
    . = _KERNEL_VIRT_ADDR;

    .text : AT( ADDR(.text) - _KERNEL_VIRT_BASE )
    {
        ___skernel = .;

        *(.text.boot)
        *(.text .text.*)

        . = ALIGN(4096);
    }

    .rodata : AT( ADDR(.rodata) - _KERNEL_VIRT_BASE )
    {
        *(.rodata .rodata.*)

        . = ALIGN(4096);
    }

    .data : AT( ADDR(.data) - _KERNEL_VIRT_BASE )
    {
        ___sdata = .;
        *(.data .data.*)
        ___edata = .;

        . = ALIGN(4096);
    }

    /* The single kernel/trap stack. Trap handling is not reentrant
     * (interrupts are off while a trap is serviced), so one stack
     * serves the boot CPU, as the TSS stack does on i586. */
    .kstack : AT( ADDR(.kstack) - _KERNEL_VIRT_BASE )
    {
        . = ALIGN(4096);
        ___skstack = .;
        . += 16384;
        ___kernel_stack = .;
    }

    .bss : AT( ADDR(.bss) - _KERNEL_VIRT_BASE )
    {
        ___sbss = .;
        *(.bss .bss.*)
        *(COMMON)
        ___ebss = .;

        . = ALIGN(4096);
    }

    ___ekernel = .;

    /DISCARD/ :
    {
        *(.eh_frame)
        *(.eh_frame_hdr)
        *(.comment)
        *(.note .note.*)
        *(.riscv.attributes)
    }
}
