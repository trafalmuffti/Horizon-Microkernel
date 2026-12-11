#include "paging.h"
#include "../arch.h"
#include <memory/physical.h>
#include <memory/region.h>
#include <util/addr.h>
#include <debug/log.h>
#include <debug/error.h>
#include <memory.h>

/* Sv39 paging.
 *
 * Layout follows the i586 port's shape: user spaces live below
 * KERNEL_VIRT_BASE, and every address space shares the kernel's
 * root entries at and above it. The kernel half is three 1 GiB
 * leaf entries aliasing all of physical memory at
 * KERNEL_VIRT_BASE + phys, which is what makes paging_map_temp()
 * a constant offset here instead of a remapped window — any
 * physical page is always reachable, in any address space.
 */

#define PTE_V 0x01
#define PTE_R 0x02
#define PTE_W 0x04
#define PTE_X 0x08
#define PTE_U 0x10
#define PTE_G 0x20
#define PTE_A 0x40
#define PTE_D 0x80

#define PTE_PPN(pte) (((pte) >> 10) & 0xFFFFFFFFFFULL)
#define ADDR_PPN(addr) (((uint64_t)(addr) >> 12) & 0xFFFFFFFFFFULL)

#define ROOT_INDEX(va) (((va) >> 30) & 0x1FF)
#define MID_INDEX(va)  (((va) >> 21) & 0x1FF)
#define LEAF_INDEX(va) (((va) >> 12) & 0x1FF)

#define KERNEL_ROOT_FIRST ROOT_INDEX(KERNEL_VIRT_BASE)

static paging_dir_t* kernel_dir = NULL;
static uintptr_t tempmap_addr = 0;

/* Tables are physical; touch them through the alias. */
static uint64_t* table_at(uint64_t pte)
{
	return (uint64_t*)((PTE_PPN(pte) << 12) + KERNEL_VIRT_BASE);
}

static uint64_t* root_at(const paging_dir_t* dir)
{
	return (uint64_t*)((uintptr_t)dir + KERNEL_VIRT_BASE);
}

static inline void flush_tlb(void)
{
	__asm ("sfence.vma" ::: "memory");
}

static inline void flush_tlb_addr(uintptr_t va)
{
	__asm ("sfence.vma x0, %0" :: "r"(va) : "memory");
}

void paging_tempmap_init()
{
	/* Kept for parity with the i586 port: the reservation accounts
	 * for two pages after the kernel image, even though the alias
	 * makes a remapped window unnecessary. */
	tempmap_addr = region_reserve(2 * PAGING_PAGE_SIZE);
}

void* paging_map_temp(const void* phys)
{
	dassert(tempmap_addr);
	return (void*)((uintptr_t)phys + KERNEL_VIRT_BASE);
}

paging_dir_t* kernel_pgdir()
{
	return kernel_dir;
}

void paging_dir_load(const paging_dir_t* dir)
{
	uint64_t satp = (8ULL << 60) | ((uint64_t)(uintptr_t)dir >> 12);
	__asm ("csrw satp, %0" :: "r"(satp) : "memory");
	flush_tlb();
}

bool paging_dir_is_active(const paging_dir_t* dir)
{
	uint64_t satp;
	__asm ("csrr %0, satp" : "=r"(satp));
	return (satp & 0xFFFFFFFFFFULL) == ((uint64_t)(uintptr_t)dir >> 12);
}

/* Find the leaf entry for virt in dir, or NULL. When create is
 * set, missing tables are allocated (and inherit the mapping's
 * privilege flags, as the i586 port accumulates them). */
static uint64_t* leaf_entry(paging_dir_t* dir, uintptr_t virt,
                            PAGING_FLAGS flags, bool create)
{
	uint64_t* root = root_at(dir);
	uint64_t* entry = &(root[ROOT_INDEX(virt)]);

	for (int level = 0; level != 2; ++level)
	{
		if (!(*entry & PTE_V))
		{
			if (!create)
				return NULL;

			void* tbl = physical_alloc();
			memset((void*)((uintptr_t)tbl + KERNEL_VIRT_BASE), 0,
			       PAGING_PAGE_SIZE);
			*entry = (ADDR_PPN(tbl) << 10) | PTE_V;
		}
		else if (*entry & (PTE_R | PTE_W | PTE_X))
		{
			/* A large page already covers this address. */
			return NULL;
		}

		/* Pointer entries carry no permission bits at all:
		 * RISC-V reserves U (and A/D) on non-leaf PTEs and the
		 * walker faults if it finds them set -- unlike x86,
		 * where every level's U/S bit gates access. Only the
		 * leaf's U decides user accessibility. */

		entry = &(table_at(*entry)[level == 0 ? MID_INDEX(virt)
		                                      : LEAF_INDEX(virt)]);
	}

	return entry;
}

bool paging_map(paging_dir_t* dir, uintptr_t virt, const void* phys,
                PAGING_FLAGS flags)
{
	dassert(addr_align(virt, PAGING_PAGE_SIZE) == virt);
	dassert(addr_align((uintptr_t)phys, PAGING_PAGE_SIZE) == (uintptr_t)phys);

	if (!dir) dir = kernel_dir;
	dassert(dir);

	uint64_t* entry = leaf_entry(dir, virt, flags, true);
	dassert(entry);

	if ((*entry & PTE_V) && !(flags & PAGING_FLAG_FORCE))
		return false;

	uint64_t pte = (ADDR_PPN(phys) << 10) | PTE_V | PTE_R | PTE_A | PTE_D;
	if (flags & PAGING_FLAG_WRITE)
		pte |= PTE_W;
	if (flags & PAGING_FLAG_USER)
		pte |= PTE_U | PTE_X; /* No separate execute flag upstream. */
	*entry = pte;

	if (paging_dir_is_active(dir))
		flush_tlb_addr(virt);

	return true;
}

void paging_unmap(paging_dir_t* dir, uintptr_t virt)
{
	dassert(addr_align(virt, PAGING_PAGE_SIZE) == virt);

	if (!dir) dir = kernel_dir;
	dassert(dir);

	uint64_t* entry = leaf_entry(dir, virt, 0, false);
	if (!entry || !(*entry & PTE_V))
		return;

	void* frame = (void*)(PTE_PPN(*entry) << 12);
	*entry = 0;

	if (paging_dir_is_active(dir))
		flush_tlb_addr(virt);

	/* As on i586, unmapping releases the underlying page. */
	physical_release(frame);
}

bool paging_is_mapped(const paging_dir_t* dir, uintptr_t virt)
{
	dassert(addr_align(virt, PAGING_PAGE_SIZE) == virt);

	if (!dir) dir = (paging_dir_t*)kernel_dir;
	dassert(dir);

	uint64_t* entry = leaf_entry((paging_dir_t*)dir, virt, 0, false);
	return (entry && (*entry & PTE_V));
}

void* paging_mapping_get(const paging_dir_t* dir, uintptr_t virt)
{
	dassert(addr_align(virt, PAGING_PAGE_SIZE) == virt);

	if (!dir) dir = (paging_dir_t*)kernel_dir;
	dassert(dir);

	uint64_t* entry = leaf_entry((paging_dir_t*)dir, virt, 0, false);
	if (!entry || !(*entry & PTE_V))
		return NULL;

	return (void*)(PTE_PPN(*entry) << 12);
}

paging_dir_t* paging_dir_create()
{
	void* dir = physical_alloc();
	uint64_t* root = (uint64_t*)((uintptr_t)dir + KERNEL_VIRT_BASE);
	memset(root, 0, sizeof(paging_dir_t));

	/* Share the kernel half: copy the root entries at and above
	 * KERNEL_VIRT_BASE from the kernel's own directory. */
	if (kernel_dir)
	{
		uint64_t* kroot = root_at(kernel_dir);
		for (size_t i = KERNEL_ROOT_FIRST; i != PAGING_DIR_TBL_MAX; ++i)
			root[i] = kroot[i];
	}

	dtrace("Allocated new page directory at %p.", dir);
	return (paging_dir_t*)dir;
}

void paging_dir_destroy(paging_dir_t* dir)
{
	dassert(dir && dir != kernel_dir);

	uint64_t* root = root_at(dir);

	/* Only the user half is freed; the kernel half is shared. */
	for (size_t i = 0; i != KERNEL_ROOT_FIRST; ++i)
	{
		if (!(root[i] & PTE_V))
			continue;

		uint64_t* mid = table_at(root[i]);
		for (size_t j = 0; j != PAGING_TBL_PAGE_MAX; ++j)
		{
			if (!(mid[j] & PTE_V))
				continue;

			uint64_t* leaf = table_at(mid[j]);
			for (size_t k = 0; k != PAGING_TBL_PAGE_MAX; ++k)
			{
				if (leaf[k] & PTE_V)
					physical_release((void*)(PTE_PPN(leaf[k]) << 12));
			}
			physical_release((void*)(PTE_PPN(mid[j]) << 12));
		}
		physical_release((void*)(PTE_PPN(root[i]) << 12));
	}

	dtrace("Freed page directory at %p.", dir);
	physical_release(dir);
}

void paging_init()
{
	dassert(tempmap_addr);

	kernel_dir = paging_dir_create();
	uint64_t* root = root_at(kernel_dir);

	/* Alias all of physical memory into the kernel half with
	 * three 1 GiB leaves: devices below 1 GiB, the second GiB,
	 * and RAM in the third. Supervisor-only, globally shared. */
	for (uint64_t i = 0; i != 3; ++i)
	{
		uint64_t phys = i << 30;
		root[KERNEL_ROOT_FIRST + i] =
			((phys >> 12) << 10) | PTE_V | PTE_R | PTE_W | PTE_X |
			PTE_G | PTE_A | PTE_D;
	}

	paging_dir_load(kernel_dir);
	dtrace("Switched to main kernel page directory.");
}

