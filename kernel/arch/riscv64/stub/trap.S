/* Trap entry/exit for the RISC-V port.
 *
 * One trap stack serves every trap, as the TSS stack does on
 * i586: sscratch always holds its top while outside a trap, the
 * entry stub swaps onto it, builds the one live int_frame_t
 * there, and the exit stub restores from that same frame — which
 * is what lets task_switch() redirect the return simply by
 * editing the frame, exactly as on i586. Interrupts are off for
 * the whole handling (hardware clears SIE on trap entry), so the
 * frame is never reentered.
 *
 * Frame layout matches sw/int/frame.h; size 288.
 */

	.equ FRAME_SIZE, 288

	.section .text
	.align 2
	.globl trap_entry
trap_entry:
	csrrw sp, sscratch, sp		/* sp = trap stack top; sscratch = interrupted sp */
	addi sp, sp, -FRAME_SIZE

	sd t0, 32(sp)
	csrr t0, sscratch
	sd t0, 8(sp)			/* frame->sp = interrupted sp */
	sd ra, 0(sp)
	sd gp, 16(sp)
	sd tp, 24(sp)
	sd t1, 40(sp)
	sd t2, 48(sp)
	sd s0, 56(sp)
	sd s1, 64(sp)
	sd a0, 72(sp)
	sd a1, 80(sp)
	sd a2, 88(sp)
	sd a3, 96(sp)
	sd a4, 104(sp)
	sd a5, 112(sp)
	sd a6, 120(sp)
	sd a7, 128(sp)
	sd s2, 136(sp)
	sd s3, 144(sp)
	sd s4, 152(sp)
	sd s5, 160(sp)
	sd s6, 168(sp)
	sd s7, 176(sp)
	sd s8, 184(sp)
	sd s9, 192(sp)
	sd s10, 200(sp)
	sd s11, 208(sp)
	sd t3, 216(sp)
	sd t4, 224(sp)
	sd t5, 232(sp)
	sd t6, 240(sp)
	csrr t0, sepc
	sd t0, 248(sp)
	csrr t0, sstatus
	sd t0, 256(sp)
	csrr t0, scause
	sd t0, 264(sp)
	csrr t0, stval
	sd t0, 280(sp)
	sd zero, 272(sp)		/* int_num: the C handler fills it in */

	/* Kernel code dereferences user pointers directly (the
	 * syscall ABI passes structs by pointer), which S-mode
	 * forbids for U pages unless SUM is set. Set it for the
	 * duration of the handling; the frame keeps the interrupted
	 * context's own sstatus, so sret restores the user's. */
	li t0, 0x40000			/* SUM (bit 18); t0 is saved already */
	csrs sstatus, t0

	mv a0, sp
	call trap_handler

	/* Fall through: restore from the (possibly switched) frame. */
	.globl trap_restore
trap_restore:
	ld t0, 248(sp)
	csrw sepc, t0
	ld t0, 256(sp)
	csrw sstatus, t0
	la t0, ___kernel_stack
	csrw sscratch, t0		/* next trap lands on the trap stack */

	ld ra, 0(sp)
	ld gp, 16(sp)
	ld tp, 24(sp)
	ld t0, 32(sp)
	ld t1, 40(sp)
	ld t2, 48(sp)
	ld s0, 56(sp)
	ld s1, 64(sp)
	ld a0, 72(sp)
	ld a1, 80(sp)
	ld a2, 88(sp)
	ld a3, 96(sp)
	ld a4, 104(sp)
	ld a5, 112(sp)
	ld a6, 120(sp)
	ld a7, 128(sp)
	ld s2, 136(sp)
	ld s3, 144(sp)
	ld s4, 152(sp)
	ld s5, 160(sp)
	ld s6, 168(sp)
	ld s7, 176(sp)
	ld s8, 184(sp)
	ld s9, 192(sp)
	ld s10, 200(sp)
	ld s11, 208(sp)
	ld t3, 216(sp)
	ld t4, 224(sp)
	ld t5, 232(sp)
	ld t6, 240(sp)
	ld sp, 8(sp)
	sret

	/* Cold-start return used by task_start(): a0 = frame. */
	.globl trap_return
trap_return:
	mv sp, a0
	j trap_restore
