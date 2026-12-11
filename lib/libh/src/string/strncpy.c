#include <string.h>

char* strncpy(char* dst, const char* src, size_t n)
{
	char* s = dst;

	while (n && *src)
	{
		*s++ = *src++;
		--n;
	}

	while (n)
	{
		*s++ = 0;
		--n;
	}

	return dst;
}
