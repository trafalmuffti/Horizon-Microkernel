#include "task.h"
#include <sw/int/callback.h>
#include <string.h>

/* Defined in stub/trap.S: restore from the given frame and sret. */
extern void trap_return(int_frame_t* frame);

/* sstatus for a fresh user thread: return to U-mode (SPP=0) with
 * interrupts enabled on arrival (SPIE=1). */
#define SSTATUS_USER ((uint64_t)1 << 5)

int_frame_t* trap_frame_get(void)
{
	extern char ___kernel_stack[]; /* link.ld: top of the trap stack */
	return (int_frame_t*)((uintptr_t)___kernel_stack - sizeof(int_frame_t));
}

static void frame_start(int_frame_t* frame, const task_info_t* info)
{
	memset(frame, 0, sizeof(int_frame_t));
	frame->sepc = info->entry;
	frame->sp = info->stack;
	frame->sstatus = SSTATUS_USER;
}

//! Initialize any specific task info.
void task_init(task_info_t* info)
{
	/* A zeroed frame (sepc == 0) marks a task that has never
	 * run; task_switch/task_start recognise it that way. */
	memset(&(info->frame), 0, sizeof(int_frame_t));
}

//! Cold start a task from kernel mode.
/*! Remember to change address spaces first. */
void task_start(task_info_t* info)
{
	int_frame_t* frame = trap_frame_get();
	frame_start(frame, info);
	trap_return(frame);
}

//! Switch to another task during an interrupt.
/*! The address space only needs to be changed prior if switching to new process. */
void task_switch(task_info_t* curr, task_info_t* next)
{
	int_frame_t* frame = int_callback_frame_get();

	/* Save the old state, if desired. */
	if (curr)
		memcpy(&(curr->frame), frame, sizeof(int_frame_t));

	if (!(next->frame.sepc)) //< This is a new task.
		frame_start(frame, next);
	else
		memcpy(frame, &(next->frame), sizeof(int_frame_t));
}

//! Save the current state into a task structure.
void task_preserve(task_info_t* info)
{
	int_frame_t* frame = int_callback_frame_get();
	memcpy(&(info->frame), frame, sizeof(int_frame_t));
}
