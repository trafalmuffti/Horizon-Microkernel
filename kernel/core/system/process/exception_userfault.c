/* Horizon Microkernel - Hobby Operating System
 * Copyright (C) 2014 Wyatt Lindquist
 * 
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 * 
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 * 
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <system/exceptions.h>
#include <multitask/process.h>
#include <multitask/scheduler.h>
#include <ipc/service.h>
#include <system/internal.h>
#include <horizon/svc.h>
#include <horizon/status.h>
#include <multitask/process.h>
#include <horizon/msg.h>
#include <debug/log.h>

void exception_userfault(isr_t isr)
{
	thread_uid_t target_uid = scheduler_curr();
	dtrace("Process %i exited abnormally.", target_uid.pid);

	process_t* target = process_get(target_uid.pid);
	pid_t parent = (target) ? target->parent : 0;

	internal_tkill(target_uid);

	// Only a thread was killed, not the entire process.
	if (target_uid.tid != 0)
		return;

	// Announce the death to the parent and the process manager.
	// (A specific exception code would be better than HST_FAULT,
	// but the fault path does not currently surface one.)
	internal_notify_exit(target_uid.pid, parent, HST_FAULT);
}
