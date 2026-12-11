/* Minimal flattened-device-tree reader.
 *
 * Just enough of the FDT format to answer the three questions the
 * boot code has: where is RAM (/memory), where did the bootloader
 * put the initrd (/chosen), and how fast is the time counter
 * (/cpus). The tree is walked from the top for every query; boot
 * happens once, so nobody minds.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

//! Point the reader at the tree (a physical address, as handed
//! over by the firmware). Returns false if the magic is wrong.
bool fdt_init(uintptr_t dtb_phys);

//! The physical address of the tree, for other boot code.
uintptr_t fdt_root_phys(void);

//! Find a property of the node at @path (e.g. "/chosen"). Node
//! names match without their unit address ("/memory" matches
//! "/memory@80000000"). On success returns true and stores the
//! property's address (in kernel virtual space) and length.
bool fdt_getprop(const char* path, const char* name,
                 const void** out, size_t* len);

//! Big-endian readers for property data.
uint32_t fdt_u32(const void* cell);
uint64_t fdt_u64(const void* cell);
