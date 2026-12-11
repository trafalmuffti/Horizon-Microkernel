#include <system/internal.h>
#include <multitask/process.h>
#include <ipc/port.h>
#include <horizon/status.h>

/*
 * Announce a process's death, with its exit status.
 *
 * The only recipient is the parent: it gets an HST_NOTICE_CODE
 * message from the kernel (args: dead pid, status) at its main
 * thread, if it still exists and has room in its message queue.
 * The kernel names no server here - a process manager, if one
 * exists, learns exit statuses the same way anyone else does,
 * by being the parent.
 */
void internal_notify_exit(pid_t pid, pid_t parent, msgdata_t status)
{
	msgdata_t data[MSG_ARGC] = { pid, status, 0 };

	if (parent > 1)
	{
		process_t* parent_proc = process_get(parent);
		if (parent_proc &&
		    parent_proc->msg_info.count < PROCESS_MESSAGE_MAX)
		{
			thread_uid_t parent_uid = { .pid = parent, .tid = 0 };
			if (thread_get(parent_uid))
				internal_ksend(port_from_uid(parent_uid),
				               HST_NOTICE_CODE, data);
		}
	}
}
