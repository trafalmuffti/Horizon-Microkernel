#include "ctl.h"
#include "irq.h"
#include "trap.h"
#include <hw/int/pic.h>

/* Defined in stub/trap.S. */
extern void trap_entry(void);

/* Set up the interrupt machinery: the PLIC, the IRQ->ISR map
 * (same 0x20-based layout as the i586 port, so core's service
 * layer sees familiar numbers), the trap vector, and user-mode
 * access to the time counter (rdtime is userspace's clock). */
void int_init()
{
	pic_init();

	/* irq_t is int8_t, so it cannot count to IRQ_MAX (128)
	 * itself; count in int and cast. */
	for (int irq = 0; irq != IRQ_MAX; ++irq)
		irq_set_isr((irq_t)irq, (isr_t)(0x20 + irq));

	__asm ("csrw stvec, %0" :: "r"((uintptr_t)trap_entry) : "memory");
	trap_exceptions_init();

	/* Let U-mode read cycle/time/instret counters. */
	__asm ("csrw scounteren, %0" :: "r"(0x7) : "memory");

	/* Take supervisor timer and external interrupts. */
	__asm ("csrw sie, %0" :: "r"((1 << 9) | (1 << 5)) : "memory");
}
