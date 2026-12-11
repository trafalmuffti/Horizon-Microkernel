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

/* ── ELF structures (mirrors the shell's loader) ────────────────── */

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

	const elf32_ehdr_t* eh = (const elf32_ehdr_t*)img;
	if (mod->size < sizeof(elf32_ehdr_t) ||
	    memcmp(eh->ident, "\177ELF", 4) != 0 ||
	    eh->ident[4] != 1 || eh->machine != 3 ||
	    eh->phnum == 0 || eh->phnum > PHDR_MAX ||
	    eh->phoff + (size_t)eh->phnum * sizeof(elf32_phdr_t) > mod->size)
		return 0;

	const elf32_phdr_t* ph = (const elf32_phdr_t*)(img + eh->phoff);

	pid_t pid = spawn();
	if (pid <= 0)
		return 0;

	bool ok = true;
	for (size_t i = 0; ok && i != eh->phnum; ++i)
	{
		if (ph[i].type != PT_LOAD || ph[i].memsz == 0)
			continue;
		if (ph[i].offset + ph[i].filesz > mod->size)
		{
			ok = false;
			break;
		}

		uintptr_t start = ph[i].vaddr & ~(uintptr_t)0xFFF;
		uintptr_t end =
			(ph[i].vaddr + ph[i].memsz + 0xFFF) & ~(uintptr_t)0xFFF;
		size_t span = end - start;

		if (vmap((void*)stage, span) == NULL)
		{
			ok = false;
			break;
		}

		memset((void*)stage, 0, span);
		if (ph[i].filesz)
			memcpy((void*)(stage + (ph[i].vaddr - start)),
			       img + ph[i].offset, ph[i].filesz);

		uint8_t prot = (ph[i].flags & PF_W) ? SPROT_WRITE : SPROT_READ;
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

	if (ok && launch(pid, eh->entry) < 0)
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
