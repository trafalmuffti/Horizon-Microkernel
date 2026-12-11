#include "trap.h"
#include "syscall.h"
#include <sw/int/irq.h>
#include <sw/int/callback.h>
#include <hw/int/pic.h>
#include <system/exceptions.h>
#include <debug/log.h>
#include <debug/error.h>

#define SCAUSE_INT (1ULL << 63)

/* Supervisor interrupt codes. */
#define SINT_TIMER    5
#define SINT_EXTERNAL 9

/* Supervisor exception codes. */
#define EXC_ILLEGAL    2
#define EXC_BREAKPOINT 3
#define EXC_ECALL_USER 8
#define EXC_IPF        12
#define EXC_LPF        13
#define EXC_SPF        15

#define SSTATUS_SPP (1ULL << 8)

/* Faults go through the callback table like everything else:
 * the core's fault handlers drive the scheduler, which reads
 * the live frame through int_callback_frame_get(). */
static void fault_callback(isr_t isr, irq_t irq)
{
	(void)irq;

	switch (isr)
	{
		case EXC_IPF:
		case EXC_LPF:
		case EXC_SPF:
			exception_pagefault(isr);
			break;

		case EXC_BREAKPOINT:
			exception_debug(isr);
			break;

		default:
			exception_userfault(isr);
			break;
	}
}

void trap_exceptions_init()
{
	for (isr_t i = 0; i != 16; ++i)
	{
		if (i == EXC_ECALL_USER)
			continue;
		int_callback_set(i, false, fault_callback);
	}
}

void trap_handler(int_frame_t* frame)
{
	uint64_t cause = frame->scause;
	bool from_user = !(frame->sstatus & SSTATUS_SPP);

	if (cause & SCAUSE_INT)
	{
		switch (cause & ~SCAUSE_INT)
		{
			case SINT_TIMER:
				arch_timer_interrupt(frame);
				return;

			case SINT_EXTERNAL:
			{
				uint32_t irq = plic_claim();
				if (irq)
				{
					frame->int_num = irq_to_isr((irq_t)irq);
					int_callback_common(frame);
					plic_complete(irq);
				}
				return;
			}

			default:
				return; /* Software interrupts are not used. */
		}
	}

	if (!from_user && cause != EXC_ECALL_USER)
	{
		/* A fault inside the kernel is a kernel bug; there is
		 * no thread to blame it on. */
		dtrace("Kernel exception %i at %#X (stval %#X).",
		       (int)cause, frame->sepc, frame->err_code);
		dpanic("Unhandled kernel exception!");
	}

	switch (cause)
	{
		case EXC_ECALL_USER:
			/* sret resumes after the ecall. */
			frame->sepc += 4;
			frame->int_num = SYSCALL_ISR;
			int_callback_common(frame);
			return;

		default:
			frame->int_num = cause;
			int_callback_common(frame);
			return;
	}
}
