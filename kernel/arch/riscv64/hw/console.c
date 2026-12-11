#include "console.h"

/* Backing store for the debug console's character grid; see
 * console.h for why this exists on a machine with no VGA. */
uint16_t __console_buffer[CONSOLE_WIDTH * CONSOLE_HEIGHT];
