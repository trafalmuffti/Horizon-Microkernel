#pragma once

#include <stdint.h>
#include <stdbool.h>

/* The "PIC" of the RISC-V port is the PLIC in QEMU's virt machine.
 * Core's service layer imports pic_irq_enable/disable under the
 * names the x86 spec header gave them; this file declares the
 * same surface for the arch's own use. */

void pic_init();

void pic_irq_enable(uint8_t irq);
void pic_irq_disable(uint8_t irq);
void pic_irq_enable_all();
void pic_irq_disable_all();

/* Claim the pending interrupt for the supervisor context, or 0.
 * Completion is folded into the claim read on this port: the
 * trap handler reads plic_claim() and later calls
 * plic_complete() with the same id. */
uint32_t plic_claim();
void plic_complete(uint32_t irq);
