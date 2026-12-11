#pragma once

#include <stdint.h>

//! QEMU's virt machine has one NS16550A, at 0x10000000.
typedef uintptr_t UART_PORT;

#define SERIAL_PORT_PRIMARY   ((UART_PORT)0x10000000)
#define SERIAL_PORT_SECONDARY ((UART_PORT)0x10000000)

void serial_init(UART_PORT port);

uint8_t serial_status(UART_PORT port);
void serial_write(UART_PORT port, uint8_t data);
uint8_t serial_read(UART_PORT port);
