# Horizon — Command Reference

Everything a user can actually type or pass to a program today, verified
against the source and by booting the system under QEMU. Horizon has no
single command language: commands live in the shell, in individual
programs, and in the build scripts.

## The shell (`user/test-i586`)

The shell runs on the **VGA console with a PS/2 keyboard** — not on the
serial port. It needs these boot modules, in order: `procdir` first
(the process directory, see below), then `devd`, `vfsd`, `idehdd`,
`fatfs`, `vgatty`, `ps2kbd`, `test`. At startup it prints:

```
[tty] Initialized VGA driver.
[tty] Registering with device manager... OK!
Shell connected to TTY.
Shell connected to keyboard.
$>
```

| Command        | Effect |
|----------------|--------|
| `help`         | List the shell's commands. |
| `read <file>`  | Print a file's contents (reads up to 2048 bytes from offset 0). Prints `reading...` first, then the contents, `Nothing to read.` for an empty result, `Error.` if the read fails, or `File not found.` if the path does not open. |
| `dc <directory>` | List a directory's contents, one entry per line: files as `NAME (size bytes)`, directories as `NAME/`. Works on any mount whose server supports it (fatfs for `/usr`, devd for `/dev`). Prints `Cannot list that directory.` when the path is missing or not a listable directory. |
| `load <file> [args]` | Load and run an executable (ELF32/i386) from the filesystem. The shell spawns an empty process, stages each `PT_LOAD` segment in fresh pages, grants them to the child at the segment addresses, installs an arguments page at `0x00FFF000` carrying the command line (the file path plus any arguments), and launches it. Prints `Started process <pid>.`; when the child exits, its exit notice is reported at the next prompt (`Process <pid> exited with status <n>.`). Errors: `File not found.`, `Not a Horizon executable.`, `Cannot load that file.` |
| `clear`        | Clear the screen (sends the `ESC[2J` escape to the tty). |
| anything else  | `Unknown command '<cmd>'.` |

There is no `ls`, `cd`, `echo`, or `exit`, and no way to list a
directory: the VFS protocol (below) has no "read directory" operation,
so every path must be known in advance.

## Filesystem paths

| Path        | Provided by | Notes |
|-------------|-------------|-------|
| `/dev/tty`  | `vgatty`    | VGA text console. The shell's screen. Write-only in practice. |
| `/dev/kbd`  | `ps2kbd`    | PS/2 keyboard. The shell polls it one byte at a time. |
| `/dev/ata`  | `idehdd`    | Primary IDE master disk, raw 512-byte sectors. Only appears if a disk is attached and identified. |
| `/usr/...`  | `fatfs`     | Root directory of the FAT16 volume on `/dev/ata`. `fatfs` mounts itself at `/usr` once it can reach the disk. File lookup is by exact name (8.3 names are matched case-insensitively in effect, long filenames are honoured). |

Known issue: opening a file under `/usr` succeeds, but `read` on it
currently returns `Error.` — see `docs/ROADMAP.md`.

## `ping` (`user/ping-i586`)

A standalone program (not a shell command): it runs as a boot
module, or from the shell with `load /usr/ping.elf ...`. It needs
netd running. It sends 4 probes and prints statistics.

```
ping [-t [-p port]] [host]
```

- `host` is a domain name or a dotted-quad IPv4 address; it
  defaults to `claude.ai` when omitted.
- Default mode is ICMP echo: 4 echo requests, per-reply times, and
  an rtt summary. If no echo replies arrive it falls back to a
  single TCP handshake probe against port 443 before declaring
  the host unreachable.
- `-t` selects TCP SYN latency mode: 4 TCP handshakes against the
  target port, each timed (SYN to handshake completion via netd's
  `NET_CMD_WAITCONN`), with the same style of summary. `-p port`
  sets the port (default 443). A refused or timed-out handshake
  counts as loss.
- `ping help`, `ping -h`, `ping --help` print usage and exit.
- Exit status: 0 on success, `HST_RESOLVE` (6) when the name does
  not resolve, `HST_USAGE` (2) for bad options, 1 when no probe
  succeeds.
- There is no IPv6 mode: the netd protocol (`net_svc.h`) is
  IPv4-only — every address is a single 32-bit argument — so there
  is nothing for a `-4`/`-6` flag to switch.
## Program arguments (boot-module command line)

User programs receive `argc`/`argv` in `main(int argc, char** argv)`:

- Each process gets its command line in a page mapped at
  `0x00FFF000` (`HORIZON_ARGS_ADDR`, see
  `lib/libh/include/horizon/args.h`); crt0 tokenises it on
  spaces/tabs before calling `main`. The kernel installs the page
  for the process directory (from its Multiboot command line);
  the directory installs it for every module it starts, and the
  shell's `load` does the same for programs it runs.
- With **GRUB**, arguments are whatever follows the module file:
  `module /ping.elf example.org` gives `ping` the argument
  `example.org`. GRUB does not include the file path in the string.
- With **QEMU** `-initrd a.elf,b.elf`, the command line is set to each
  file's path exactly as typed, and there is no way to append custom
  arguments — programs see just their own path (which `ping`'s
  argument picker skips, falling back to its default target).
- Programs that declare `main(void)` are unaffected.

## Exit status

Processes report an exit status (`hstatus_t`, `lib/libh/include/horizon/status.h`):

| Code | Name | Meaning |
|------|------|---------|
| 0 | `HST_OK` | Success |
| 1 | `HST_ERROR` | Generic failure |
| 2 | `HST_USAGE` | Bad arguments or usage |
| 3 | `HST_NOT_FOUND` | File, device or name not found |
| 4 | `HST_IO_ERROR` | Hardware or I/O failure |
| 5 | `HST_NO_SERVICE` | A required service is unavailable |
| 6 | `HST_RESOLVE` | Name resolution failed |
| 7 | `HST_TIMEOUT` | An operation timed out |
| 8 | `HST_UNREACHABLE` | Host or network unreachable |
| 126 | `HST_KILLED` | Terminated by another process (kernel-assigned) |
| 127 | `HST_FAULT` | Terminated by a fault (kernel-assigned) |

How it flows: `main`'s return value is passed by crt0 to libh's
`exit(status)`, which carries it on the kill syscall. Before
destroying the process the kernel sends an exit notice — a message
from `IPORT_KERNEL` with code `HST_NOTICE_CODE`, `args[0]` = dead
PID, `args[1]` = status — to the parent's main thread. That is the
only recipient: the kernel names no server, so a process manager
learns statuses the same way anyone else does, by being the parent.
Parents can unpack a received message with
libh's `status_notice()`. There are still no zombies: the PCB is
freed immediately, and the kernel logs the outcome on the debug
console, e.g. `[syscall_kill] Process 3 exited with status 6.`
Ping uses the codes: success is `HST_OK`, DNS failure is
`HST_RESOLVE`.

## The process directory (`user/procdir-i586`)

The kernel loads exactly one boot module as a process: the first
one, which must be `procdir`. Every remaining module is handed to
it as data — a table page at `0x00FFE000`
(`lib/libh/include/horizon/bootmods.h`) giving each module's
physical location, size and command line. The directory starts
them in list order as its own children (pmap the image, then the
same spawn/grant/launch sequence as the shell's `load`), logging
each start on the console:

```
[procdir] Process directory: 7 module(s) handed over.
[procdir] Started process 3: /path/to/devd.elf
...
[procdir] Startup complete.
```

Afterwards it collects its children's exit notices and logs them
(`[procdir] Process 4 exited with status 0.`). Startup order,
arguments and restarts are the directory's policy; the kernel
names no servers. If the first module is not a valid executable,
the kernel falls back to loading every module directly, as it did
before. Note that `recv` is non-blocking in Horizon, so the
directory waits peek-and-yield — a bare recv loop would spin and
starve the processes it supervises.

## Background services (no user commands)

These boot modules provide services over IPC and take no input:
`procdir` (the process directory, above), `devd` (device manager,
owns `/dev`), `vfsd` (virtual filesystem),
`fatfs` (FAT16 driver), `vgatty` (VGA tty), `ps2kbd` (keyboard),
`idehdd` (IDE disk), `netd` (TCP/IP via wolfIP on an NE2000 card at
I/O 0x300, IRQ 9; static address 10.0.2.15/24, gateway 10.0.2.2).

## Building

Requires an `i586-elf` cross toolchain in `/usr/local/cross/bin`.
From `script/`:

```
bash build.sh -t lib    -b libh   -a i586          # library first
bash build.sh -t kernel           -a i586          # kernel
bash build.sh -t user   -b ping   -a i586           # one user program
bash build.sh -t user   -b devd   -a i586 -g       # -g: "generic" (-all) sources
```

Flags: `-t kernel|lib|user`, `-b <binary>`, `-a <arch>`, `-g`
generic, `-u` update a boot disk image (paths in `script/config.cfg`;
the shipped config is macOS-oriented and needs editing on Linux).

Per-section Makefiles also work directly: kernel `make ARCH=i586`,
lib `make ARCH=i586 TARGET=libh`, user `make ARCH=i586 TARGET=myapp`.

## Running under QEMU

Direct Multiboot boot (serial log on COM1):

```
qemu-system-i386 -m 64 \
  -kernel kernel/build/kernel-i586.elf \
  -initrd user/netd-i586/build/netd-i586/netd.elf,user/build/ping-i586/ping.elf \
  -netdev user,id=n0 -device ne2k_isa,netdev=n0,iobase=0x300,irq=9 \
  -display none -serial file:serial.log -monitor none
```

For module arguments, boot a GRUB ISO instead (`grub-mkrescue`) with
a `grub.cfg` containing `multiboot /kernel.elf` and one
`module /<name>.elf [args...]` line per program.
