#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#define PAGING_PAGE_SIZE 4096

/* Sv39: three levels, 512 entries each. A paging_dir is the root
 * (level 2) table. Directory pointers in this port are physical
 * addresses, as on i586; the tables themselves are reached
 * through the physical-memory alias (see paging.c). */
#define PAGING_TBL_PAGE_MAX 512
#define PAGING_DIR_TBL_MAX  512

typedef enum paging_flags PAGING_FLAGS;
enum paging_flags
{
	PAGING_FLAG_WRITE   = 0x1, //< Read-Write access.
	PAGING_FLAG_USER    = 0x2, //< U-mode access.
	PAGING_FLAG_FORCE   = 0x4  //< Overwrite the previous mapping, if it exists.
};

typedef struct paging_dir paging_dir_t;
struct paging_dir
{
	uint64_t entries[PAGING_DIR_TBL_MAX];
};

void paging_dir_load(const paging_dir_t* dir);
bool paging_dir_is_active(const paging_dir_t* dir);

void paging_tempmap_init();
void paging_init();

paging_dir_t* paging_dir_create();
void paging_dir_destroy(paging_dir_t* dir);

bool  paging_map(paging_dir_t* dir, uintptr_t virt, const void* phys, PAGING_FLAGS flags);
void* paging_map_temp(const void* phys);
void  paging_unmap(paging_dir_t* dir, uintptr_t virt);

bool  paging_is_mapped(const paging_dir_t* dir, uintptr_t virt);
void* paging_mapping_get(const paging_dir_t* dir, uintptr_t virt);

paging_dir_t* kernel_pgdir();
