#pragma once

#include <stdint.h>

/*
 * Program arguments for Horizon user processes.
 *
 * The Horizon loader has no argv convention of its own, so the kernel
 * copies each boot module's Multiboot command line into one page of the
 * new process at this fixed address (immediately below the 0x1000000
 * load base). The page is always mapped - zeroed when the module had
 * no command line - so user code may read it unconditionally.
 * crt0 tokenises the string in place and passes argc/argv to main().
 */
#define HORIZON_ARGS_ADDR ((uintptr_t)0x00FFF000)
#define HORIZON_ARGS_MAX  16

extern int    horizon_argc;
extern char** horizon_argv;

/* Tokenise the argument page; called by crt0 before main(). */
void horizon_args_init(void);
