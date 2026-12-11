#include "frame.h"
#include <debug/log.h>
#include <stdio.h>

//! Dump the contents of the register frame.
void int_frame_debug(int_frame_t* frame)
{
	dtrace("Register Dump:");
	printf("\tPC:0x%lX SP:0x%lX RA:0x%lX\n",
	       (unsigned long)frame->sepc, (unsigned long)frame->sp,
	       (unsigned long)frame->ra);
	printf("\tA0:0x%lX A1:0x%lX A2:0x%lX A7:0x%lX\n",
	       (unsigned long)frame->a0, (unsigned long)frame->a1,
	       (unsigned long)frame->a2, (unsigned long)frame->a7);
	printf("\tsstatus:0x%lX scause:0x%lX stval:0x%lX\n",
	       (unsigned long)frame->sstatus, (unsigned long)frame->scause,
	       (unsigned long)frame->err_code);
}
