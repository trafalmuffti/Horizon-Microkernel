/* Horizon Microkernel - Hobby Operating System
 * Copyright (C) 2014 Wyatt Lindquist
 * 
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

/*! \file core/main.c
 *  \date May 2014
 *
 *  /mainpage Horizon Microkernel
 *  /version  0.1.0-0
 */

#include <arch.h>
#include <memory/region.h>
#include <memory/physical.h>
#include <memory/virtual.h>
#include <multitask/process.h>
#include <multitask/scheduler.h>
#include <system/syscalls.h>
#include <debug/ctl.h>
#include <debug/error.h>
#include <spec/elf/module.h>
#include <horizon/args.h>
#include <horizon/bootmods.h>
#include <string.h>
#include <util/addr.h>
#include <stdint.h>
#include <stdio.h>

static uint16_t startp_load(const module_t* mod);
static pid_t startp_load_directory(void);

// The kernel C entry point.
void __noreturn kmain(int magic, const bootloader_info_t* bli, uintptr_t vmem)
{
	debug_init();
	dassert(magic == BOOTLOADER_MAGIC);

	// Initialize anything platform-dependent.
	arch_init();

	// Initialize arch-specific memory info.
	region_init(vmem);
	meminfo_init(bli);
	module_init(bli);
	paging_tempmap_init();

	// Initial physical and virtual memory management.
	physical_init();
	region_idmap_invalidate();
	paging_init();

	// Initialize multitasking.
	int_init();
	process_init();
	syscall_init();

	// Load the first module as the process directory and hand it
	// the remaining modules as data (a table page at
	// HORIZON_MODS_ADDR); starting them, in order and with their
	// arguments, is the directory's policy, not the kernel's. If
	// the directory cannot be loaded, fall back to loading every
	// module directly, as before.
	pid_t dir = 0;
	if (module_count_get())
		dir = startp_load_directory();

	if (dir)
	{
		thread_uid_t uid = thread_new(dir, 0);
		scheduler_add(uid);
	}
	else
	{
		for (size_t i = 0; i != module_count_get(); ++i)
		{
			pid_t pid = startp_load(module_get(i));
			if (!pid)
				continue;

			thread_uid_t uid = thread_new(pid, 0);
			scheduler_add(uid);
		}
	}

	// A terminal driver is probably loaded, so no more debug out.
	debug_disable();

	// Begin the first usermode thread.
	scheduler_start();

	// scheduler_start should never return.
	dpanic("Unexpected end of kernel reached!");
}

// Load a startup process and return its PID.
pid_t startp_load(const module_t* mod)
{
	if (!elf_module_validate(mod))
		return 0;

	elf_binary_t binary = elf_module_parse(mod);

	pid_t pid = process_new(0, binary.entry);
	for (size_t i = 0; i != ELF_SECTION_MAX; ++i)
	{
		elf_section_t* sect = &(binary.sections[i]);
		// The section may not have been loadable.
		/* FIXME: Could have a 'loaded' flag instead of phys == 0. */
		if (!(sect->phys))
			continue;

		// Make sure addresses are properly aligned for the arch.
		uintptr_t phys = addr_align(sect->phys, ARCH_PGSIZE);
		uintptr_t virt = addr_align(sect->virt, ARCH_PGSIZE);
		dassert(virt + sect->reserve <= KERNEL_VIRT_BASE);

		// First map the actual data from physical memory.
		// (A section can be pure BSS -- some linkers emit a
		// separate load segment with no file contents at all --
		// in which case there is nothing to map and the whole
		// reserve below is fresh zeroed memory.)
		if (sect->size)
			virtual_map(pid, virt, (void*)phys, sect->size);

		// Then map any remaining with new memory.
		ssize_t rem_size = sect->reserve - sect->size;
		if (rem_size)
			virtual_alloc(pid, virt + sect->size, rem_size);
	}

	// Give the process its arguments: one page at HORIZON_ARGS_ADDR
	// holding the module's Multiboot command line (zeroed if none).
	// crt0 tokenises it and passes argc/argv to main().
	{
		void* block = physical_alloc();
		char* dst = (char*)paging_map_temp(block);

		memset(dst, 0, ARCH_PGSIZE);
		if (mod->cmdline[0])
			strncpy(dst, mod->cmdline, ARCH_PGSIZE - 1);

		virtual_map(pid, HORIZON_ARGS_ADDR, block, ARCH_PGSIZE);
	}

	return pid;
}

// Load the first boot module as the process directory, with a page
// at HORIZON_MODS_ADDR describing every remaining module. Returns
// the directory's PID, or 0 if the module is not a valid image.
pid_t startp_load_directory(void)
{
	pid_t pid = startp_load(module_get(0));
	if (!pid)
		return 0;

	void* block = physical_alloc();
	struct horizon_mods* table =
		(struct horizon_mods*)paging_map_temp(block);

	memset(table, 0, ARCH_PGSIZE);

	size_t count = 0;
	for (size_t i = 1; i != module_count_get(); ++i)
	{
		if (count == HORIZON_MODS_MAX)
			break;

		const module_t* mod = module_get(i);
		table->entries[count].start = (uint32_t)mod->start;
		table->entries[count].size  = (uint32_t)mod->size;
		strncpy(table->entries[count].cmdline, mod->cmdline,
		        sizeof(table->entries[count].cmdline) - 1);
		++count;
	}
	table->count = (uint32_t)count;

	virtual_map(pid, HORIZON_MODS_ADDR, block, ARCH_PGSIZE);

	return pid;
}
