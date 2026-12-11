#pragma once

#include <sw/int/frame.h>
#include <stdint.h>

//! Arch-specific task info.
typedef struct task_info task_info_t;
struct task_info
{
	uintptr_t entry;
	uintptr_t stack;
	int_frame_t frame;
};

void task_init(task_info_t* info);
void task_start(task_info_t* info);
void task_switch(task_info_t* curr, task_info_t* next);
void task_preserve(task_info_t* info);
