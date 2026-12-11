#ifndef _HORIZON_STATUS_H
#define _HORIZON_STATUS_H

#include <horizon/msg.h>
#include <horizon/types.h>
#include <stdbool.h>

/*
 * Exit status codes for Horizon processes.
 *
 * A process reports one of these when it terminates: exit(status)
 * passes it to the kernel with the kill syscall, and the kernel
 * forwards it to the process's parent (and to SVC_PROCMGR) in an
 * exit notice before the process is destroyed. See exit() in
 * <sys/proc.h>.
 *
 * Codes 0-63 are for the process itself to report. The kernel
 * assigns the last two when a process did not exit on its own.
 */
typedef enum hstatus hstatus_t;
enum hstatus
{
	HST_OK          = 0,  /* Success. */
	HST_ERROR       = 1,  /* Generic failure. */
	HST_USAGE       = 2,  /* Bad arguments or usage. */
	HST_NOT_FOUND   = 3,  /* File, device or name not found. */
	HST_IO_ERROR    = 4,  /* Hardware or I/O failure. */
	HST_NO_SERVICE  = 5,  /* A required service is unavailable. */
	HST_RESOLVE     = 6,  /* Name resolution failed. */
	HST_TIMEOUT     = 7,  /* An operation timed out. */
	HST_UNREACHABLE = 8,  /* Host or network unreachable. */

	HST_KILLED      = 126, /* Terminated by another process (kernel). */
	HST_FAULT       = 127  /* Terminated by a fault (kernel). */
};

/*
 * Exit notices arrive as a message from IPORT_KERNEL with this code.
 * args[0] is the dead process's PID, args[1] its hstatus_t.
 */
#define HST_NOTICE_CODE ((msgdata_t)-1)

/* Check whether a received message is an exit notice, and unpack it. */
bool status_notice(const struct msg* msg, pid_t* pid, hstatus_t* status);

#endif
