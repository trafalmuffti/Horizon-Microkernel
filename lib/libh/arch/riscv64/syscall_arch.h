#ifndef _ARCH_RISCV64_SYSCALL_H
#define _ARCH_RISCV64_SYSCALL_H

#include <features.h>

/* The kernel's convention (see the port's sw/int/syscall.h):
 * number in a7, arguments in a0-a2, result in a0. */

static inline long __syscall0(long n)
{
	register long a7 __asm__ ("a7") = n;
	register long a0 __asm__ ("a0");
	__asm ("ecall" : "=r" (a0) : "r" (a7) : "memory");
	return a0;
}

static inline long __syscall1(long n, long a1)
{
	register long a7 __asm__ ("a7") = n;
	register long a0 __asm__ ("a0") = a1;
	__asm ("ecall" : "+r" (a0) : "r" (a7) : "memory");
	return a0;
}

static inline long __syscall2(long n, long a1, long a2)
{
	register long a7 __asm__ ("a7") = n;
	register long a0 __asm__ ("a0") = a1;
	register long a1r __asm__ ("a1") = a2;
	__asm ("ecall" : "+r" (a0) : "r" (a7), "r" (a1r) : "memory");
	return a0;
}

static inline long __syscall3(long n, long a1, long a2, long a3)
{
	register long a7 __asm__ ("a7") = n;
	register long a0 __asm__ ("a0") = a1;
	register long a1r __asm__ ("a1") = a2;
	register long a2r __asm__ ("a2") = a3;
	__asm ("ecall" : "+r" (a0) : "r" (a7), "r" (a1r), "r" (a2r) : "memory");
	return a0;
}

#endif
