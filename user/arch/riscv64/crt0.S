/* crt0 for the RISC-V port: set up the stack for the barebones
 * usermode modules, mirroring crt0_min.nasm on i586. */

	.section .text
	.globl _start
_start:
	la sp, _init_stack

	.option push
	.option norelax
	la gp, __global_pointer$
	.option pop

	li a0, 0x20000000		/* malloc heap base */
	call __malloc_initialize

	call horizon_args_init
	lw a0, horizon_argc
	ld a1, horizon_argv

	call main

	/* main's return value is already in a0. */
	call exit
1:	j 1b

	.section .bss
	.align 4
	.space 4096
_init_stack:
