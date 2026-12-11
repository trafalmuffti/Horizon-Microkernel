#include "callback.h"
#include <sw/int/irq.h>
#include <debug/log.h>
#include <debug/error.h>
#include <stddef.h>

static struct
{
	int_callback_t handle;
	int_callback_t eoi_handle;
} callback_pairs[ISR_MAX] = {{0}};

static int_frame_t* curr_frame = NULL;

void int_callback_common(int_frame_t* frame);

//! Set a callback for the given ISR, as the main handle or the EOI.
/*! The function will warn if the ISR already has a callback assigned. */
void int_callback_set(isr_t isr, bool eoi, int_callback_t handle)
{
	int_callback_t* target;
	if (eoi)
		target = &(callback_pairs[isr].eoi_handle);
	else
		target = &(callback_pairs[isr].handle);

	if (*target && handle)
		dtrace("Warning: ISR%i already had the specified callback.", isr);

	*target = handle;
}

//! Get the register state before the interrupt occurred.
int_frame_t* int_callback_frame_get()
{
	dassert(curr_frame);
	return curr_frame;
}

// The trap handler calls this to dispatch to the callbacks.
void int_callback_common(int_frame_t* frame)
{
	isr_t isr = (isr_t)frame->int_num;
	curr_frame = frame;

	if (callback_pairs[isr].handle)
		callback_pairs[isr].handle(isr, irq_from_isr(isr));
	if (callback_pairs[isr].eoi_handle)
		callback_pairs[isr].eoi_handle(isr, irq_from_isr(isr));

	curr_frame = NULL;
}
