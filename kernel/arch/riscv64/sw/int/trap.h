#pragma once

#include <sw/int/frame.h>

/* Called from stub/trap.S with the live frame. */
void trap_handler(int_frame_t* frame);

/* Register the fault callbacks; called by int_init(). */
void trap_exceptions_init();

/* Implemented in arch.c: re-arms the SBI timer and dispatches
 * the scheduler tick through the callback table. */
void arch_timer_interrupt(int_frame_t* frame);
