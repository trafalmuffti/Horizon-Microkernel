#include <horizon/args.h>
#include <stddef.h>

int    horizon_argc = 0;
char** horizon_argv = NULL;

static char* argv_store[HORIZON_ARGS_MAX + 1];

void horizon_args_init(void)
{
	char* s = (char*)HORIZON_ARGS_ADDR;
	int argc = 0;

	while (*s && argc < HORIZON_ARGS_MAX)
	{
		while (*s == ' ' || *s == '\t')
			++s;
		if (!*s)
			break;

		argv_store[argc++] = s;

		while (*s && *s != ' ' && *s != '\t')
			++s;
		if (*s)
			*s++ = '\0';
	}

	argv_store[argc] = NULL;
	horizon_argc = argc;
	horizon_argv = argv_store;
}
