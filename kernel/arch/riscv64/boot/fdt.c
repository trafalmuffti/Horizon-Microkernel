#include "fdt.h"
#include "../arch.h"
#include <string.h>

#define FDT_MAGIC 0xD00DFEEDU

#define FDT_BEGIN_NODE 1
#define FDT_END_NODE   2
#define FDT_PROP       3
#define FDT_NOP        4
#define FDT_END        9

struct fdt_header
{
	uint32_t magic;
	uint32_t totalsize;
	uint32_t off_dt_struct;
	uint32_t off_dt_strings;
	uint32_t off_mem_rsvmap;
	uint32_t version;
	uint32_t last_comp_version;
	uint32_t boot_cpuid_phys;
	uint32_t size_dt_strings;
	uint32_t size_dt_struct;
};

static uintptr_t dtb_phys = 0;

static uint32_t be32(const void* p)
{
	const uint8_t* b = (const uint8_t*)p;
	return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) |
	       ((uint32_t)b[2] << 8) | (uint32_t)b[3];
}

uint32_t fdt_u32(const void* cell)
{
	return be32(cell);
}

uint64_t fdt_u64(const void* cell)
{
	return ((uint64_t)be32(cell) << 32) | be32((const uint8_t*)cell + 4);
}

bool fdt_init(uintptr_t phys)
{
	dtb_phys = phys;
	if (!phys)
		return false;

	const struct fdt_header* hdr =
		(const struct fdt_header*)(phys + KERNEL_VIRT_BASE);
	return be32(&hdr->magic) == FDT_MAGIC;
}

uintptr_t fdt_root_phys(void)
{
	return dtb_phys;
}

/* Compare a node name from the tree (possibly "name@unit") with a
 * path component. */
static bool name_matches(const char* tree_name, const char* want,
                         size_t want_len)
{
	size_t i = 0;
	while (i != want_len)
	{
		if (tree_name[i] != want[i])
			return false;
		++i;
	}
	return tree_name[i] == '\0' || tree_name[i] == '@';
}

bool fdt_getprop(const char* path, const char* name,
                 const void** out, size_t* len)
{
	if (!dtb_phys)
		return false;

	const uint8_t* base = (const uint8_t*)(dtb_phys + KERNEL_VIRT_BASE);
	const struct fdt_header* hdr = (const struct fdt_header*)base;
	const uint8_t* strings = base + be32(&hdr->off_dt_strings);
	const uint8_t* p = base + be32(&hdr->off_dt_struct);
	const uint8_t* end = p + be32(&hdr->size_dt_struct);

	/* The path is matched component by component against a stack
	 * of node names; depth tracks where we are in the tree. */
	char stack[8][64];
	int depth = 0;
	bool in_target = false;

	/* Split the wanted path once: components in order. */
	char want[8][64];
	int want_depth = 0;
	{
		const char* s = path;
		while (*s && want_depth != 8)
		{
			while (*s == '/')
				++s;
			if (!*s)
				break;
			size_t i = 0;
			while (*s && *s != '/' && i != 63)
				want[want_depth][i++] = *s++;
			want[want_depth][i] = '\0';
			++want_depth;
		}
	}

	while (p < end)
	{
		uint32_t token = be32(p);
		p += 4;

		switch (token)
		{
			case FDT_BEGIN_NODE:
			{
				const char* node_name = (const char*)p;
				size_t nlen = strlen(node_name);
				p += (nlen + 4) & ~(size_t)3;

				if (depth < 8)
				{
					size_t cplen = nlen < 63 ? nlen : 63;
					memcpy(stack[depth], node_name, cplen);
					stack[depth][cplen] = '\0';
				}
				++depth;

				/* Are we inside the wanted node now? The root
				 * node (empty name) is depth 1 and matches a
				 * bare "/" path (want_depth 0). */
				in_target = false;
				if (depth - 1 == want_depth)
				{
					in_target = true;
					for (int i = 0; i != want_depth; ++i)
					{
						if (!name_matches(stack[i + 1], want[i],
						                  strlen(want[i])))
						{
							in_target = false;
							break;
						}
					}
					if (want_depth == 0)
						in_target = (depth == 1);
				}
				break;
			}

			case FDT_END_NODE:
				--depth;
				in_target = false;
				break;

			case FDT_PROP:
			{
				uint32_t plen = be32(p);
				uint32_t nameoff = be32(p + 4);
				p += 8;
				const char* prop_name = (const char*)(strings + nameoff);

				if (in_target && strcmp(prop_name, name) == 0)
				{
					*out = p;
					*len = plen;
					return true;
				}

				p += (plen + 3) & ~(size_t)3;
				break;
			}

			case FDT_NOP:
				break;

			case FDT_END:
				return false;

			default:
				return false;
		}
	}

	return false;
}
