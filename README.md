Horizon Microkernel
=
A hobby operating system written in C for **x86 (i586)** and **RISC-V 64-bit**. The kernel is mostly complete and includes multitasking, messaging IPC, and a full set of system calls. Userspace has grown past the original drivers: there is a working shell on a FAT16 disk, a TCP/IP stack, and a `ping` to prove it with. The RISC-V port boots the same process-directory startup and runs netd + ping (the disk/shell stack is still i586-only).

This has been forked after the [original](https://github.com/wquist/Horizon-Microkernel) was archived.

Documentation: [command reference](docs/COMMANDS.md) (shell, ping, program arguments, build/run), [system call reference](docs/SYSCALLS.md), and [feature roadmap](docs/ROADMAP.md).

What runs on it
-
Boot starts with the **process directory** (`user/procdir-<arch>`, both architectures). The kernel loads it alone and hands it the remaining boot modules as data; the directory starts them in order as its own children and collects their exit statuses. Startup policy lives in userspace, not in the kernel.

- **Shell** (`user/test-i586`) on the VGA console: `help`, `read`, `dc` (list a directory), `load` (run an executable from disk — the shell is its own ELF loader), and `clear`. Processes report exit statuses to their parent, so the shell prints e.g. `Process 10 exited with status 0.`
- **Storage**: `devd` (device manager, `/dev`), `vfsd` (virtual filesystem), `idehdd` (IDE disk), and `fatfs` (FAT16) serve files under `/usr`.
- **Console**: `vgatty` (VGA text) and `ps2kbd` (PS/2 keyboard).
- **Networking**: `netd` drives the network card using **[wolfIP](https://github.com/wolfSSL/wolfIP)** (a small TCP/IP stack for embedded systems, included as a submodule under `lib/wolfip`) and offers TCP, UDP, ICMP, and DNS resolution to other programs over IPC. The i586 build (`user/netd-i586`) uses an NE2000 card; the RISC-V build (`user/netd-riscv64`) uses a legacy virtio-net (MMIO) device.
- **`ping`** (`user/ping-<arch>`): ICMP echo with per-reply timings and an rtt summary, plus a TCP SYN latency mode (`ping -t [-p port]`) that times handshakes instead. If ICMP goes unanswered it falls back to a single TCP probe before declaring a host unreachable. IPv6 is not supported — netd's protocol is IPv4-only.

Features
-
The microkernel tries not to be a direct copy of any existing operating systems. Special focus went into the areas of inter-process communication and system calls.

### General:
- No dynamic allocation occurs in the kernel; the maximum number of processes, threads per process, and messages per process are fixed.
- Almost all functions in the microkernel run in O(1) time, including memory allocation, process creation/destruction, and message passing; it should be possible to calculate a definite maximum time for each kernel operation.
- Any architecture-specific code is strictly separated from the main kernel logic. All architecture functions are called with fairly generic names, so it should be possible to port the kernel to any architecture (with paging) by re-implementing the functions in the `arch/` directory, requiring no changes to code in the `core/` hierarchy.

### Multitasking:
- Support for multiple processes, each with multiple threads. Each thread is its own IPC endpoint, so a single process can neatly separate its functionality/services.
- "Versioned" processes and threads, hopefully making IPC more secure and eliminating the possibility of incorrectly sent messages.
- Processes exit with a status code (`hstatus_t` in libh); the kernel delivers it to the exiting process's parent — no central process manager is named by the kernel, so supervision is just parenthood.

### Inter-Process Communication:
- Kernel support for message passing and shared memory.
- Messages are variably sized and can be synchronous or asynchronous; messages sent with little data are asynchronous and stored in a queue, while messages with large payloads block the sender until the receiver accepts or denies the message. This allows message passing to be handled in a fixed amount of memory, with no allocating or storing in the kernel. The limited async capabilities can also be combined with shared memory for fully asynchronous messaging in userspace.

### System Calls:
- Instead of providing the kernel with a binary to create a new process, empty processes are `spawn`ed, and code/data/other memory is `grant`ed to the new process from any sufficiently privileged usermode service before being `launch`ed. This way, the kernel does not have to understand binary formats, or even know about a filesystem. A process can also be cloned (in the same vein as the UNIX `fork` call) with the same set of system calls by mapping the calling process' memory into the new one.
- Processes can register as "services" in the kernel to make userspace discovery simpler. Owning a service also allows usermode processes to access hardware features, like interrupts and port I/O.

Building & Running
-
**Important:** None of the project can be built correctly without a properly set-up [Cross Compiler](http://wiki.osdev.org/GCC_Cross-Compiler) targeting `i586-elf` (or `riscv64-elf` for the RISC-V build). The Makefiles and build scripts expect the compiler programs to be located in `/usr/local/cross/bin`.

Build everything with `script/build.sh` (see `docs/COMMANDS.md` for the full reference):

```
bash build.sh -t lib    -b libh    -a i586          # library first
bash build.sh -t kernel            -a i586
bash build.sh -t user   -b procdir -a i586          # one user program
bash build.sh -t user   -b devd    -a i586 -g       # generic (-all) programs
```

The wolfIP submodule must be initialised before netd will build: `git submodule update --init`.

Run it under QEMU as Multiboot modules — the process directory must be the **first** module, the rest follow in dependency order:

```
qemu-system-i386 -m 64 \
  -kernel kernel/build/kernel-i586.elf \
  -initrd user/build/procdir-i586/procdir.elf,user/netd-i586/build/netd-i586/netd.elf,user/build/ping-i586/ping.elf \
  -netdev user,id=n0 -device ne2k_isa,netdev=n0,iobase=0x300,irq=9 \
  -display none -serial stdio
```

Program arguments (for example a ping target) need a GRUB boot instead: `module /ping.elf 10.0.2.2`. QEMU's `-initrd` cannot append arguments. `docs/COMMANDS.md` has the ISO recipe and the shell session setup.

### RISC-V 64-bit

Same build script, `-a riscv64`. The toolchain expected in `/usr/local/cross/bin` is `riscv64-elf-gcc`/`-ld`/`-ar`; the port was developed with wrappers around clang (`--target=riscv64-unknown-elf`) and `ld.lld`, which the Makefiles accept as-is.

```
bash build.sh -t lib    -b libh    -a riscv64
bash build.sh -t kernel            -a riscv64
bash build.sh -t user   -b procdir -a riscv64
bash build.sh -t user   -b ping    -a riscv64
make -C user/netd-riscv64            # netd has its own Makefile
```

There is no Multiboot on RISC-V: the kernel runs on QEMU's `virt` machine under OpenSBI, and the boot modules travel in a single **HZMOD archive** (see `kernel/arch/riscv64/boot/hzmod.h`) that QEMU loads as the initrd. The process directory is the first entry, as on x86:

```
python3 kernel/arch/riscv64/boot/pack_modules.py boot.hzmod \
  user/build/procdir-riscv64/procdir.elf "procdir" \
  user/netd-riscv64/build/netd-riscv64/netd.elf "netd" \
  user/build/ping-riscv64/ping.elf "ping 10.0.2.2"

qemu-system-riscv64 -machine virt -m 128 -bios default \
  -kernel kernel/build/kernel-riscv64.elf -initrd boot.hzmod \
  -netdev user,id=n0 -device virtio-net-device,netdev=n0 \
  -display none -serial stdio
```

Expected output ends with ping reporting `4 packets transmitted, 4 received, 0% packet loss` and procdir logging `Process 4 exited with status 0.` (The first reply takes ~1 s; that is ARP resolution, replies after that are sub-millisecond.)

Project Structure
-
The repository is divided into 3 main portions: `kernel`, `lib`, and `user`.

The two major halves of the kernel section are `core` and `arch`. There are additional support directories in the kernel section; `debug` for debug printing/logging, `spec` for hardware descriptions that may exist across multiple platforms, and `util` for implementations of the data structures used in the microkernel.

Inside of the architecture directory, a folder exists for each implemented platform (`i586` and `riscv64`). The organization of each platform's files can vary; both divide their code into `boot`, `sw`, `hw`, and (assembly) `stub`. Each platform also contains a `link.ld` and `Makefile.inc` for use during compilation. The port needed a handful of fixes in shared code (all in `fixed-bugs.txt`, Part D); the ELF loader also grew a 64-bit branch, so `procdir-riscv64` loads ELF64 binaries while the i586 loader stays ELF32-only.

The core directory is divided into `ipc` for message and service control, `memory` for physical and virtual memory management, `multitask` for process and thread control, and `system` for system calls and support functions. This directory also contains the kernel's C entry point, `main.c`. `kmain` is the first function that runs after the arch boot stub.

The library section contains `libh` — portions of the C standard library, plus the constants, structures, and functions used to interact with the microkernel, shared by usermode programs and the kernel itself — and the `wolfip` submodule that netd links against. Each library also contains a `Makefile.inc` for compiling.

The user section contains a subdirectory for each program: the process directory, the device manager and virtual filesystem, the filesystem and IDE drivers, the screen and keyboard drivers, the network daemon, ping, and the shell. Each program is suffixed with its target architecture (or `-all` for platform-independent programs). The user section also contains an `arch` folder containing Makefiles and a basic `crt0` for each platform.
