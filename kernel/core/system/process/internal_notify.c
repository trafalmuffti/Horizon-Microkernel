#include <system/internal.h>
#include <multitask/process.h>
#include <ipc/port.h>
#include <ipc/service.h>
#include <horizon/status.h>
#include <horizon/svc.h>

/*
 * Announce a process's death, with its exit status.
 *
 * The parent gets an HST_NOTICE_CODE message from the kernel
 * (args: dead pid, status) at its main thread, if it still exists
 * and has room in its message queue. SVC_PROCMGR gets the same
 * facts in its usual notice (code SVC_PROCMGR, args extended with
 * the status in args[1]).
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

	ipcport_t svc_port = service_get(SVC_PROCMGR);
	if (svc_port)
		internal_ksend(svc_port, SVC_PROCMGR, data);
}
