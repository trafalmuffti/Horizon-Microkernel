#include "arch.h"
#include <boot/fdt.h>
#include <sw/int/irq.h>
#include <sw/int/callback.h>
#include <debug/log.h>
#include <horizon/io.h>
#include <horizon/errno.h>
#include <limits.h>
#include <stdbool.h>

// The actual value of a linker variable is its address.
#define LINKVAR(symbol, addr)  \
extern const uintptr_t symbol; \
const uintptr_t addr = (uintptr_t)&symbol;

LINKVAR(_KERNEL_PHYS_ADDR, KERNEL_PHYS_ADDR);
LINKVAR(_KERNEL_VIRT_ADDR, KERNEL_VIRT_ADDR);
LINKVAR(_KERNEL_VIRT_BASE, KERNEL_VIRT_BASE);
LINKVAR(___skernel, __skernel);
LINKVAR(___ekernel, __ekernel);

#undef LINKVAR

/* The boot stub deposits the firmware's arguments here. */
struct boot_info horizon_boot_info = {0};

/* Ticks per second of the time CSR, from the device tree
 * (10 MHz on QEMU virt), and the scheduler's share of it. */
static uint64_t timebase_freq = 10000000;
static uint64_t timer_interval = 0;

static inline uint64_t rdtime()
{
	uint64_t t;
	__asm ("csrr %0, time" : "=r"(t));
	return t;
}

/* Legacy SBI set_timer (EID 0): the one firmware call the kernel
 * cannot do without. */
static void sbi_set_timer(uint64_t value)
{
	register uint64_t a0 __asm__ ("a0") = value;
	register uint64_t a7 __asm__ ("a7") = 0;
	register uint64_t a6 __asm__ ("a6") = 0;
	__asm ("ecall" : "+r"(a0) : "r"(a7), "r"(a6) : "memory");
}

void arch_init()
{
	if (fdt_init(horizon_boot_info.dtb))
	{
		const void* prop;
		size_t len;
		if (fdt_getprop("/cpus", "timebase-frequency", &prop, &len) && len >= 4)
			timebase_freq = fdt_u32(prop);
	}

	dtrace("Timebase frequency %i Hz.", (int)timebase_freq);
}

void arch_timer_init(size_t freq, int_callback_t handle)
{
	timer_interval = timebase_freq / freq;

	/* The tick is IRQ 0 in this port's numbering. */
	int_callback_set(irq_to_isr(0), false, handle);
	sbi_set_timer(rdtime() + timer_interval);
}

/* From trap.c, on a supervisor timer interrupt: re-arm first so
 * the period holds even when the tick's work runs long, then
 * dispatch to the scheduler's callback. */
void arch_timer_interrupt(int_frame_t* frame)
{
	if (!timer_interval)
	{
		/* Not armed yet (or ever): park the timer and move on. */
		sbi_set_timer(~0ULL);
		return;
	}

	sbi_set_timer(rdtime() + timer_interval);
	frame->int_num = irq_to_isr(0);
	int_callback_common(frame);
}

uint32_t arch_tsc_khz()
{
	return (uint32_t)(timebase_freq / 1000);
}

void arch_idle()
{
	/* wfi wakes on any pending interrupt, taken or not; enabling
	 * interrupts first is what makes the wake an actual dispatch.
	 * A timer arriving between the two instructions is pending,
	 * not lost, so the wfi still returns immediately. */
	__asm ("csrsi sstatus, 2; wfi; csrci sstatus, 2" ::: "memory");
}

int arch_sysio(size_t action, size_t arg, uintptr_t data)
{
	/* RISC-V has no port I/O; devices are memory-mapped and
	 * reached with pmap. The one exception is the serial port:
	 * libh's putchar() speaks the x86 COM1 register interface
	 * through sysio (poll LSR, write THR), and every user
	 * program's printf rides on it, so emulate those two
	 * registers against the real NS16550A. Everything else is
	 * a parameter error, as before. */
	switch (action)
	{
		case IO_OUTB:
			if (arg == 0x3F8) /* COM1 transmit holding register */
			{
				serial_write(SERIAL_PORT_PRIMARY, (uint8_t)data);
				return 0;
			}
			break;

		case IO_INB:
			if (arg == 0x3FD) /* COM1 line status register */
				return serial_status(SERIAL_PORT_PRIMARY);
			break;
	}

	return EPARAM;
}
