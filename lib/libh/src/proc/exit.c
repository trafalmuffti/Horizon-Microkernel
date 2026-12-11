#include <internal/syscall.h>
#include <internal/errno.h>
#include <horizon/status.h>
#include <horizon/ipc.h>
#include <sys/proc.h>
#include <errno.h>

/*
 * Terminate the calling process, reporting 'status' first.
 *
 * The status travels with the kill syscall; the kernel forwards it
 * to the parent (and SVC_PROCMGR) in an HST_NOTICE_CODE message
 * before destroying the process. crt0 calls this with main's
 * return value, so returning from main is exiting with that status.
 */
void exit(hstatus_t status)
{
	syscall(SYS_kill, PID_SELF, status);

	/* kill(PID_SELF) does not return on success. */
	for (;;)
		syscall(SYS_yield);
}

bool status_notice(const struct msg* msg, pid_t* pid, hstatus_t* status)
{
	if (!msg || msg->from != IPORT_KERNEL || msg->code != HST_NOTICE_CODE)
		return false;

	if (pid)
		*pid = (pid_t)msg->args[0];
	if (status)
		*status = (hstatus_t)msg->args[1];

	return true;
}
