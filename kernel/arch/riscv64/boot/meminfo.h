#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/* What the boot stub hands to kmain: just the device tree's
 * physical address, as OpenSBI left it in a1. */
struct boot_info
{
	uintptr_t dtb;
};

#define MEMINFO_MMAP_MAX 8

//! A section of available memory.
typedef struct meminfo_mmap meminfo_mmap_t;
struct meminfo_mmap
{
	uintptr_t start;
	uintptr_t end;
};

void meminfo_init(const struct boot_info* bli);
bool meminfo_region_is_valid(uintptr_t start, size_t size);
size_t meminfo_total_get();
size_t meminfo_usable_get();
uintptr_t meminfo_limit_get();
size_t meminfo_mmap_count_get();
const meminfo_mmap_t* meminfo_mmap_get(size_t index);
