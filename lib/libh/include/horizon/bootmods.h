#pragma once

#include <stdint.h>

/*
 * The boot-module table handed to the process directory.
 *
 * The kernel loads only the first boot module - the process
 * directory - as a process. Every remaining module is handed over
 * as data: one page at this fixed address (immediately below the
 * arguments page) holding the physical location, size and command
 * line of each. The directory decides what to start, in what
 * order, with what arguments; the kernel names no servers and
 * holds no startup policy.
 */
#define HORIZON_MODS_ADDR ((uintptr_t)0x00FFE000)

/* Entries that fit in the page alongside the count. The kernel
 * parses at most MODULE_MAX (10) modules, so this never binds. */
#define HORIZON_MODS_MAX 24

struct horizon_modent
{
	uint32_t start;      /* Physical address of the module image. */
	uint32_t size;       /* Image size in bytes. */
	char     cmdline[128];
};

struct horizon_mods
{
	uint32_t              count;
	struct horizon_modent entries[HORIZON_MODS_MAX];
};
