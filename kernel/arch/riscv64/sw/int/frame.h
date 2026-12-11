#pragma once

#include <stdint.h>

/* The register state saved by the trap entry stub, in the exact
 * order stub/trap.S stores it. The frame lives at a fixed address
 * (the top of the kernel stack), as the i586 port's frame lives
 * on its TSS stack; task_switch() copies it in and out of task
 * info blocks, exactly as there. */
typedef struct int_frame int_frame_t;
struct int_frame
{
	uint64_t ra, sp, gp, tp;
	uint64_t t0, t1, t2;
	uint64_t s0, s1;
	uint64_t a0, a1, a2, a3, a4, a5, a6, a7;
	uint64_t s2, s3, s4, s5, s6, s7, s8, s9, s10, s11;
	uint64_t t3, t4, t5, t6;
	uint64_t sepc;    //< Where sret resumes.
	uint64_t sstatus; //< Privilege and interrupt state to restore.
	uint64_t scause;  //< Why the trap happened.
	uint64_t int_num; //< The ISR this frame is dispatched as.
	uint64_t err_code; //< stval: the fault address / instruction.
};

/* The one live trap frame (top of the kernel stack). */
int_frame_t* trap_frame_get(void);

void int_frame_debug(int_frame_t* frame);
