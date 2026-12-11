#pragma once

#include <sw/int/frame.h>
#include <sw/int/callback.h>
#include <stddef.h>
#include <stdint.h>

#define SYSCALL_ISR 0x95

//! A null-terminated array of syscall structs.
#define SYSCALL_TABLE const __weak syscall_t syscall_table[]

typedef struct syscall syscall_t;
struct syscall
{
	union
	{
		void* raw;
		void (*arg0)();
		void (*arg1)(uintptr_t);
		void (*arg2)(uintptr_t, uintptr_t);
		void (*arg3)(uintptr_t, uintptr_t, uintptr_t);
	} function;

	size_t arg_count;
};

/* The syscall convention mirrors the i586 port's register layout:
 * the number travels in a7 (its EAX), arguments in a0-a2 (its
 * EBX/ECX/EDX), and the result returns in a0. Core syscall code
 * only ever sees these two accessors. */
static inline uintptr_t syscall_return_get() { return int_callback_frame_get()->a0; }
static inline void syscall_return_set(uintptr_t val) { int_callback_frame_get()->a0 = val; }

void syscall_init();
