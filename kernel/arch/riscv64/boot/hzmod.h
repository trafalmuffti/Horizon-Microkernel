/* The module bundle format for the RISC-V port.
 *
 * RISC-V has no Multiboot: QEMU hands the kernel a single initrd
 * blob, so the boot modules travel inside one archive. The layout
 * is a header, a table of entries, then the module images:
 *
 *   uint32  magic    "HZMD"
 *   uint32  count
 *   entry[count]:
 *     uint32  offset   from the start of the archive
 *     uint32  size
 *     char    cmdline[128]
 *   ... module images at their offsets ...
 *
 * The host-side packer is tools/pack_modules.py in this directory.
 */

#pragma once

#include <stdint.h>

#define HZMOD_MAGIC 0x444D5A48 /* "HZMD" */

struct hzmod_entry
{
	uint32_t offset;
	uint32_t size;
	char cmdline[128];
};

struct hzmod_header
{
	uint32_t magic;
	uint32_t count;
	struct hzmod_entry entries[];
};
