#include "pic.h"
#include "../../arch.h"

/* PLIC layout on QEMU virt (base 0x0C000000). The supervisor
 * context of hart 0 is context 1 (context 0 is M-mode). */
#define PLIC_BASE        0x0C000000ULL
#define PLIC_PRIORITY(id)     (PLIC_BASE + 4 * (id))
#define PLIC_ENABLE(ctx)      (PLIC_BASE + 0x2000 + 0x80 * (ctx))
#define PLIC_THRESHOLD(ctx)   (PLIC_BASE + 0x200000 + 0x1000 * (ctx))
#define PLIC_CLAIM(ctx)       (PLIC_BASE + 0x200004 + 0x1000 * (ctx))

#define S_CONTEXT 1
#define PLIC_IRQ_MAX 32

static volatile uint32_t* reg(uintptr_t addr)
{
	return (volatile uint32_t*)(addr + KERNEL_VIRT_BASE);
}

void pic_init()
{
	for (uint32_t i = 1; i != PLIC_IRQ_MAX; ++i)
		*reg(PLIC_PRIORITY(i)) = 0;

	*reg(PLIC_ENABLE(S_CONTEXT)) = 0;
	*reg(PLIC_ENABLE(S_CONTEXT) + 4) = 0;
	*reg(PLIC_THRESHOLD(S_CONTEXT)) = 0;
}

void pic_irq_enable(uint8_t irq)
{
	if (irq == 0 || irq >= PLIC_IRQ_MAX)
		return;

	*reg(PLIC_PRIORITY(irq)) = 1;
	volatile uint32_t* enable = reg(PLIC_ENABLE(S_CONTEXT) + 4 * (irq / 32));
	*enable |= (1U << (irq % 32));
}

void pic_irq_disable(uint8_t irq)
{
	if (irq == 0 || irq >= PLIC_IRQ_MAX)
		return;

	volatile uint32_t* enable = reg(PLIC_ENABLE(S_CONTEXT) + 4 * (irq / 32));
	*enable &= ~(1U << (irq % 32));
}

void pic_irq_enable_all()
{
	for (uint32_t i = 1; i != PLIC_IRQ_MAX; ++i)
		pic_irq_enable((uint8_t)i);
}

void pic_irq_disable_all()
{
	*reg(PLIC_ENABLE(S_CONTEXT)) = 0;
	*reg(PLIC_ENABLE(S_CONTEXT) + 4) = 0;
}

uint32_t plic_claim()
{
	return *reg(PLIC_CLAIM(S_CONTEXT));
}

void plic_complete(uint32_t irq)
{
	*reg(PLIC_CLAIM(S_CONTEXT)) = irq;
}
