#include "module.h"
#include "meminfo.h"
#include "fdt.h"
#include "hzmod.h"
#include "../arch.h"
#include <debug/log.h>
#include <string.h>

static size_t module_count = 0;
static module_t mod_info[MODULE_MAX];

/* The modules arrive as one initrd archive (see hzmod.h); the
 * device tree's /chosen node says where the bootloader put it. */
void module_init(const struct boot_info* bli)
{
	(void)bli; /* fdt_init already ran in meminfo_init. */

	module_count = 0;

	const void* prop;
	size_t len;
	uint64_t start = 0, end = 0;
	/* QEMU writes these as single cells when the addresses fit
	 * in 32 bits, as two cells otherwise; accept either. */
	if (fdt_getprop("/chosen", "linux,initrd-start", &prop, &len) && len >= 4)
		start = (len >= 8) ? fdt_u64(prop) : fdt_u32(prop);
	if (fdt_getprop("/chosen", "linux,initrd-end", &prop, &len) && len >= 4)
		end = (len >= 8) ? fdt_u64(prop) : fdt_u32(prop);

	if (!start || end <= start)
	{
		dtrace("[module] No initrd in the device tree; no boot modules.");
		return;
	}

	const struct hzmod_header* hdr =
		(const struct hzmod_header*)(start + KERNEL_VIRT_BASE);
	if (hdr->magic != HZMOD_MAGIC)
	{
		dtrace("[module] Initrd at %#X is not a module archive.", (uintptr_t)start);
		return;
	}

	size_t count = hdr->count;
	if (count > MODULE_MAX)
		count = MODULE_MAX;

	for (size_t i = 0; i != count; ++i)
	{
		const struct hzmod_entry* e = &(hdr->entries[i]);
		if ((uint64_t)e->offset + e->size > end - start)
		{
			dtrace("[module] Entry %i overruns the archive; skipped.", (int)i);
			continue;
		}

		module_t* mod = &(mod_info[module_count]);
		mod->start = (uintptr_t)start + e->offset;
		mod->size = e->size;
		strncpy(mod->cmdline, e->cmdline, sizeof(mod->cmdline));
		++module_count;
	}

	dtrace("[module] %i boot module(s) in the archive.", (int)module_count);
}

size_t module_count_get()
{
	return module_count;
}

const module_t* module_get(size_t index)
{
	if (index >= module_count)
		return NULL;

	return &(mod_info[index]);
}
