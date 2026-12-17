# System calls

Horizon has 21 system calls, and they are the entire kernel interface.
Everything else a program needs — files, devices, the network — is a
message sent to a server process over the IPC calls described here.

Programs normally use the libh wrappers (`#include <sys/proc.h>`,
`<sys/msg.h>`, `<sys/mman.h>`, `<sys/shm.h>`, `<sys/sched.h>`,
`<sys/svc.h>`, `<sys/io.h>`), which translate kernel error returns into
`errno` plus `-1`/`NULL`. This document describes the calls themselves.

## How a call is made

| | i586 | riscv64 |
|---|---|---|
| Trap | `int 0x95` | `ecall` |
| Call number | `eax` | `a7` |
| Arguments | `ebx`, `ecx`, `edx` | `a0`, `a1`, `a2` |
| Return value | `eax` | `a0` |

No call takes more than three arguments. Larger inputs (a message, a
share descriptor) are passed by pointer to a struct in the caller's
memory; the kernel checks the struct is mapped before reading it, so a
bad pointer earns an error, not a kernel fault.

Call numbers (`lib/libh/arch/<arch>/bits/syscall.h`, identical on both
architectures):

```
 0 spawn     5 yield    10 grant    15 peek     19 sysio
 1 launch    6 wait     11 share    16 drop     20 tscfreq
 2 dispatch  7 vmap     12 accept   17 svcown
 3 release   8 pmap     13 send     18 svcid
 4 kill      9 unmap    14 recv
```

## Returns and errors

A successful call returns whatever the call is documented to return
below (often 0). A failed call returns a small negative error code in
the same register:

```
ENONE       0   (success, where a call returns no value)
EPARAM     -1   a pointer argument is not mapped / not usable
EPRIV      -2   the caller lacks the privilege for this call
EADDR      -3   an address range is invalid or not as required
ESIZE      -4   a size is zero or not a page multiple
EALIGN     -5   an address is not page-aligned
ENOTAVAIL  -6   the target does not exist, or a queue is empty
EINVALID   -7   the argument names nothing meaningful
ENORES     -8   a fixed resource is exhausted (queue full, dest busy)
```

(The kernel's `syscalls.h` carries a FIXME that value returns and
error returns share one register; the codes above are chosen small
enough that the two never collide in practice.)

## Ports

Messages and memory transfers are addressed to **ports**
(`ipcport_t`, a 32-bit value). A port names a thread: it packs the
process ID, the thread ID, and the *version numbers* of both slots.
Because PIDs are reused, a versioned port stops resolving once its
process or thread dies — a stale port cannot accidentally reach a new
process that recycled the PID. A bare PID used as a port value is an
unversioned port to that process's main thread, and matches on PID
alone. Helpers in `<horizon/ipc.h>`:

- `IPORT_GLOBL(pid)` — a process's main thread, from anywhere
- `IPORT_LOCAL(tid)` — a thread inside the caller's own process
- `IPORT_ANY` — wildcard, accepted by `wait`
- `IPORT_KERNEL` — the kernel itself, as a message sender (below)

`PID_SELF` and `TID_SELF` are both 0 and mean "the caller".

## Processes and threads

Limits: 1024 processes system-wide, 64 threads per process. A process
is created empty — no threads, nothing mapped — by its parent, which
then grants it memory and launches it. A child inherits its parent's
privilege level (`PRIV_NONE` 0, `PRIV_SERVER` 1, `PRIV_DRIVER` 2);
there is no call to change privilege afterwards.

### `pid_t spawn()`
Create a child process of the caller and return its PID. The child
has no threads and cannot run until it is launched.

### `long launch(pid_t pid, uintptr_t entry)`
Start the main thread (TID 0) of a process at `entry`. The target must
have no threads yet (`EINVALID`), and the caller must be its parent or
hold a non-`PRIV_NONE` privilege (`EPRIV`).

In practice the caller first `vmap`s pages in its own space, fills
them (for a program, its ELF segments), `grant`s them to the child at
the addresses the program expects, writes an argument page, and only
then launches. The process directory and the shell's `load` command
both do exactly this.

### `tid_t dispatch(void* entry, void* stack)`
Create a new thread in the *caller's* process, starting at `entry`
with its stack pointer set to `stack`, and return its TID. The caller
must have mapped the stack itself beforehand.

### `long release(tid_t tid)`
End a thread. `tid` names a thread of the caller's process
(`TID_SELF` for the caller); the main thread cannot be released
(`EINVALID` — kill the process instead). Note the current
implementation terminates the *calling* thread after validating the
target; in practice threads end themselves with `release(TID_SELF)`.

### `long kill(pid_t pid)` — carries an exit status
Destroy a process: all its threads are removed from the scheduler and
its page directory is freed. The caller needs a privilege at least
equal to the target's (`EPRIV`). Killing yourself never returns.

The kernel-side call takes a second argument, the **exit status**,
which is delivered to the target's parent as an ordinary message:

- sender `IPORT_KERNEL`, code `HST_NOTICE_CODE` (all ones)
- `args[0]` = the dead process's PID, `args[1]` = the status

Only the parent is notified; the kernel names no other process (this
is deliberate — the kernel is server-agnostic). libh's
`status_notice()` helper recognises and decodes the notice. The two
libh entry points are `exit(status)`, which kills the caller with the
given status, and `kill(pid)`, which kills another process and reports
it as `HST_KILLED` (126). A process destroyed by a fault is reported
as `HST_FAULT` (127). Normal statuses are the `HST_*` values in
`<horizon/status.h>` (0 = OK, 1 = generic error, 2 = usage, …). There
are no zombies: the PID slot is freed immediately, and the version
counters in ports are what keep that safe.

## Scheduling

### `long yield()`
Give up the rest of the timeslice. This is also the system's waiting
primitive: because `recv` never blocks (below), servers poll with
`peek` and `yield`.

### `long wait(ipcport_t sender)`
Block the calling thread until a message from `sender` is in the
caller's queue (`IPORT_ANY` waits for any sender). Returns at once if
a matching message is already queued. `wait` does not consume the
message — `recv` does. `EINVALID` if the port resolves to nothing,
`ENOTAVAIL` if the named thread does not exist.

## Memory

Pages are 4096 bytes everywhere. All three calls require the address
range to lie in user space, the start to be page-aligned (`EALIGN`),
and the size to be a non-zero page multiple (`ESIZE`).

### `void* vmap(void* dest, size_t size)`
Map fresh zeroed pages at `dest` in the caller. The range must be
currently unmapped (`ENOTAVAIL` if any of it is mapped). Returns
`dest`.

### `void* pmap(void* dest, uintptr_t src, size_t size)`
Map the *physical* memory at `src` (also page-aligned) into the
caller at `dest`. This is how drivers reach MMIO. Drivers only:
`EPRIV` unless the caller is `PRIV_DRIVER`. Returns `dest`.

### `long unmap(void* addr, size_t size)`
Remove a mapping. The entire range must currently be mapped
(`ENOTAVAIL` otherwise). Works on `vmap` and `pmap` memory alike;
physical frames behind a `pmap` are not freed (they were never the
allocator's), frames behind a `vmap` are.

## Sharing memory between processes

`struct shm` (`<horizon/shm.h>`) describes a transfer: the recipient
port `to`, the caller's address `addr`, a page-multiple `size`, and a
protection `prot` (`SPROT_READ`, or `SPROT_WRITE`).

### `long grant(struct shm* info, uintptr_t dest)`
**Move** pages: the range leaves the caller's address space and
appears in the recipient at `dest` with the given protection. The
caller must be the recipient's parent or hold a strictly higher
privilege (`EPRIV`); the source range must be fully mapped in the
caller (`EADDR`) and the destination range fully free in the
recipient (`ENORES`). This is the call loaders use to hand a new
process its image.

### `shmid_t share(struct shm* info)`
**Offer** pages without moving them: the kernel records the offer in
the calling thread's control block and returns an ID (currently the
offering thread's UID). A thread holds one offer at a time; a second
`share` replaces the first. Unlike `grant`, the named recipient need
not be a child.

### `size_t accept(shmid_t sid, void* dest, size_t size)`
Take up an offer: map the offered pages, shared, into the caller at
`dest`. Only the process the offer was addressed to may accept it
(`EPRIV`). Returns the number of bytes actually shared (the offered
size).

## Messages

```c
struct msg {
    ipcport_t to;            /* from, when received */
    msgdata_t code;          /* what this is; protocol-defined */
    msgdata_t args[3];       /* small inline arguments */
    struct {
        void*  buf;          /* optional bulk payload */
        size_t size;
    } payload;
};
```

Messages are queued per process, FIFO, up to 1024 waiting. A message
carries a code and three words inline; a **payload** attaches a bulk
buffer by reference: the sender blocks inside `send` until the
receiver copies the payload out with `recv` (or discards the message
with `drop`, which also wakes the sender). The kernel copies payload
bytes directly between the two address spaces at `recv` time.

### `long send(struct msg* info)`
Queue `info` for the thread named by `info->to`. Sending to yourself
is `EPARAM`; a dead target is `ENOTAVAIL`; a full queue is `ENORES`.
Without a payload the call returns 0 as soon as the message is queued.
With a payload it returns once the receiver has taken the bytes.

### `size_t recv(struct msg* info)`
Take the oldest queued message into `info`. **Non-blocking**: an
empty queue is `ENOTAVAIL`, never a wait. If the message carries a
payload, `info->payload.buf`/`size` must name a mapped buffer big
enough to hold it (`ESIZE` if not) before the call. Returns the
payload size in bytes — 0 for a payload-less message.

### `size_t peek()`
Inspect the head of the queue without consuming anything: returns the
payload size of the oldest message, 0 if it has none, `ENOTAVAIL` if
the queue is empty. The standard server loop is:

```c
while (peek() == ENOTAVAIL)
    yield();
recv(&msg);
```

### `long drop(struct msg* info)`
Discard the oldest queued message, copying it into `info` first if
`info` is not NULL. If the discarded message had a payload, its
blocked sender is woken. `ENOTAVAIL` if the queue is empty.

## Services

Well-known servers register a name so clients can find them without
knowing a PID. Service IDs (`<horizon/svc.h>`) start at 16 — IDs
below that name hardware IRQs, and the same table serves both:

```
16 SVC_PAGER    18 SVC_DEVMGR   20 SVC_NET
17 SVC_PROCMGR  19 SVC_VFS
```

### `long svcown(svc_t sid)`
Claim a service name for the calling thread. Requires privilege of at
least `PRIV_SERVER` (`EPRIV`); `ENOTAVAIL` if the name is already
owned; `EPARAM` if `sid` is out of range.

### `ipcport_t svcid(svc_t sid)`
Return the port of the thread that owns `sid`, or 0 if nobody does
(0 is never a valid port, so it doubles as the error return).

## Hardware and time

### `long sysio(sysop_t action, unsigned long arg, volatile void* param)`
Port I/O performed by the kernel on the caller's behalf. `action` is
one of `IO_INB`/`IO_INW` (read a byte/word from port `arg` into
`*param`) or `IO_OUTB`/`IO_OUTW` (write `*param` to port `arg`). This
is the i586 model; RISC-V has no port I/O, so there only the two COM1
registers that libh's console output depends on — 0x3F8 (transmit) and
0x3FD (line status) — are emulated against the UART, and every other
access returns `EPARAM`. Device drivers proper use `pmap` and MMIO.

### `uint32_t tscfreq()`
Return the frequency of the timestamp counter in Hz. Userspace reads
the counter itself (rdtsc/rdtime are unprivileged on both
architectures) and uses this to convert ticks to time; see
`user/util-i586/time.h`.
