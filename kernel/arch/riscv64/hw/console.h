#pragma once

#include <stddef.h>
#include <stdint.h>

/* There is no VGA text buffer on QEMU's virt machine. The debug
 * console still wants a character grid to write into, so it gets
 * a scratch array in kernel BSS (see console.c); nothing ever
 * reads it back. The real debug output is the serial port. */
extern uint16_t __console_buffer[];

#define CONSOLE_ADDR   ((uintptr_t)__console_buffer)
#define CONSOLE_WIDTH  80U
#define CONSOLE_HEIGHT 25U

typedef uint16_t console_char_t;

enum console_color
{
	CONSOLE_COLOR_BLACK = 0x0,
	CONSOLE_COLOR_BLUE,
	CONSOLE_COLOR_GREEN,
	CONSOLE_COLOR_CYAN,
	CONSOLE_COLOR_RED,
	CONSOLE_COLOR_MAGENTA,
	CONSOLE_COLOR_BROWN,
	CONSOLE_COLOR_GRAY,
	CONSOLE_COLOR_BRIGHTER = (1 << 4)
};

static inline console_char_t console_format(char c)
{
	return (console_char_t)(c | (CONSOLE_COLOR_GRAY << 8));
}
