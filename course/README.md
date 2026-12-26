# Linux from the kernel up

A course on the Linux kernel, Linux architecture and Linux system administration, for a cloud engineering student who knows the terminal, Docker and Kubernetes but not kernel internals.

The running example is **minibox**, a small container runtime written in C ([github.com/Anes-BHD/minibox](https://github.com/Anes-BHD/minibox)). The course quotes file and line numbers from commit `46feebd` (the `main` branch on 24 December 2026). If the code moves on, use the permalinks in each module.

**Status:** all 13 modules are written, run and checked. The whole course is also one PDF: [linux-from-the-kernel-up.pdf](linux-from-the-kernel-up.pdf). About 26 hours of reading and labs in total (each module says its own time). Every command block marked **[RAN]** was run, and its output pasted, on the VM described below.

---

## How the course works

Every module has the same parts:

1. The problem this part of Linux solves, before any jargon
2. An explanation from simple to technical. Every keyword is defined where it first appears.
3. Approaches and trade-offs
4. A diagram
5. Hands-on labs with expected output and how to read it
6. A map of where the concept appears in minibox
7. Five review questions with answers, and one practical exercise
8. Sources, and what was and was not verified

**Output labels.** Every output block says where it came from. **[RAN]** means I ran it on Ubuntu 24.04.5 with kernel 6.8.0-155-generic on x86-64 and pasted what it printed. **[NOT RUN]** means I did not run it. Numbers will differ. The shape should match.

**Safety labels.** Each lab says whether it is *Safe* (only reads), *Needs sudo* (root rights), or *Changes the system* (could break something). Run everything in an Ubuntu 24.04 VM, never on the main machine. The `Changes the system` labs always say how to undo the change.

**Sources.** Facts are checked against man pages (the ones installed on the VM match man7.org), the kernel documentation at docs.kernel.org, and the kernel headers on the VM. Where a source could not be fetched or does not say what I wanted, the module says so.

---

## Outline

I changed the requested syllabus in three ways (its module 8 became two, its module 9 became three, and tools appear where the idea appears). The reasons are below the table.

<a id="modules"></a>

| # | Module | What it explains | minibox anchor | Status |
|---|---|---|---|---|
| 1 | [What a kernel is](01-what-a-kernel-is.md) | user space vs kernel space, rings, system calls, monolithic vs microkernel, container vs VM | `sys_pivot_root`, `clone`, `allowed_syscalls[]` | written |
| 2 | [Linux architecture](02-linux-architecture.md) | the boot sequence from power-on to PID 1, how a syscall is dispatched, the main subsystems | the order of work in `child_main` | written |
| 3 | [Processes and scheduling](03-processes-and-scheduling.md) | `fork`, `exec`, `clone`, signals, threads, zombies, how the scheduler shares the CPU | `clone` flags, `waitpid`, `kill_container` | written |
| 4 | [Memory](04-memory.md) | virtual memory, paging, the page cache, swap, the OOM killer | `mmap` stack, `memory.max`, the OOM report | written |
| 5 | [Filesystems](05-filesystems.md) | VFS, inodes, mounts, permissions, `pivot_root` | `setup_rootfs`, `mask_proc` | written |
| 6 | [Devices, drivers, modules and interrupts](06-devices-drivers-interrupts.md) | `/dev`, character vs block devices, loading modules, interrupts | `mknod` for `/dev/null`, the `veth` and `bridge` modules | written |
| 7 | [Networking](07-networking.md) | sockets, the TCP/IP stack, bridges, netfilter, NAT, netlink | `nl_*`, `veth_create`, `bridge_create`, the NAT recipe in the README | written |
| 8 | [Namespaces and cgroups](08-namespaces-and-cgroups.md) | what a container actually is | `CLONE_NEW*` flags, `cgroup_setup` | written |
| 9 | [Capabilities, seccomp and the security model](09-capabilities-seccomp-security.md) | least privilege, filtering syscalls, why root is not one switch | `drop_capabilities`, `install_seccomp`, `sandbox` | written |
| 10 | [Administration I: users, permissions and packages](10-admin-users-permissions-packages.md) | accounts, groups, `sudo`, file modes, `apt` | `tests/fetch-rootfs.sh`, `sudo` in the tests | written |
| 11 | [Administration II: systemd, logs and storage](11-admin-systemd-logs-storage.md) | units, targets, journald, disks, LVM, filesystems on disk | the CI job and the cgroup tree under `/sys/fs/cgroup` | written |
| 12 | [Administration III: SSH and the firewall](12-admin-ssh-firewall.md) | keys, hardening `sshd`, `nftables`/`ufw`, packet flow | the NAT rule and the `minibox0` bridge | written |
| 13 | [Troubleshooting](13-troubleshooting.md) | `ps`, `top`, `strace`, `ss`, `journalctl`, `perf` on realistic failures | the mutation tests: we break minibox on purpose and diagnose it | written |

### What I changed and why

- **The requested module 8 became two (modules 8 and 9).** Namespaces and cgroups explain *what a container is*. Capabilities and seccomp explain *what a container may do*. Each is deep, and minibox has real code for each, so one module would be either too long or too shallow.
- **The requested module 9 became three (modules 10, 11 and 12).** Users, packages, systemd, logs, storage, SSH and firewalls are separate skills. Putting them in one module would give a list of commands without understanding. SSH and the firewall go last because they need the networking from module 7.
- **Tools appear where the idea appears.** `strace` is already in module 1, because it makes system calls visible. `ps` and `/proc` appear from module 1 too. Module 13 then brings all the tools together on failures, instead of introducing them cold.
- **Boot appears twice.** Module 2 gives the big picture, from firmware to PID 1. Module 11 returns to it when it covers systemd.

I kept the requested order otherwise: kernel basics, then processes, memory, files, devices and networking, then the isolation features built from them, then administration, then troubleshooting.

---

## Setting up

Use an Ubuntu 24.04 VM. Anyone who followed the minibox project already has one (a Multipass VM). I ran the labs in two Multipass VMs: the existing `minibox-lab` for everything that uses minibox, and a throwaway VM, made for this course and deleted afterwards, for the labs that change the system (users, systemd units, disks, the firewall). To make a new one: `multipass launch 24.04 --name lab` (**[NOT RUN]**: I did not run this exact command; the throwaway VM was created the same way).

Install the tools the labs use (**Needs sudo**, changes the system by installing packages):

```bash
sudo apt-get update
sudo apt-get install -y build-essential strace gdb libseccomp-dev git curl
```

For the minibox labs, clone the project and build it:

```bash
git clone https://github.com/Anes-BHD/minibox.git
cd minibox
make
tests/fetch-rootfs.sh rootfs
```

Check that it works with `tests/run.sh` (about 30 seconds, **Needs sudo**).

Some labs use more tools (for example `lvm2`, `acl`, `sysstat` for `iostat`, `lsof`, `ufw` and `linux-tools-generic` for `perf`). Each module names the tools it uses; if a command is missing, install it with `apt`. I did not record which of these were already on the VMs.

---

## Glossary

Every keyword the course defines, with the module where it is explained (the first number is where it is defined). Each entry was checked against the module text: the word does appear there. The definitions here are short; the modules give the full explanation and the labs.

| Term | Meaning | Module |
|---|---|---|
| **ACL** | An access control list: extra per-user permissions on one file. | 10 |
| **allowlist / denylist** | Allow only what is listed / block only what is listed. minibox uses an allowlist. | 9 |
| **anonymous memory** | Memory that belongs to no file: the heap and the stack. | 4 |
| **AppArmor** | An LSM that confines programs with per-program profiles. | 9 |
| **authorized_keys** | The server-side list of public keys allowed to log in as a user. | 12 |
| **boot loader** | The program that loads the kernel image into memory and starts it (GRUB on Ubuntu). | 2 |
| **bridge** | A virtual switch that joins network interfaces into one network. | 7, 12 |
| **built in (`y`)** | A kernel feature compiled into the kernel image, always present. | 1 |
| **C library (libc, glibc)** | The shared library of ready-made functions nearly every program uses. glibc is the one on Ubuntu. | 1 |
| **capability** | One slice of root's power, such as binding low ports or loading modules, that can be granted or dropped separately. | 9 |
| **cgroup (control group)** | A kernel group of processes with limits and accounting. | 8, 11, 13 |
| **cgroup v2** | The current design with one tree and files such as `memory.max` and `pids.max`. | 8, 11 |
| **character / block device** | A device read as a stream of bytes / a device read in fixed-size blocks, such as a disk. | 6 |
| **chroot / pivot_root** | Two ways of changing what a process sees as `/`; `pivot_root` swaps the root properly. | 5 |
| **connection tracking (conntrack)** | The kernel's memory of which packets belong to which connection. | 7, 12 |
| **container** | An ordinary process (or group) on the host's kernel, given a restricted view and limits. | 1, 8 |
| **context switch** | The kernel stopping one task on a CPU and starting another. | 3 |
| **controller** | The part of a cgroup that manages one resource, such as `memory`, `pids` or `cpu`. | 8 |
| **copy-on-write** | After a fork, parent and child share memory pages and the kernel copies one only when somebody writes to it. | 3, 4 |
| **core dump** | A snapshot of a crashed program's memory saved to a file. | 1 |
| **CPU** | The chip that carries out instructions. | 1 |
| **D state (uninterruptible sleep)** | A process waiting in the kernel, usually for a disk, that cannot be interrupted. | 13 |
| **dentry** | A cached directory entry linking a name to an inode. | 5 |
| **device driver** | Code that knows how to talk to one kind of hardware device. | 1, 6 |
| **device file** | A special file in `/dev` that stands for a device. | 6 |
| **distribution** | A kernel plus tools, libraries and a package manager, such as Ubuntu or Alpine. | 1 |
| **DMA** | Direct memory access: a device moving data to or from RAM without the CPU copying it. | 6 |
| **dpkg / apt** | The low-level tool that installs one `.deb` file / the tool that finds, downloads and installs with dependencies. | 10 |
| **drop vs reject** | Throw a packet away silently (the sender times out) / answer with an error (the sender fails at once). | 7, 12 |
| **effective / permitted / bounding set** | The capabilities in use now / the ones a process may switch on / the ceiling that nothing can raise. | 9 |
| **errno** | The variable where the C library stores the error code after a failed system call. | 1 |
| **errno name** | The short name of an error, such as `ENOENT`, `EACCES` or `EPERM`. | 1, 13 |
| **/etc/passwd, /etc/shadow, /etc/group** | The files that hold accounts, password hashes, and groups. | 10 |
| **exit code** | The number a process hands back when it ends. After a fatal signal N, bash reports 128+N. | 1, 3 |
| **fault** | An alarm the CPU raises when a program does something not allowed, such as a privileged instruction in user mode. | 1 |
| **file descriptor** | A small number the kernel uses to name an open file or terminal. `1` is standard output. | 1, 5 |
| **fingerprint** | A short hash of a key, used to compare keys by eye. | 12 |
| **firewall** | Rules that decide which packets may pass. | 12 |
| **firmware** | The small program stored on the motherboard that runs first when the power comes on (BIOS or UEFI). It finds a boot loader. | 2 |
| **fork / exec / clone** | `fork` copies a process; `exec` replaces its program; `clone` is the general call with flags that choose what the copy shares. | 3, 8 |
| **fstab** | The file that lists what to mount at boot. | 11 |
| **hard link / symlink** | A second name for the same inode / a small file that holds a path. | 5 |
| **host key** | The server's own key pair that proves its identity to clients. | 12 |
| **huge pages** | Pages much bigger than 4 KiB, used to save translation work. | 4 |
| **hypervisor** | Software that creates and runs virtual machines. | 1 |
| **initramfs** | A small temporary root file system loaded with the kernel, holding what is needed to find the real one. | 2 |
| **inode** | The kernel's record of one file: owner, mode, size, and where its data is. It does not hold the name. | 5 |
| **instruction** | One basic command the CPU carries out. | 1 |
| **interrupt (IRQ)** | A signal from hardware that makes the CPU pause what it is doing and run a handler. | 6 |
| **journal (journald)** | systemd's binary log, searched with `journalctl`. | 11 |
| **journaling** | Writing a plan of a change to a log first, so a crash cannot leave the file system half-changed. | 5, 13 |
| **kernel** | The one program trusted to touch the hardware directly. It shares the machine between programs and protects them from each other. | 1 |
| **kernel image** | The kernel's file on disk, loaded when the machine starts. | 1, 2 |
| **kernel mode / kernel space** | Ring 0 on x86. Where the kernel's code and data live. | 1 |
| **kernel module** | A piece of kernel code kept in a separate file and loaded into the running kernel on demand. It runs in ring 0. | 1, 6 |
| **kernel thread** | A worker that lives entirely inside the kernel, with no user-space program behind it. | 1 |
| **known_hosts** | The client's list of server keys it has accepted. | 12 |
| **least privilege** | Give a program only what it needs, nothing more. | 9, 10 |
| **Linux Security Module (LSM)** | A hook framework in the kernel that lets a security system, such as AppArmor, veto actions. | 2, 9 |
| **load average** | The average number of tasks that are runnable or in uninterruptible sleep, over 1, 5 and 15 minutes. | 13 |
| **logrotate** | The tool that renames, compresses and deletes old log files. | 11, 13 |
| **loop device** | A file used as if it were a disk. | 11 |
| **LVM (PV, VG, LV)** | Logical volume management: physical volumes are pooled into a volume group, which is cut into logical volumes that can grow. | 11 |
| **major / minor number** | The two numbers that tell the kernel which driver and which device a device file means. | 6 |
| **mandatory access control (MAC)** | Rules set by the system, not by the file's owner, that even root cannot change at will. | 5, 9 |
| **microkernel** | A design where only a minimum runs in ring 0, and drivers and services run as ordinary programs. | 1 |
| **modprobe** | The command that loads a kernel module and the modules it depends on. | 6 |
| **monolithic kernel** | A design where everything runs inside one big kernel in ring 0. Linux is monolithic with loadable modules. | 1 |
| **mount / mount point** | Attaching a file system to a folder, which is then called the mount point. | 5 |
| **namespace** | A kernel feature that gives a process its own view of one kind of resource: PIDs, mounts, network, host name, users, IPC, cgroups or time. | 8 |
| **NAT / masquerade** | Rewriting addresses so many private machines share one public address. | 7, 12 |
| **netfilter** | The kernel's packet-inspection hooks, used by firewalls and NAT. | 7, 12 |
| **netlink** | The socket-based way for programs to talk to the kernel's network configuration. | 7 |
| **nftables** | The kernel's current packet-filtering system and its `nft` command. | 12 |
| **nice value** | A number from -20 to 19 that nudges the scheduler: higher means politer. | 3 |
| **no_new_privs** | A flag that stops a process and its children from ever gaining more privilege, for example through a setuid program. | 9 |
| **OOM killer** | The kernel code that kills a process when memory runs out, or when a cgroup passes its limit. | 4, 8, 13 |
| **operating system** | The kernel plus everything else needed to use the computer. | 1 |
| **overcommit** | The kernel promising more memory than exists, betting that programs will not use it all. | 4 |
| **overlayfs** | A file system that stacks a writable layer on top of read-only ones; used for container images. | 5 |
| **page** | The unit of memory the kernel manages, 4 KiB on x86. | 4 |
| **page cache** | RAM the kernel uses to keep recently read or written file data. | 4 |
| **page fault** | The CPU's alarm when a program touches a page that is not mapped yet; the kernel then fixes the map or kills the program. | 4 |
| **page table** | The kernel's map from a process's virtual pages to physical pages. | 4 |
| **partition** | One slice of a disk. | 11 |
| **perf** | A tool that samples the CPU to show which functions use it. | 13 |
| **PID / PPID** | A process's number, and its parent's number. | 3 |
| **PID 1 (init)** | The first user-space process. It starts everything else; on Ubuntu it is systemd. | 2, 11 |
| **port** | A number that tells the machine which program should get the packet. | 7 |
| **preemption** | The kernel taking the CPU from a running task without asking it. | 3 |
| **privilege level / mode** | A setting of the CPU that decides which instructions are allowed. | 1 |
| **privileged instruction** | An instruction only allowed in the highest privilege level. | 1 |
| **process** | A running program. | 1, 3 |
| **process group** | A set of processes that receive a signal together, for example when Ctrl+C is pressed. | 3 |
| **program** | A file full of instructions. | 1 |
| **pseudo-filesystem (`/proc`)** | A folder of files whose content comes from the kernel's memory, not from disk. | 1, 5 |
| **ptrace** | A kernel feature that lets one process stop, watch and control another. | 1, 13 |
| **public / private key** | A pair: the public half can be shared; the private half never leaves its owner. A signature made with one is checked with the other. | 12 |
| **purge** | Remove a package and its configuration files. | 10 |
| **register** | A tiny storage slot inside the CPU. | 1 |
| **repository** | A server with packages and signed lists of them. | 10 |
| **ring** | The x86 name for a privilege level, numbered 0 to 3. Lower means more power. Linux uses 0 and 3. | 1 |
| **root** | The user account with ID 0. The kernel skips its permission checks for it. This is a permission, not a CPU mode. | 1, 9, 10 |
| **route / routing table** | The rules that choose where a packet goes next. | 7 |
| **RSS / VSZ** | Resident set size (memory really in RAM) and virtual size (all address space the process has mapped). | 4, 13 |
| **run queue** | The list of tasks that are ready to run and waiting for a CPU. | 13 |
| **scheduler** | The kernel code that decides which process runs on which CPU, and for how long. | 3 |
| **seccomp** | A kernel feature that filters which system calls a process may make. | 1, 9 |
| **service** | A unit that runs a program. | 11 |
| **setuid / setgid / sticky bit** | Special permission bits: run as the file's owner or group; new files inherit the folder's group; only the owner may delete in a shared folder. | 5 |
| **shell** | The program that reads typed commands, such as bash. | 1 |
| **signal** | A short message the kernel sends to a process. | 1, 3 |
| **socket** | The kernel object a program uses to send and receive over a network. | 7 |
| **socket activation** | systemd listening on a port and starting the service only when someone connects. | 11, 12 |
| **SSH / sshd** | The encrypted remote-login protocol and its server program. | 12 |
| **ssh-agent** | A program that holds unlocked private keys so the passphrase is typed once. | 12 |
| **strace** | A tool that shows the system calls a process makes. | 1, 13 |
| **subsystem** | One major part of the kernel, such as process management, memory, the file system layer, or the network stack. | 2 |
| **sudo / sudoers** | The tool that runs one command with more rights, and the file that says who may. | 10 |
| **superblock** | The record that describes a whole mounted file system. | 5 |
| **swap** | Disk space used as overflow for memory pages. | 4 |
| **system call (syscall)** | A numbered request from a program to the kernel. The only way to ask the kernel for anything. | 1 |
| **systemd** | The init system: PID 1, service manager, and more. | 11 |
| **table / chain / rule / hook / policy** | The parts of a ruleset: containers of chains; ordered lists of rules attached to a hook; one match plus a verdict; the point in the packet's path; the default verdict. | 12 |
| **target** | A named group of units that stands for a state of the system. | 11 |
| **TCP / UDP** | A connection-based, reliable protocol / a simple, unreliable one. | 7 |
| **TGID (thread group ID)** | The number all threads of one process share; it is what user space calls the PID. | 3 |
| **thread** | A flow of execution inside a process that shares its memory with the other threads. | 3 |
| **three-way handshake** | SYN, SYN-ACK, ACK: how TCP starts a connection. | 7, 13 |
| **timer** | A unit that starts another on a schedule. | 11 |
| **tmpfs** | A file system that lives in RAM. | 5, 11 |
| **trap** | The switch into ring 0 that the `syscall` instruction causes. | 1 |
| **trust on first use** | Accepting a server's key the first time and checking it every time after. | 12 |
| **udev** | The service that creates device files when hardware appears. | 6 |
| **ufw** | A simple front end for firewall rules on Ubuntu. | 12 |
| **UID / GID** | The numbers that identify a user and a group to the kernel. | 10 |
| **umask** | The mask that removes permission bits from newly created files. | 5 |
| **unit** | A thing systemd manages, described in a file: a service, timer, socket, mount and others. | 11 |
| **unshare / setns** | Commands (and calls) that create new namespaces / join existing ones. | 8 |
| **USE method** | For every resource, check utilization, saturation and errors. | 13 |
| **user mode / user space** | Ring 3 on x86. Where all other programs run. | 1 |
| **user namespace** | A namespace where user IDs are mapped, so root inside is an ordinary user outside. | 8 |
| **UUID** | A unique ID of a file system, safer than a device name like `/dev/sdb1`. | 11 |
| **vDSO** | A small kernel-provided library mapped into every process so some calls, such as reading the time, need no system call. | 2 |
| **veth pair** | Two virtual network interfaces joined like a cable; whatever goes in one comes out of the other. | 7, 12 |
| **VFS (virtual filesystem)** | The kernel layer that gives every file system the same interface of open, read, write and close. | 2, 5 |
| **virtual address** | A number that looks like a memory location but that the CPU translates to real RAM. Explained in module 4. | 1, 4 |
| **virtual machine (VM)** | A whole separate kernel running on virtual hardware under a hypervisor. | 1 |
| **virtual memory** | The trick that gives every process its own private addresses, which the CPU translates to real RAM. | 4 |
| **wchan** | The kernel function in which a sleeping process waits. | 13 |
| **wrapper** | The C library function that makes a system call on behalf of a program. | 1 |
| **zombie** | A process that has finished but whose parent has not yet collected its exit status. | 3, 13 |

---

## Sources

The full list is in each module's last section. Common ones:

- Linux man pages: <https://man7.org/linux/man-pages/>
- Linux kernel documentation: <https://docs.kernel.org/>
- minibox: <https://github.com/Anes-BHD/minibox>
