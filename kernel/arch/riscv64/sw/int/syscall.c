#include "syscall.h"
#include <debug/log.h>
#include <debug/error.h>

extern const syscall_t syscall_table[];
static size_t table_size = 0;

static void dispatch_call(isr_t isr, irq_t irq);

//! Initialize the syscall handler.
void syscall_init()
{
	isr_reserve(SYSCALL_ISR);
	int_callback_set(SYSCALL_ISR, false, dispatch_call);

	while (syscall_table[table_size].function.raw)
		++table_size;

	dtrace("Added ISR %#X callback for %i system calls.", SYSCALL_ISR, (int)table_size);
}

// Call the requested syscall from syscall_table.
void dispatch_call(isr_t isr, irq_t irq)
{
	(void)isr;
	(void)irq;

	int_frame_t* frame = int_callback_frame_get();

	size_t index = frame->a7;
	if (index >= table_size)
	{
		dtrace("Warning: invalid system call %i invoked.", (int)index);
		return;
	}

	const syscall_t* call = &(syscall_table[index]);
	switch (call->arg_count)
	{
		case 0:
			call->function.arg0();
			break;
		case 1:
			call->function.arg1(frame->a0);
			break;
		case 2:
			call->function.arg2(frame->a0, frame->a1);
			break;
		case 3:
			call->function.arg3(frame->a0, frame->a1, frame->a2);
			break;
		default: dpanic("Syscall has too many parameters!");
	}
}
