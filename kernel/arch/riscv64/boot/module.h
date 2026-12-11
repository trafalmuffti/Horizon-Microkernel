#pragma once

#include <stddef.h>
#include <stdint.h>

#include "meminfo.h" /* struct boot_info */

//! How many modules will be parsed by the kernel?
#define MODULE_MAX 10

typedef struct module module_t;
struct module
{
	uintptr_t start;
	size_t size;
	char cmdline[128];
};

void module_init(const struct boot_info* bli);
size_t module_count_get();
const module_t* module_get(size_t index);
