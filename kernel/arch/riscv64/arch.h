/* Horizon Microkernel - Hobby Operating System
 *
 * RISC-V 64-bit architecture definitions. Mirrors the contract of
 * the i586 arch.h: the core includes <arch.h> and finds the boot,
 * paging, task, interrupt and serial interfaces here.
 */

#pragma once

#include <boot/meminfo.h>
#include <boot/module.h>

#include <sw/paging.h>
#include <sw/task.h>
#include <sw/int/frame.h>
#include <sw/int/isr.h>
#include <sw/int/irq.h>
#include <sw/int/ctl.h>
#include <sw/int/callback.h>
#include <sw/int/syscall.h>
#include <hw/serial.h>
#include <hw/console.h>

#include <stdint.h>
#include <stdbool.h>

//! Define the active architecture - may be useful elsewhere.
#define ARCH_RISCV
#define ARCH_ISA_RV64

//! The boot stub fills one of these in and passes it to kmain.
typedef struct boot_info bootloader_info_t;
#define BOOTLOADER_MAGIC 0x52495343 /* "RISC" */

//! Address constants taken from the linker script.
extern const uintptr_t KERNEL_PHYS_ADDR, KERNEL_VIRT_BASE, KERNEL_VIRT_ADDR;
extern const uintptr_t __skernel, __ekernel;

//! The lowest safe address to start allocating memory from.
//! Like the i586 port's 16 MiB line, everything the boot itself
//! owns sits below this: OpenSBI (0x80000000-0x80200000), the
//! kernel image, and the region reservations that follow it.
//! The module archive sits higher (QEMU loads it at 0x84200000
//! on this machine) and is consumed by the process directory
//! before bulk allocation begins; allocations run bottom-up.
#define PHYSICAL_USABLE_BASE 0x81000000
//! The architecture's page size.
#define ARCH_PGSIZE PAGING_PAGE_SIZE

//! Redefine the top-level paging structure.
typedef struct paging_dir paging_pas_t;
//! Make the structure alloc/free generic too.
#define paging_pas_create  paging_dir_create
#define paging_pas_destroy paging_dir_destroy
//! As well as the switching.
#define paging_pas_load paging_dir_load

void arch_init();
void arch_timer_init(size_t freq, int_callback_t handle);

int arch_sysio(size_t action, size_t arg, uintptr_t data);

//! Rate of the CPU time counter in kHz, from the device tree.
//! Userspace needs this to turn time-CSR deltas into real time.
uint32_t arch_tsc_khz();

//! Park the CPU until the next interrupt arrives.
void arch_idle();
