# Horizon — Feature Brainstorm

Ideas for where Horizon could go next, grouped by how much machinery
they need. Each item notes what already exists to build on. The
guiding fact about this codebase: the kernel is mostly done, and
almost everything below is userspace work.

## First: fill in the stubs

1. **`ls`** — DONE 2026-12-10 as the shell's `dc` command
   (`VFS_READDIR` / `VFS_FSREADDIR` with an opaque per-server cursor;
   fatfs and devd both answer it, so `dc /usr` and `dc /dev` work,
   including subdirectories). The original notes follow. The most
   conspicuous absence. The shell has no way to
   list a directory because the VFS protocol has no enumeration op:
   it offers MOUNT / OPEN / DIRECT / READ / WRITE, and FSFIND is
   find-by-exact-name. fatfs already walks directory entries
   internally (`fat_enumerate`) to answer FSFIND, and devd keeps a
   device list — so this is one new VFS op (`VFS_READDIR`), plumbing
   in vfsd, and a shell command. Small, high value.
2. **Fix `read` on real files.** DONE 2026-12-10: the chain itself
   was sound; the failures were a fabricated "found" result in
   fatfs FSFIND (unsigned cursor check), the swapped libh
   `_toupper`/`_tolower`, case-sensitive lookup on a case-insensitive
   format, and a FAT32 test image being silently misread as FAT16
   (fatfs now refuses non-FAT16 volumes). See fixed-bugs.txt C1–C4.
   Opening `/usr/<file>` on a FAT16
   disk succeeds (the name lookup works end to end) but the read
   itself comes back `Error.` Somewhere in the vfsd → fatfs → devd →
   idehdd chain a step returns -1, and vfsd discards the failing
   code, so the shell can't say where. Add error propagation while
   fixing it; add a `cat` alias once it works.
3. **Implement `load`.** DONE 2026-12-10: the shell is its own
   loader — spawn, stage each PT_LOAD segment in vmap'd pages,
   grant them to the child, install the arguments page at
   0x00FFF000 with the command line, launch. The kernel's exit
   notice is drained at the prompt and reported (`Process N exited
   with status S.`), which also keeps notices from being mistaken
   for service replies. Found on the way: libh strncpy read past
   the source string (fixed-bugs.txt C5).
4. **`ps`** — process/thread listing. Needs a small kernel info
   query or a proc service; the kernel's process table is fixed-size
   and O(1), so this is mostly formatting.
5. **Shell line editing** — history (up-arrow) and backspace already
   half-exists (backspace works); tab completion becomes possible
   once `ls`/READDIR exists.

## Network userland (netd is ahead of its clients)

netd already speaks TCP, UDP, ICMP, DNS resolution and static
IP configuration over its IPC protocol — `ping` is nearly the only
client. Cheap wins:

6. **`nslookup <host>`** — a dozen lines over `NET_CMD_RESOLVE`.
7. **`ifconfig`** — `NET_CMD_IPCONFIG` exists in netd but no program
   calls it; the address is compiled in (10.0.2.15). A tiny client,
   or better: read IP/mask/gateway/DNS from netd's own boot-module
   arguments, which the argv plumbing now makes possible.
8. **`fetch <host> <path>`** — an HTTP/1.0 GET over netd's stream
   sockets (`CONNECT` / `WAITCONN` / `SEND` / `RECV` all exist),
   printing to the tty or saving to a file once FAT writes land.
9. **ping options** — `-c <count>`, `-W <timeout>`, several targets
   in one run. The argument vector is already there.
10. **DNS robustness** — resolution is a single UDP query with one
    timeout; add retries, a TCP fallback, and a small static hosts
    table in netd's config for infrastructure names.

## Console and session

11. **A serial console.** The kernel already logs to COM1 and libh
    can print there, but the shell is VGA/PS/2-only. A COM1 tty
    driver (same shape as `vgatty`) would let Horizon run fully
    headless and be scriptable — every automated test gets easier.
12. **Virtual terminals** — two or three tty instances switched by
    keystroke, so a long `ping` doesn't own the only screen.
13. **Startup commands** — run a command line at boot: the shell
    could take its first command(s) from its own module arguments
    (`module /test.elf read /usr/MOTD`), which the argv plumbing
    already delivers.

## Filesystem

14. **FAT writes.** vfsd and devd already forward WRITE requests;
    fatfs doesn't implement `VFS_FSWRITE`. Adding it unlocks
    `write`/`cp`/`rm` in the shell and makes `fetch` useful.
15. **A ramdisk filesystem** for scratch space — the VFS makes this
    a drop-in service, and it doubles as a test target that removes
    the IDE/FAT variables when debugging the layers above it.
16. **Filename hygiene** — fat.c carries a FIXME that libh's
    `_toupper`/`_tolower` are swapped; case handling of 8.3 names
    works by accident in places and should be pinned down with the
    LFN path.

## Platform and tooling

17. **A bootable-image script.** `script/config.cfg` still points at
    a macOS disk image and `hdiutil`. Add a `script/mkiso.sh` that
    assembles a GRUB2 ISO (kernel + chosen modules + a generated
    `grub.cfg` with arguments) and a matching `script/run-qemu.sh`,
    so "build and boot" is two commands on Linux.
18. **Boot smoke tests in CI.** GitHub Actions can install the cross
    toolchain and QEMU, build everything, boot the ISO headless, and
    grep the serial log for the shell prompt and a successful ping —
    catching regressions like the module-over-4MB and syscall-vector
    bugs in `fixed-bugs.txt` automatically.
19. **A second architecture.** The README's design goal is that
    `arch/` is the only arch-specific code. x86_64 is the obvious
    candidate; even a partial port is the real test of that claim.
20. **Time and timers for userspace** — WONTADD. netd currently
    polls because drivers have no timer to sleep on, and polling is
    the right design here: a process checking the time each time the
    scheduler runs it is the same thing as the kernel waking it on a
    timer, except the mechanism stays out of the kernel. This is a
    microkernel, and it is not meant to run more than a fixed number
    of processes — at that scale the polling costs nothing worth a
    syscall, a timer queue, and the policy that comes with them.
21. **Untangle boot: a process directory instead of
    module-as-process.** DONE 2026-12-11: the kernel loads only
    the first module — `user/procdir-i586` — and maps a table page
    at 0x00FFE000 (`horizon/bootmods.h`) describing the rest; the
    directory pmap's each image, loads it with the shell loader's
    spawn/grant/launch sequence, in list order, then collects its
    children's exit notices. If the first module is not a valid
    image the kernel falls back to loading every module directly.
    One lesson recorded for future servers: `recv` is
    non-blocking, so a supervising process waits peek-and-yield —
    a bare recv loop spins and starves the processes it watches.
    The original notes follow.
    Multiboot modules are a file *delivery* mechanism — opaque blobs
    plus a string — but `startp_load` uses them as the process
    model: every module is assumed to be an ELF, validated or
    silently skipped, and started at `PRIV_DRIVER`. (The privilege
    part is WONTFIX, by decision: every boot process is trusted
    code the operator chose to load, and proper privilege
    separation is never worth the machinery on a hobby OS — it is
    the ordering and lifecycle costs below that are the tangle.)
    The remaining costs are structural: no types, names, ordering
    or dependencies (servers
    poll and spin waiting for each other — fatfs loops on
    `get_dev_addr("/dev/ata")`), no restart or replacement, and
    the module string
    means different things per bootloader (GRUB passes arguments,
    QEMU's `-initrd` passes the path as typed, which is why `ping`
    had to guess which token was itself). How it should work: the
    kernel creates exactly one userspace process, a process
    directory, and hands it the module list; the directory holds
    the policy — which blob is which server, in what order, with
    what arguments, and what restarts when one dies — and, as the
    parent of everything it starts, it is where exit statuses
    collect. Modules bootstrap the first servers only; everything
    after storage is up comes from disk via spawn/grant/launch,
    the way the shell's `load` (item 3) already does it. Linux's
    initrd is the model for the delivery half: one blob of *data*,
    unpacked as a filesystem — delivery and execution kept
    separate.
22. **Exit statuses go to the shell, not the process
    directory.** Item 21 made the process directory the parent of
    everything it starts, so the kernel's exit notices land there
    and are only logged (`[procdir] Process N exited with status
    S.`). The shell — the process the user is actually sitting at —
    only ever sees statuses for programs it `load`ed itself. Route
    them to the shell instead: when a process dies, its exit status
    and any message that comes with the death should be delivered
    to the shell, which can print it at the prompt the way it
    already does for its own children. The kernel stays out of it
    entirely — notices still go only to the parent. The mechanism
    is libh: the shell registers a service name (`SVC_SHELL`) with
    `svcown` when it starts, libh gains a helper that resolves the
    shell's port with `svcid`, and each program that receives an
    exit notice for a child (the process directory above all)
    forwards it to the shell rather than consuming it itself.

## Suggested order

`ls` (1) and the `read` fix (2) make the filesystem legible;
`load` (3) makes the shell real; the serial console (11) makes
everything testable; then the network clients (6–9) show off the
part of the system that is already built.
