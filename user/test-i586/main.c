#include <horizon/ipc.h>
#include <sys/sched.h>
#include <sys/svc.h>
#include <sys/msg.h>
#include <sys/proc.h>
#include <sys/shm.h>
#include <sys/mman.h>
#include <horizon/shm.h>
#include <horizon/status.h>
#include <horizon/args.h>
#include <sys/mman.h>
#include <sys/shm.h>
#include <stdbool.h>
#include <string.h>
#include <malloc.h>

#include "../util-i586/msg.h"
#include "../vfsd-all/fs.h"

typedef struct elf_file_header elf_file_header_t;
struct __packed elf_file_header
{
	uint8_t fid[4];

	uint16_t type;
	uint16_t arch;
	uint32_t version;

	uint32_t entry;
	uint32_t pheader_offset;
	uint32_t sheader_offset;
	uint32_t flags;

	uint16_t size;
	uint16_t pheader_size;
	uint16_t pheader_count;
	uint16_t sheader_size;
	uint16_t sheader_count;
	uint16_t sheader_strtbl;
};

typedef struct elf_program_header elf_program_header_t;
struct __packed elf_program_header
{
	uint32_t type;
	uint32_t offset;
	uint32_t vaddr, paddr;

	uint32_t file_size;
	uint32_t mem_size;

	uint32_t flags;
	uint32_t align;
};

ipcport_t filesystem;
int screen, keyboard;

static inline uintptr_t addr_align(uintptr_t addr, size_t bound)
{
	return (addr & ~(bound-1));
}

static inline uintptr_t addr_align_next(uintptr_t addr, size_t bound)
{
	return addr_align(addr + bound-1, bound);
}

int open(const char* path)
{
	struct msg req;
	msg_create(&req, filesystem, VFS_OPEN);

	msg_attach_payload(&req, (void*)path, strlen(path)+1);

	send(&req);
	wait(req.to);

	struct msg res;
	recv(&res);

	return res.code;
}

/* Fetch one directory entry. The cursor is opaque: pass 0 first,
 * then the next cursor each reply returns. Returns the entry type
 * (0 = file, 1 = directory) or -1 when the listing is over or the
 * path cannot be listed. */
int readdir(const char* path, size_t cursor, char* name,
            size_t* size, size_t* next)
{
	struct msg req;
	msg_create(&req, filesystem, VFS_READDIR);

	msg_set_args(&req, 1, cursor);
	msg_attach_payload(&req, (void*)path, strlen(path)+1);

	send(&req);
	wait(req.to);

	struct msg res;
	msg_attach_payload(&res, name, 32);

	recv(&res);
	if (res.code < 0)
		return -1;

	*size = res.args[0];
	*next = res.args[1];

	return res.code;
}

int read(int fd, char* buffer, size_t size, size_t off)
{
	struct msg req;
	msg_create(&req, filesystem, VFS_READ);

	msg_set_args(&req, 3, fd, size, off);

	send(&req);
	wait(req.to);

	struct msg res;
	msg_attach_payload(&res, buffer, size);

	recv(&res);
	return res.code;
}

int write(int fd, char* buffer, size_t size, size_t off)
{
	struct msg req;
	msg_create(&req, filesystem, VFS_WRITE);

	msg_set_args(&req, 3, fd, size, off);
	msg_attach_payload(&req, buffer, size);

	send(&req);
	wait(req.to);

	struct msg res;
	recv(&res);

	return res.code;
}

void print(char* msg);

void print_num(size_t n)
{
	char tmp[16];
	int t = 0;
	if (!n)
		tmp[t++] = '0';
	while (n)
	{
		tmp[t++] = (char)('0' + (n % 10));
		n /= 10;
	}

	char buf[17];
	int i = 0;
	while (t)
		buf[i++] = tmp[--t];
	buf[i] = '\0';

	print(buf);
}

/* ------------------------------------------------------------------ */
/* load: a userspace ELF loader.                                       */
/*                                                                     */
/* The kernel only loads boot modules. load does the same job from     */
/* userspace: spawn an empty process, stage each PT_LOAD segment in    */
/* freshly mapped pages, fill them from the file, and grant the pages  */
/* to the child at the segment's address. A zeroed page carrying the   */
/* command line goes to HORIZON_ARGS_ADDR, exactly as the kernel's     */
/* boot loader arranges, so crt0 hands main() its argc/argv. Then      */
/* launch starts the child's main thread at the ELF entry point.       */
/* ------------------------------------------------------------------ */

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

#define LOAD_PHDR_MAX   16
#define LOAD_SCRATCH    ((uintptr_t)0x60000000)

static uintptr_t load_scratch = LOAD_SCRATCH;

static bool read_full(int fd, void* buf, size_t size, size_t off)
{
	char* dst = (char*)buf;
	while (size)
	{
		size_t chunk = (size > 2048) ? 2048 : size;
		size_t res = read(fd, dst, chunk, off);
		if (res == (size_t)-1 || res == 0)
			return false;

		dst += res;
		off += res;
		size -= res;
	}

	return true;
}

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

bool load_program(const char* path, const char* cmdline)
{
	int fd = open(path);
	if (fd == -1)
	{
		print("File not found.");
		return false;
	}

	elf32_ehdr_t eh;
	if (!read_full(fd, &eh, sizeof(eh), 0) ||
	    memcmp(eh.ident, "\177ELF", 4) != 0 ||
	    eh.ident[4] != 1 || eh.machine != 3 ||
	    eh.phnum == 0 || eh.phnum > LOAD_PHDR_MAX)
	{
		print("Not a Horizon executable.");
		return false;
	}

	elf32_phdr_t ph[LOAD_PHDR_MAX];
	if (!read_full(fd, ph, sizeof(elf32_phdr_t) * eh.phnum, eh.phoff))
	{
		print("Cannot read that file.");
		return false;
	}

	pid_t pid = spawn();
	if (pid <= 0)
	{
		print("Cannot create a process.");
		return false;
	}

	bool ok = true;
	for (size_t i = 0; ok && i != eh.phnum; ++i)
	{
		if (ph[i].type != PT_LOAD || ph[i].memsz == 0)
			continue;

		uintptr_t start = ph[i].vaddr & ~(uintptr_t)0xFFF;
		uintptr_t end = (ph[i].vaddr + ph[i].memsz + 0xFFF) & ~(uintptr_t)0xFFF;
		size_t span = end - start;

		if (vmap((void*)load_scratch, span) == NULL)
		{
			ok = false;
			break;
		}

		memset((void*)load_scratch, 0, span);
		if (ph[i].filesz &&
		    !read_full(fd, (void*)(load_scratch + (ph[i].vaddr - start)),
		               ph[i].filesz, ph[i].offset))
		{
			ok = false;
			break;
		}

		uint8_t prot = (ph[i].flags & PF_W) ? SPROT_WRITE : SPROT_READ;
		if (!grant_pages(pid, load_scratch, start, span, prot))
		{
			ok = false;
			break;
		}

		load_scratch += span;
	}

	/* The arguments page, mirroring the kernel's boot loader. */
	if (ok)
	{
		if (vmap((void*)load_scratch, 4096) == NULL)
			ok = false;
		else
		{
			memset((void*)load_scratch, 0, 4096);
			strncpy((char*)load_scratch, cmdline, 4095);

			if (!grant_pages(pid, load_scratch, HORIZON_ARGS_ADDR,
			                 4096, SPROT_WRITE))
				ok = false;

			load_scratch += 4096;
		}
	}

	if (ok && launch(pid, eh.entry) < 0)
		ok = false;

	if (!ok)
	{
		kill(pid);
		print("Cannot load that file.");
		return false;
	}

	print("Started process ");
	print_num(pid);
	print(".");
	return true;
}

void print(char* msg)
{
	write(screen, msg, strlen(msg)+1, 0);
}

int main()
{
	while ((filesystem = svcid(SVC_VFS)) == 0);

	while ((screen = open("/dev/tty")) == -1);
	print("Shell connected to TTY.\n");

	while ((keyboard = open("/dev/kbd")) == -1);
	print("Shell connected to keyboard.\n");

	char input_buffer[256];
	size_t input_pos = 0;

	while (true)
	{
		memset(input_buffer, 0, 256);
		input_pos = 0;

		/* Report child exits the kernel has queued for us, so a
		 * notice is never mistaken for a service reply later. */
		while (peek() != (size_t)-1)
		{
			static char drain_buf[2048];
			struct msg notice;
			memset(&notice, 0, sizeof(notice));
			msg_attach_payload(&notice, drain_buf, sizeof(drain_buf));

			if (recv(&notice) < 0)
				break;

			pid_t cpid;
			hstatus_t cstatus;
			if (status_notice(&notice, &cpid, &cstatus))
			{
				print("Process ");
				print_num(cpid);
				print(" exited with status ");
				print_num(cstatus);
				print(".\n");
			}
		}

		print("$> ");

		char last_key = '\0';
		while (last_key != '\n')
		{
			while (read(keyboard, &last_key, 1, 0) < 1);

			char show_key = last_key;
			if (show_key < 32)
			{
				if (show_key == '\b' && input_pos)
				{
					input_pos -= 1;
					print("\b");
				}

				show_key = '\0';
			}

			if (input_pos >= 255)
				continue;

			if (show_key != '\0')
			{
				input_buffer[input_pos++] = show_key;

				char key_str[] = { show_key, '\0' };
				print(key_str);
			}
		}

		input_buffer[input_pos] = '\0';
		char* cmd = input_buffer;

		char* arg = strchr(input_buffer, ' ');
		if (arg)
		{
			*arg = '\0';
			arg += 1;
		}

		print("\n");
		if (strcmp(cmd, "read") == 0)
		{
			if (arg)
			{
				int fd = open(arg);
				if (fd != -1)
				{
					char* buffer = malloc(2048);
					memset(buffer, 0, 2048);
					print("reading...\n");

					size_t res = read(fd, buffer, 2048, 0);
					if (res == -1)
						print("Error.");
					else if (!res)
						print("Nothing to read.");
					else
						print(buffer);

					free(buffer);
				}
				else
				{
					print("File not found.");
				}
			}
		}
		else if (strcmp(cmd, "dc") == 0)
		{
			if (arg)
			{
				size_t cursor = 0;
				bool any = false;
				while (true)
				{
					char name[32] = {0};
					size_t size = 0, next = 0;
					int type = readdir(arg, cursor, name, &size, &next);
					if (type < 0)
						break;

					any = true;
					print(name);
					if (type == 1)
						print("/");
					else
					{
						print(" (");
						print_num(size);
						print(" bytes)");
					}
					print("\n");

					cursor = next;
				}

				if (!any)
					print("Cannot list that directory.");
			}
			else
			{
				print("Usage: dc <directory>");
			}
		}
		else if (strcmp(cmd, "help") == 0)
		{
			print("Commands:\n");
			print("  help           Show this list.\n");
			print("  read <file>    Print a file's contents.\n");
			print("  dc <directory> List a directory's contents.\n");
			print("  load <file>    Run an executable file.\n");
			print("  clear          Clear the screen.\n");
		}
		else if (strcmp(cmd, "load") == 0)
		{
			if (arg)
			{
				/* The path is the first word; the whole argument
				 * string (path plus any arguments) becomes the
				 * child's command line. */
				char path[128];
				size_t n = 0;
				while (arg[n] && arg[n] != ' ' && n < sizeof(path)-1)
				{
					path[n] = arg[n];
					++n;
				}
				path[n] = '\0';

				load_program(path, arg);
			}
			else
			{
				print("Usage: load <file> [arguments]");
			}
		}
		else if (strcmp(cmd, "clear") == 0)
		{
			print("\e[2J");
			continue;
		}
		else
		{
			print("Unknown command '");
			print(cmd);
			print("'.");
		}

		print("\n");
	}

	for (;;);
	return 0;
}
