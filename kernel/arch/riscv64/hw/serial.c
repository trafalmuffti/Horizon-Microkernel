#include "serial.h"
#include "../arch.h"

/* NS16550A register offsets. The UART is memory-mapped; the
 * kernel reaches it through the physical-memory alias at
 * KERNEL_VIRT_BASE + phys, like every other device. */
#define REG_RBR 0 /* receive buffer (read)  */
#define REG_THR 0 /* transmit holding (write) */
#define REG_IER 1
#define REG_FCR 2
#define REG_LCR 3
#define REG_MCR 4
#define REG_LSR 5

#define LSR_DR   0x01 /* data ready */
#define LSR_THRE 0x20 /* transmit holding register empty */

static volatile uint8_t* uart_regs(UART_PORT port)
{
	return (volatile uint8_t*)((uintptr_t)port + KERNEL_VIRT_BASE);
}

void serial_init(UART_PORT port)
{
	volatile uint8_t* regs = uart_regs(port);

	regs[REG_IER] = 0x00;       /* interrupts off; the kernel polls */
	regs[REG_LCR] = 0x80;       /* divisor latch access */
	regs[0] = 0x01;             /* divisor 1: 115200 at QEMU's clock */
	regs[REG_IER] = 0x00;
	regs[REG_LCR] = 0x03;       /* 8 data bits, no parity, 1 stop bit */
	regs[REG_FCR] = 0x07;       /* FIFO on, clear both */
	regs[REG_MCR] = 0x0B;       /* DTR, RTS, OUT2 */
}

uint8_t serial_status(UART_PORT port)
{
	return uart_regs(port)[REG_LSR];
}

void serial_write(UART_PORT port, uint8_t data)
{
	volatile uint8_t* regs = uart_regs(port);

	while (!(regs[REG_LSR] & LSR_THRE))
		;

	regs[REG_THR] = data;
}

uint8_t serial_read(UART_PORT port)
{
	volatile uint8_t* regs = uart_regs(port);

	while (!(regs[REG_LSR] & LSR_DR))
		;

	return regs[REG_RBR];
}
