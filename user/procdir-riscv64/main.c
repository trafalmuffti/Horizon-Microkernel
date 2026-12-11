/*
 * procdir - the process directory.
 *
 * The kernel loads this program alone, as the first boot module,
 * and hands it the remaining modules as data: a table page at
 * HORIZON_MODS_ADDR giving each module's physical location, size
 * and command line. Starting them is policy, and policy lives
 * here, not in the kernel: the directory starts each module in
 * list order, as its own child, with the module's command line as
 * its arguments page - the same spawn/grant/launch sequence the
 * shell's `load` performs, with the module image pmap'd in as the
 * byte source instead of a file.
 *
 * Afterwards the directory does a directory's work: it is the
 * parent of everything it started, so the kernel's exit notices
 * arrive here, and it logs each one. A process manager is just a
 * parent that pays attention.
 */

#include <horizon/ipc.h>
#include <horizon/args.h>
#include <horizon/bootmods.h>
#include <horizon/shm.h>
#include <horizon/status.h>
#include <sys/mman.h>
#include <sys/msg.h>
#include <sys/sched.h>
#include <sys/proc.h>
#include <sys/shm.h>
#include <malloc.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../util-i586/msg.h"

/* ── ELF structures ─────────────────────────────────────────────
 * The RISC-V port's modules are 64-bit executables, so this copy
 * of the directory parses both header layouts into a normalised
 * segment list (the i586 directory only ever sees 32-bit ones). */

typedef struct elf32_ehdr elf32_ehdr_t;
struct elf32_ehdr
{
	uint8_t  ident[16];
	uint16_t type;
	uint16_t machine;
	uint32_t version;
	uint32_t entry;
	uint32_t phoff;
	uint32_t shoff;
	uint32_t flags;
	uint16_t ehsize;
	uint16_t phentsize;
	uint16_t phnum;
	uint16_t shentsize;
	uint16_t shnum;
	uint16_t shstrndx;
};

typedef struct elf32_phdr elf32_phdr_t;
struct elf32_phdr
{
	uint32_t type;
	uint32_t offset;
	uint32_t vaddr;
	uint32_t paddr;
	uint32_t filesz;
	uint32_t memsz;
	uint32_t flags;
	uint32_t align;
};

typedef struct elf64_ehdr elf64_ehdr_t;
struct elf64_ehdr
{
	uint8_t  ident[16];
	uint16_t type;
	uint16_t machine;
	uint32_t version;
	uint64_t entry;
	uint64_t phoff;
	uint64_t shoff;
	uint32_t flags;
	uint16_t ehsize;
	uint16_t phentsize;
	uint16_t phnum;
	uint16_t shentsize;
	uint16_t shnum;
	uint16_t shstrndx;
};

typedef struct elf64_phdr elf64_phdr_t;
struct elf64_phdr
{
	uint32_t type;
	uint32_t flags;
	uint64_t offset;
	uint64_t vaddr;
	uint64_t paddr;
	uint64_t filesz;
	uint64_t memsz;
	uint64_t align;
};

/* One loadable segment, whichever class the file was. */
typedef struct segment segment_t;
struct segment
{
	uint32_t  type;
	uint32_t  flags;
	uintptr_t offset;
	uintptr_t vaddr;
	size_t    filesz;
	size_t    memsz;
};

#define PT_LOAD 1
#define PF_W    2

#define PHDR_MAX 16

/* Where module images are pmap'd in, and where grant staging
 * pages are vmap'd. Both cursors only move up. */
#define MOD_VIEW_BASE ((uintptr_t)0x50000000)
#define STAGE_BASE    ((uintptr_t)0x60000000)

static uintptr_t mod_view = MOD_VIEW_BASE;
static uintptr_t stage    = STAGE_BASE;

static bool grant_pages(pid_t pid, uintptr_t src, uintptr_t dest,
                        size_t size, uint8_t prot)
{
	struct shm info = {0};
	info.to   = (ipcport_t)pid;
	info.addr = (void*)src;
	info.size = size;
	info.prot = prot;

	return grant(&info, dest) >= 0;
}

/*
 * start_module - load one boot module from its physical image and
 * launch it as a child of the directory. Returns the new PID, or 0
 * if the image is not a loadable executable.
 */
static pid_t start_module(const struct horizon_modent* mod)
{
	/* Bring the image into our own address space. The module's
	 * physical start need not be page-aligned, so map from the
	 * containing page and keep the offset. */
	uintptr_t phys_base = mod->start & ~(uintptr_t)0xFFF;
	size_t    offset    = (size_t)(mod->start - phys_base);
	size_t    span_all  = (offset + mod->size + 0xFFF) & ~(size_t)0xFFF;

	if (pmap((void*)mod_view, phys_base, span_all) == NULL)
		return 0;

	const uint8_t* img = (const uint8_t*)(mod_view + offset);
	mod_view += span_all;

	segment_t segs[PHDR_MAX];
	size_t    seg_count = 0;
	uintptr_t entry     = 0;

	const uint8_t* ident = img;
	if (mod->size < sizeof(elf64_ehdr_t) ||
	    memcmp(ident, "\177ELF", 4) != 0)
		return 0;

	if (ident[4] == 2) /* 64-bit */
	{
		const elf64_ehdr_t* eh = (const elf64_ehdr_t*)img;
		if (eh->machine != 243 ||
		    eh->phnum == 0 || eh->phnum > PHDR_MAX ||
		    eh->phoff + (size_t)eh->phnum * sizeof(elf64_phdr_t) > mod->size)
			return 0;

		entry     = (uintptr_t)eh->entry;
		seg_count = eh->phnum;
		const elf64_phdr_t* ph = (const elf64_phdr_t*)(img + eh->phoff);
		for (size_t i = 0; i != seg_count; ++i)
		{
			segs[i].type   = ph[i].type;
			segs[i].flags  = ph[i].flags;
			segs[i].offset = (uintptr_t)ph[i].offset;
			segs[i].vaddr  = (uintptr_t)ph[i].vaddr;
			segs[i].filesz = (size_t)ph[i].filesz;
			segs[i].memsz  = (size_t)ph[i].memsz;
		}
	}
	else if (ident[4] == 1) /* 32-bit */
	{
		const elf32_ehdr_t* eh = (const elf32_ehdr_t*)img;
		if (eh->machine != 3 ||
		    eh->phnum == 0 || eh->phnum > PHDR_MAX ||
		    eh->phoff + (size_t)eh->phnum * sizeof(elf32_phdr_t) > mod->size)
			return 0;

		entry     = (uintptr_t)eh->entry;
		seg_count = eh->phnum;
		const elf32_phdr_t* ph = (const elf32_phdr_t*)(img + eh->phoff);
		for (size_t i = 0; i != seg_count; ++i)
		{
			segs[i].type   = ph[i].type;
			segs[i].flags  = ph[i].flags;
			segs[i].offset = (uintptr_t)ph[i].offset;
			segs[i].vaddr  = (uintptr_t)ph[i].vaddr;
			segs[i].filesz = (size_t)ph[i].filesz;
			segs[i].memsz  = (size_t)ph[i].memsz;
		}
	}
	else
		return 0;

	pid_t pid = spawn();
	if (pid <= 0)
		return 0;

	bool ok = true;
	for (size_t i = 0; ok && i != seg_count; ++i)
	{
		if (segs[i].type != PT_LOAD || segs[i].memsz == 0)
			continue;
		if (segs[i].offset + segs[i].filesz > mod->size)
		{
			ok = false;
			break;
		}

		uintptr_t start = segs[i].vaddr & ~(uintptr_t)0xFFF;
		uintptr_t end =
			(segs[i].vaddr + segs[i].memsz + 0xFFF) & ~(uintptr_t)0xFFF;
		size_t span = end - start;

		if (vmap((void*)stage, span) == NULL)
		{
			ok = false;
			break;
		}

		memset((void*)stage, 0, span);
		if (segs[i].filesz)
			memcpy((void*)(stage + (segs[i].vaddr - start)),
			       img + segs[i].offset, segs[i].filesz);

		uint8_t prot = (segs[i].flags & PF_W) ? SPROT_WRITE : SPROT_READ;
		if (!grant_pages(pid, stage, start, span, prot))
		{
			ok = false;
			break;
		}

		stage += span;
	}

	/* The arguments page, exactly as the kernel's boot loader
	 * arranges for the directory itself: the module's command
	 * line, tokenised by the child's crt0. */
	if (ok)
	{
		if (vmap((void*)stage, 4096) == NULL)
			ok = false;
		else
		{
			memset((void*)stage, 0, 4096);
			strncpy((char*)stage, mod->cmdline, 4095);

			if (!grant_pages(pid, stage, HORIZON_ARGS_ADDR,
			                 4096, SPROT_WRITE))
				ok = false;

			stage += 4096;
		}
	}

	if (ok && launch(pid, entry) < 0)
		ok = false;

	if (!ok)
	{
		kill(pid);
		return 0;
	}

	return pid;
}

int main(int argc, char** argv)
{
	(void)argc;
	(void)argv;

	const struct horizon_mods* mods =
		(const struct horizon_mods*)HORIZON_MODS_ADDR;

	printf("[procdir] Process directory: %u module(s) handed over.\n",
	       (unsigned)mods->count);

	for (uint32_t i = 0; i != mods->count; ++i)
	{
		const struct horizon_modent* mod = &mods->entries[i];
		pid_t pid = start_module(mod);

		if (pid)
			printf("[procdir] Started process %d: %s\n", (int)pid,
			       mod->cmdline[0] ? mod->cmdline : "(no command line)");
		else
			printf("[procdir] Module %u is not a loadable "
			       "executable; skipped.\n", (unsigned)i);
	}

	printf("[procdir] Startup complete.\n");

	/* Directory duty: collect the exit notices of our children
	 * and log them. Anything else addressed to us is dropped.
	 * recv is non-blocking in Horizon (an empty queue returns
	 * ENOTAVAIL at once), so waiting is peek-and-yield, the same
	 * idiom the shell uses at its prompt; a bare recv loop would
	 * spin and starve the very processes being supervised. */
	static char drain_buf[2048];
	for (;;)
	{
		if (peek() == (size_t)-1)
		{
			yield();
			continue;
		}

		struct msg notice;
		memset(&notice, 0, sizeof(notice));
		msg_attach_payload(&notice, drain_buf, sizeof(drain_buf));

		if (recv(&notice) < 0)
			continue;

		pid_t dead;
		hstatus_t status;
		if (status_notice(&notice, &dead, &status))
			printf("[procdir] Process %d exited with status %d.\n",
			       (int)dead, (int)status);
	}
}
