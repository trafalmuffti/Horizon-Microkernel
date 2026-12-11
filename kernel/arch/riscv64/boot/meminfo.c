#include "meminfo.h"
#include "fdt.h"
#include "../arch.h"
#include <debug/log.h>
#include <limits.h>

static size_t meminfo_mmap_count = 0;
static meminfo_mmap_t meminfo_mmaps[MEMINFO_MMAP_MAX];
static size_t multiboot_mem_size = 0;

/* Read the /memory node's reg property. QEMU's virt machine
 * describes one contiguous RAM block; the format is governed by
 * the root node's #address-cells/#size-cells (2 and 2 there). */
void meminfo_init(const struct boot_info* bli)
{
	meminfo_mmap_count = 0;
	multiboot_mem_size = 0;

	if (!fdt_init(bli->dtb))
	{
		dtrace("[meminfo] No valid device tree; assuming 128 MiB at 0x80000000.");
		meminfo_mmaps[0].start = PHYSICAL_USABLE_BASE;
		meminfo_mmaps[0].end = 0x88000000;
		meminfo_mmap_count = 1;
		multiboot_mem_size = 128 * 1024 * 1024;
		return;
	}

	uint32_t addr_cells = 2, size_cells = 2;
	const void* prop;
	size_t len;
	if (fdt_getprop("/", "#address-cells", &prop, &len) && len >= 4)
		addr_cells = fdt_u32(prop);
	if (fdt_getprop("/", "#size-cells", &prop, &len) && len >= 4)
		size_cells = fdt_u32(prop);

	if (fdt_getprop("/memory", "reg", &prop, &len))
	{
		const uint8_t* cells = (const uint8_t*)prop;
		size_t entry_bytes = (addr_cells + size_cells) * 4;

		while (len >= entry_bytes && meminfo_mmap_count != MEMINFO_MMAP_MAX)
		{
			uint64_t start = 0, size = 0;
			for (uint32_t i = 0; i != addr_cells; ++i)
				start = (start << 32) | fdt_u32(cells + i * 4);
			cells += addr_cells * 4;
			for (uint32_t i = 0; i != size_cells; ++i)
				size = (size << 32) | fdt_u32(cells + i * 4);
			cells += size_cells * 4;
			len -= entry_bytes;

			if (size == 0)
				continue;

			meminfo_mmaps[meminfo_mmap_count].start = (uintptr_t)start;
			meminfo_mmaps[meminfo_mmap_count].end = (uintptr_t)(start + size);
			++meminfo_mmap_count;
			multiboot_mem_size += (size_t)size;
		}
	}

	if (meminfo_mmap_count == 0)
	{
		dtrace("[meminfo] Device tree has no /memory; assuming 128 MiB at 0x80000000.");
		meminfo_mmaps[0].start = PHYSICAL_USABLE_BASE;
		meminfo_mmaps[0].end = 0x88000000;
		meminfo_mmap_count = 1;
		multiboot_mem_size = 128 * 1024 * 1024;
	}

	/* Nothing below PHYSICAL_USABLE_BASE is allocator memory:
	 * OpenSBI stays resident at the bottom of RAM (it keeps
	 * fielding calls, the timer above all, for the system's
	 * whole life), the kernel image and the boot region
	 * reservations sit above it, and the physical allocator
	 * indexes pages from the usable base, so an mmap page below
	 * it would underflow its index math. Clip every region to
	 * start at the base; a region ending below it becomes empty
	 * and frees nothing. */
	for (size_t i = 0; i != meminfo_mmap_count; ++i)
	{
		if (meminfo_mmaps[i].end <= (uintptr_t)PHYSICAL_USABLE_BASE)
		{
			meminfo_mmaps[i].start = meminfo_mmaps[i].end;
			continue;
		}
		if (meminfo_mmaps[i].start < (uintptr_t)PHYSICAL_USABLE_BASE)
			meminfo_mmaps[i].start = (uintptr_t)PHYSICAL_USABLE_BASE;
	}

	dtrace("[meminfo] RAM: %i KiB in %i region(s), top at %#X.",
	       (int)(multiboot_mem_size / 1024), (int)meminfo_mmap_count,
	       meminfo_limit_get());
}

bool meminfo_region_is_valid(uintptr_t start, size_t size)
{
	uintptr_t end = start + size;

	for (size_t i = 0; i != meminfo_mmap_count; ++i)
	{
		uintptr_t chunk_addr = meminfo_mmaps[i].start;
		size_t chunk_size = meminfo_mmaps[i].end - meminfo_mmaps[i].start;

		if (chunk_addr <= start && end < chunk_addr + chunk_size)
			return true;
	}

	return false;
}

size_t meminfo_total_get()
{
	return multiboot_mem_size;
}

size_t meminfo_usable_get()
{
	/* The first 2 MiB of RAM hold OpenSBI; the kernel image sits
	 * right above it. Everything else is fair game. */
	return meminfo_total_get() - 0x200000;
}

uintptr_t meminfo_limit_get()
{
	uintptr_t limit = 0;
	for (size_t i = 0; i != meminfo_mmap_count; ++i)
		if (meminfo_mmaps[i].end > limit)
			limit = meminfo_mmaps[i].end;
	return limit;
}

size_t meminfo_mmap_count_get()
{
	return meminfo_mmap_count;
}

const meminfo_mmap_t* meminfo_mmap_get(size_t index)
{
	if (index >= meminfo_mmap_count)
		return NULL;

	return &(meminfo_mmaps[index]);
}
