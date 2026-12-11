/* Boot stub for the RISC-V port.
 *
 * OpenSBI hands over in S-mode at the kernel's load address
 * (0x80200000 on QEMU virt) with a0 = hart id, a1 = device tree
 * physical address, paging off. There is no Multiboot here.
 *
 * The stub works at physical addresses (link addresses with the
 * high bits masked off) until it has built a boot page table —
 * three 1 GiB leaves aliasing physical memory at
 * KERNEL_VIRT_BASE, plus one identity leaf for RAM so the
 * transition is survivable — then jumps to the high half and
 * calls kmain(magic, &horizon_boot_info, vmem). paging_init()
 * replaces the boot table with the real kernel directory early
 * in kmain.
 */

	.equ VIRT_MASK, 0x3FFFFFFFFF
	.equ PTE_KERNEL_LEAF, 0xCF	/* V|R|W|X|A|D */

	.section .text.boot
	.globl _start
_start:
	csrci sstatus, 2		/* interrupts off */
	bnez a0, .Lpark			/* only the boot hart proceeds */

	li t2, VIRT_MASK

	/* Clear BSS (the boot table and horizon_boot_info live there). */
	la t0, ___sbss
	and t0, t0, t2
	la t1, ___ebss
	and t1, t1, t2
1:	bgeu t0, t1, 2f
	sd zero, 0(t0)
	addi t0, t0, 8
	j 1b
2:
	/* Keep the device tree address where C can find it. */
	la t0, horizon_boot_info
	and t0, t0, t2
	sd a1, 0(t0)

	/* Build the boot root table. */
	la t0, boot_root
	and t0, t0, t2

	li t1, 0x200000CF		/* identity: phys 0x80000000 */
	sd t1, 16(t0)			/* root[2] */
	li t3, 2048
	add t0, t0, t3			/* store offsets are 12-bit: step to root[256] */
	li t1, PTE_KERNEL_LEAF		/* alias: phys 0 */
	sd t1, 0(t0)			/* root[256] */
	li t1, 0x100000CF		/* alias: phys 0x40000000 */
	sd t1, 8(t0)			/* root[257] */
	li t1, 0x200000CF		/* alias: phys 0x80000000 */
	sd t1, 16(t0)			/* root[258] */
	sub t0, t0, t3			/* back to the table base for satp */

	srli t0, t0, 12
	li t1, 8
	slli t1, t1, 60			/* satp MODE = Sv39 */
	or t0, t0, t1
	csrw satp, t0
	sfence.vma

	/* la is PC-relative under medany, so it yields .Lhigh's
	 * PHYSICAL address here; add the kernel base explicitly to
	 * land in the high half. (Running on at physical addresses
	 * would be self-consistent under the identity gigapage, but
	 * stvec, the stack and every later la would then hold
	 * physical addresses, and the first trap after paging_init
	 * drops the identity map would fault on the vector fetch.) */
	la t0, .Lhigh
	li t1, 0xFFFFFFC000000000
	add t0, t0, t1
	jr t0

.Lhigh:
	la sp, ___kernel_stack
	la t0, ___kernel_stack
	csrw sscratch, t0		/* trap stack top */
	la t0, trap_entry
	csrw stvec, t0

	li a0, 0x52495343		/* BOOTLOADER_MAGIC */
	la a1, horizon_boot_info
	li a2, 0xFFFFFFC0C0000000	/* vmem: top of the boot alias (base + 3 GiB, all of it mapped by the gigapages above) */
	call kmain

.Lhang:
	wfi
	j .Lhang

.Lpark:
	wfi
	j .Lpark

	.section .bss
	.align 12
	.globl boot_root
boot_root:
	.zero 4096
