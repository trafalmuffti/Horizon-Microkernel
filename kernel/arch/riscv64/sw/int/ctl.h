#pragma once

#include <stdbool.h>
#include <stdint.h>

#define SSTATUS_SIE (1ULL << 1)

static inline void int_enable()
{
	__asm ("csrsi sstatus, 2" ::: "memory");
}

static inline void int_disable()
{
	__asm ("csrci sstatus, 2" ::: "memory");
}

static inline bool int_is_enabled()
{
	uint64_t sstatus;
	__asm ("csrr %0, sstatus" : "=r"(sstatus));
	return !!(sstatus & SSTATUS_SIE);
}

void int_init();
