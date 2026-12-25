# Module 1: What a kernel is

*About 90 minutes with the labs. Needs: an Ubuntu 24.04 VM (the same one you used for minibox).*

**By the end you can:**

- explain what the kernel is and why programs cannot just do what they like
- explain the difference between user space and kernel space, and why "root" is not "kernel mode"
- describe what a system call is and how a program makes one
- compare monolithic and microkernel designs, and say where Linux sits
- explain why a container shares the host's kernel and a VM does not

**How to read the labs.** Every output block says where it came from:

- **[RAN]** I ran the command on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64, and pasted what it printed. Your numbers (process IDs, addresses) will differ. The shape will match.
- **[NOT RUN]** I did not run it. None appear in this module.

**Safety labels.** Each lab says what it needs:

- **Safe** means it only reads information.
- **Needs sudo** means it uses root rights. Run those in the VM, never on your main machine.

Nothing in this module changes your system, apart from small test files in `/tmp` that you delete at the end.

---

## 1. The problem

Picture one computer and fifty programs running at once.

The computer has one **CPU** (the chip that carries out instructions), some **RAM** (the fast memory that holds what programs are working on right now), a **disk** (slow, permanent storage) and a **network card**. There is only one of each.

Without a referee, bad things happen:

- Program A writes over program B's memory, and B crashes.
- One program grabs the CPU and never lets go.
- Any program can read any file, including your passwords.
- Every program must know how to talk to your exact disk model, your exact network card, and every other device.

The **kernel** is the referee. It is the one program that is trusted to touch the hardware directly. Every other program asks the kernel for what it needs. The kernel decides whether to say yes.

It does four jobs:

1. **Shares** the CPU and RAM between programs.
2. **Protects** programs from each other, and the machine from programs.
3. **Hides** hardware differences behind simple interfaces ("write these bytes to this file" works the same on any disk).
4. **Provides** services: files, networking, timers, processes.

A **program** is a file full of instructions. A **process** is a program that is running. You will meet processes properly in module 3. For now, "process" means "a running program".

### Linux is a kernel, not a whole operating system

An **operating system** is everything you need to use a computer: the kernel, plus libraries, a **shell** (the program that reads the commands you type, such as bash), tools like `ls`, a package manager, and so on.

**Linux is only the kernel.** Ubuntu, Debian and Alpine are **distributions**: each one packages the Linux kernel together with its own tools and libraries.

You will prove this in Lab 7: Ubuntu and Alpine are very different systems, and they run on the very same Linux kernel.

---

## 2. Two worlds: user space and kernel space

How does the kernel protect the machine from programs? It cannot rely on programs to behave. The protection is built into the CPU itself.

An **instruction** is one basic command the CPU can carry out, such as "add these two numbers" or "copy this value".

A CPU can run in different **privilege levels** (also called **modes**). The level decides which instructions are allowed.

- Some instructions are **privileged**: they control the machine itself, for example "halt the CPU" or "change which memory a program can see". They are only allowed at the highest privilege.
- If a program at a lower level tries one, the CPU refuses. It raises a **fault** (an alarm the CPU sends to the kernel). The kernel then usually kills the program.

On x86 CPUs (the Intel and AMD chips in most PCs and servers), the privilege levels are called **rings**, numbered 0 to 3. **Lower numbers have more power.** The Linux kernel only uses two of them:

| Ring | Name | Who runs there |
|---|---|---|
| 0 | **kernel mode** | the kernel |
| 3 | **user mode** | everything else |

The Linux source code shows this. In `arch/x86/include/asm/segment.h`, the kernel's code selector is `GDT_ENTRY_KERNEL_CS*8`, and the user one is `GDT_ENTRY_DEFAULT_USER_CS*8 + 3`. The `+ 3` is the ring number. Two bits hold it, so four values exist (0 to 3), and Linux uses 0 and 3.

Other CPU families use other names. I did not verify ARM's naming against a primary source here, so treat that as background knowledge.

The two worlds, with the names you will see everywhere:

- **Kernel space**: the kernel's code and data. Runs in ring 0.
- **User space**: all your programs (the shell, `ls`, nginx, Docker, minibox). Runs in ring 3.

### The memory is split too

Every process sees **virtual addresses**: numbers that look like locations in memory, but that the CPU translates to real RAM locations behind the scenes. Module 4 explains how. For now, you only need this: **a process cannot name another process's memory**, and the address range is split into two halves.

On 64-bit x86 with the usual setup (called 4-level paging: the way the CPU translates virtual addresses, explained in module 4), the kernel documentation gives:

- user space: addresses `0x0000000000000000` to `0x00007fffffffffff`
- a huge unused gap
- kernel space: from `0xffff800000000000` upward

You will see both kinds of address in Lab 4.

### "Root" is not kernel mode

This is the most common confusion, and a favourite interview question.

**Root** (user ID 0) is a *user account* that the kernel treats as special when it checks permissions. The man page `capabilities(7)` says that privileged processes (effective user ID 0) bypass all kernel permission checks. That is about **permission checks**.

**Ring 0** is a *CPU mode*. A program running as root is still in ring 3. It is allowed to ask the kernel for more, but it still cannot run a privileged instruction itself. You will prove this in Lab 5.

If you remember one sentence from this module: **root is a permission level in software; ring 0 is a privilege level in hardware.**

---

## 3. The only door: system calls

A program in ring 3 cannot touch the disk, the network or other processes' memory. So how does `cat` read a file?

It asks the kernel. The request is called a **system call** (or **syscall**): a numbered request from a program to the kernel. The man page `intro(2)` says a system call is an entry point into the Linux kernel, and `syscalls(2)` calls it the fundamental interface between an application and the kernel.

Examples: `write` (send bytes somewhere), `openat` (open a file), `clone` (create a process), `mmap` (get memory), `mount` (attach a filesystem).

How many are there? The list depends on the CPU type (`syscalls(2)`). On this VM, the system header for x86-64 defines 373 syscall names (**[RAN]**: `grep -c '^#define __NR_' /usr/include/x86_64-linux-gnu/asm/unistd_64.h`). Each name is tied to a number, for example `read` is 0, `write` is 1, `clone` is 56. The numbers have gaps, so 373 is a count of names, not the highest number.

### How one syscall happens

Take `echo hi`. Here is the journey of the word "hi":

1. The program calls `write(1, "hi\n", 3)`. The first number is a **file descriptor**: a small number the kernel uses to name an open file or terminal. `1` is **standard output**, where a program's normal output goes. The second is the text and the third is its length in bytes. `write` is a function in the **C library** (libc; on Ubuntu, **glibc**), a shared collection of ready-made functions that nearly every program uses. Such a function is called a **wrapper** because it wraps the real request.
2. The wrapper puts the **syscall number** into a **register** (a tiny storage slot inside the CPU) and the arguments into other registers. On x86-64, the number goes in `rax`, and the first six arguments go in `rdi`, `rsi`, `rdx`, `r10`, `r8`, `r9`.
3. It runs one special instruction, `syscall`. The CPU switches to ring 0 and jumps to a fixed entry point in the kernel. This switch is the **trap**.
4. The kernel looks at the number, checks the arguments (is this a valid file? is this program allowed?), and does the work.
5. The kernel puts the result in `rax` and returns to ring 3. The program continues.

If something failed, the kernel returns a negative error number. The wrapper turns that into `-1` and stores the error code in a variable called `errno`. This is how `ENOENT` ("no such file") reaches your C code (`intro(2)`, section RETURN VALUE).

Some syscalls have no wrapper in glibc. A program can still use them through `syscall(number, ...)`, a function that does steps 2 and 3 for you (`syscall(2)`).

### Why this matters for containers

There is no other door. Everything a container can do to the machine, it does through syscalls. So whoever controls the syscalls controls the container. That is exactly how **seccomp** works (a kernel feature that filters syscalls; module 9). Your minibox filter is a list of the doors that are left open.

---

## 4. Approaches and trade-offs: how to build a kernel

If the kernel is the referee, how much should the referee do itself?

### Monolithic kernel

Everything runs inside the kernel, in ring 0, in one big program: scheduler, memory manager, filesystems, network stack and **device drivers** (code that knows how to talk to one kind of hardware device; module 6).

- **Good:** fast. Parts talk to each other by calling functions, without crossing any boundary.
- **Bad:** a bug in any part, such as a buggy driver, can crash the whole machine or corrupt everything. All that code is trusted, so a lot of code is a possible attack target.

### Microkernel

Keep only the bare minimum in ring 0 (memory, scheduling, messages between programs). Run drivers, filesystems and network stacks as ordinary programs in user space that send messages to each other.

- **Good:** a crashing driver is just a crashing program. Less trusted code.
- **Bad:** messages between pieces cost time, and the system is harder to design well.

### Hybrid

A middle path: some services run in the kernel, some outside. Some other operating systems are usually described this way. I did not check any specific product against a primary source, so I make no claims about them here.

### Where Linux sits

**Linux is monolithic, with loadable modules.** A **kernel module** is a piece of kernel code (often a driver) kept in a separate file and loaded into the running kernel on demand. A loaded module runs in ring 0 like the rest of the kernel, so it is still monolithic. But you do not have to build every feature in permanently.

When Linux is built, each feature is set to one of three states:

- `y`: built into the **kernel image** (the kernel's file on disk, loaded when the machine starts; module 2) and always there
- `m`: built as a module (loaded when needed)
- `n`: not built at all

You will see both `y` and `m` in Lab 2.

### A bit of history

In January 1992, Andrew Tanenbaum (who wrote the microkernel teaching system MINIX) posted "LINUX is obsolete" to a newsgroup. He argued that microkernels had won and that a monolithic Linux was a step backwards. Linus Torvalds replied the same day. He agreed that microkernels are nicer in theory, but argued that Linux was available now and that a monolithic design was simpler to write. The posts are archived in Appendix A of *Open Sources* (O'Reilly, 1999).

Decades later, Linux runs most servers and phones, so the debate was not settled by the theory alone.

### Containers versus virtual machines

You know Docker and Kubernetes, so here is the part that connects them to this module.

- A **virtual machine (VM)** runs a **whole separate kernel** on virtual hardware, supervised by a **hypervisor** (software that creates and runs VMs). Strong separation, but each VM carries its own kernel.
- A **container** is a normal process (or group of processes) on the host. It runs on the **same kernel as the host**. Linux features called **namespaces** (a restricted view of the system) and **cgroups** (limits on resources) give it its boundaries. Module 8 covers both.

The consequences are big. A container does not boot a kernel, so it is usually much lighter and faster to start than a VM (general experience; I did not measure it here). But a kernel bug can affect every container on the host. That is why the sandbox in minibox (module 9) tries to shrink what a container may ask the kernel to do.

---

## 5. Diagrams

### The two worlds

![Diagram: user space (programs, C library) above the privilege boundary, kernel space below it, hardware at the bottom. The syscall instruction is the only door.](images/d1_1.png)

### The journey of `write(1, "hi\n", 3)`

![Diagram: the journey of one write() call from the program through the C library into the kernel and back with the result 3.](images/d1_2.png)

### Monolithic versus microkernel

![Diagram: a monolithic kernel (one big kernel in ring 0) next to a microkernel (a tiny kernel with drivers as separate programs).](images/d1_3.png)

### Virtual machine versus container

![Diagram: virtual machines each boot their own kernel on a hypervisor; containers share one host kernel.](images/d1_4.png)

---

## 6. Hands-on labs

Run these in the VM. Each lab says what it needs and how to read the result.

### Lab 1: Which kernel am I running?

*Safe, read-only.*

```bash
uname -r
uname -m
cat /proc/version
```

**[RAN]**

```
6.8.0-155-generic
x86_64
Linux version 6.8.0-155-generic (buildd@lcy02-amd64-014) (x86_64-linux-gnu-gcc-13 (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0, GNU ld (GNU Binutils for Ubuntu) 2.42) #155-Ubuntu SMP PREEMPT_DYNAMIC Wed Dec  2 12:32:28 UTC 2026
```

**How to read it.**

- `uname` prints information about the running kernel. `-r` is the **release**, `-m` is the machine type (the CPU family).
- `6.8.0` is the upstream Linux version. `-155-generic` is Ubuntu's own build number and flavour. That naming is Ubuntu's convention, not a kernel.org rule.
- `/proc/version` is a file that the kernel generates on the fly when you read it. Per `proc_version(5)`, it identifies the running kernel. Here you see which compiler built it. `/proc` is a **pseudo-filesystem**: it looks like a folder of files, but the content comes from the kernel's memory, not from disk. You will use it a lot.

### Lab 2: The kernel is a program with options

*Safe, read-only.*

```bash
grep -E "^CONFIG_(MODULES|VETH|BRIDGE|SECCOMP|NAMESPACES|PID_NS|NET_NS|CGROUPS|EXT4_FS)=" /boot/config-$(uname -r)
lsmod | head -4
lsmod | grep -E "^(veth|bridge) "
modinfo veth | head -6
```

**[RAN]**

```
CONFIG_CGROUPS=y
CONFIG_NAMESPACES=y
CONFIG_PID_NS=y
CONFIG_NET_NS=y
CONFIG_SECCOMP=y
CONFIG_MODULES=y
CONFIG_BRIDGE=m
CONFIG_VETH=m
CONFIG_EXT4_FS=y

Module                  Size  Used by
dummy                  12288  0
nft_chain_nat          12288  1
xt_MASQUERADE          16384  0

veth                   45056  0
bridge                425984  0

filename:       /lib/modules/6.8.0-155-generic/kernel/drivers/net/veth.ko.zst
alias:          rtnl-link-veth
license:        GPL v2
description:    Virtual Ethernet Tunnel
srcversion:     20072A44461AB497AA33750
depends:        
```

(The `lsmod | head -4` output is cut to 4 lines on purpose. Yours will list more modules.)

**How to read it.**

- `/boot/config-<release>` is the build configuration of your kernel. `=y` means built in. `=m` means module. The features minibox depends on (namespaces, cgroups, seccomp) are `y`: always there. `veth` and `bridge`, the pieces behind `--net`, are `m`.
- `lsmod` lists loaded modules (it formats `/proc/modules`, per `lsmod(8)`). `Used by` counts what depends on each one.
- `modinfo veth` shows a module's file under `/lib/modules/...`. Its `description` says "Virtual Ethernet Tunnel": a **veth** is a virtual network cable with a card at each end. minibox creates one in `veth_create` ([`src/minibox.c:1047`](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1047)) and a bridge in `bridge_create` (line 1028).

**Observed on this VM:** before the first `minibox run --net`, `lsmod` did not list `veth` or `bridge`. After it, both were there. The kernel loaded them on demand when minibox asked for those link types. I saw this happen during Phase 6; I did not run a separate controlled test for this module.

### Lab 3: The kernel has its own workers

*Safe, read-only.*

```bash
ps -eo pid,ppid,comm | head -8
echo "kernel threads (children of pid 2): $(ps -eo ppid | grep -c '^ *2$')"
echo "cmdline bytes of pid 2: $(cat /proc/2/cmdline | wc -c)"
echo "cmdline bytes of pid 1: $(cat /proc/1/cmdline | wc -c)"
```

**[RAN]**

```
    PID    PPID COMMAND
      1       0 systemd
      2       0 kthreadd
      3       2 pool_workqueue_release
      4       2 kworker/R-rcu_g
      5       2 kworker/R-rcu_p
      6       2 kworker/R-slub_
      7       2 kworker/R-netns
kernel threads (children of pid 2): 80
cmdline bytes of pid 2: 0
cmdline bytes of pid 1: 52
```

**How to read it.**

- `ps` lists processes. `PID` is a process's number, `PPID` its parent's number.
- PID 1 is `systemd`: the first program the kernel starts in user space (module 2). PID 2 is `kthreadd`.
- Everything with parent 2 is a **kernel thread**: a worker that lives entirely inside the kernel, with no user-space program behind it. They do housekeeping such as writing dirty data to disk and handling timers.
- A kernel thread has no command line: `/proc/2/cmdline` is empty (0 bytes), while PID 1 has one. That is why tools show kernel threads' names in square brackets. I observed the empty file; the `proc_pid_cmdline(5)` man page only describes zombie processes in that sentence, so the link between "empty" and "kernel thread" is my observation.

So the kernel is not only code that waits for requests. It also runs its own workers.

### Lab 4: Two address ranges

*Part A is safe. Part B needs sudo but only reads.*

```bash
# A: addresses in a normal process (this awk process)
awk '/\[(stack|heap)\]/{print $1, $6}' /proc/self/maps

# B: the address of a kernel function, as a normal user and as root
grep " __x64_sys_write$" /proc/kallsyms
sudo grep " __x64_sys_write$" /proc/kallsyms
cat /proc/sys/kernel/kptr_restrict
```

**[RAN]**

```
2dbd8000-2dc1a000 [heap]
7ffc3a127000-7ffc3a148000 [stack]
0000000000000000 T __x64_sys_write
ffffffff84afe990 T __x64_sys_write
1
```

**How to read it.**

- The first two lines are a process's own memory: the **heap** (memory it asks for while running) and the **stack** (its working space for function calls). Both addresses are small enough to sit in the user half: the stack at `0x7ffc...` is below `0x00007fffffffffff`.
- `/proc/kallsyms` is the kernel's symbol list (`proc_kallsyms(5)`): the names and addresses of kernel functions. `__x64_sys_write` is the kernel side of the `write` syscall from section 3. Its real address, `0xffffffff84afe990`, is in the upper half (above `0xffff800000000000`).
- A normal user sees `0000000000000000`. The kernel hides its addresses on purpose, because they help an attacker. The setting is `kptr_restrict` (kernel docs, `admin-guide/sysctl/kernel`): `1` means addresses are hidden unless you hold a special permission. Ubuntu uses 1 here. Do not assume the docs default (0) applies on your distribution.
- Your address will differ from mine.

### Lab 5: Root cannot use ring 0

*Safe, but it deliberately crashes a tiny program. Uses sudo for the second run.*

```bash
mkdir -p /tmp/m1 && cd /tmp/m1
cat > hlt.c <<'EOF'
int main(void)
{
    __asm__ volatile("hlt");   /* halt the CPU: only allowed in kernel mode */
    return 0;
}
EOF
gcc -o hlt hlt.c
ulimit -c 0                  # ask for no core dump file (affects this terminal only)
./hlt;                         echo "as normal user: exit code $?"
sudo bash -c 'ulimit -c 0; ./hlt'; echo "as root: exit code $?"
kill -l 139
```

**[RAN]** (I ran it from a script, where bash adds a prefix such as `bash: line 13: 17563` before each message; the lines below are trimmed.)

```
Segmentation fault (core dumped)
as normal user: exit code 139
Segmentation fault
as root: exit code 139
SEGV
```

A **core dump** is a snapshot of a crashed program's memory saved to a file, for debugging. The shell may print "core dumped" even though no file is written. I checked: `/var/crash`, where Ubuntu collects crash reports, stayed empty.

**How to read it.**

- `hlt` is an instruction that halts the CPU. It is privileged, so the CPU refuses it in ring 3.
- The kernel turned the CPU's fault into a **signal** (a short message the kernel sends to a process; module 3) called `SIGSEGV`, and the program died. I observed `SIGSEGV`. I did not trace inside the kernel to show the path from the fault to the signal. That is how x86 Linux normally behaves.
- The **exit code** (the number a process hands back when it ends) is 139. The bash manual says that when a command is killed by signal N, bash reports 128+N. Signal 11 is `SIGSEGV`, and 128 + 11 = 139. `kill -l 139` confirms the name.
- **As root, the result is identical.** Root changed nothing, because root is a permission, not a CPU mode.

Clean up later with `rm -rf /tmp/m1`.

### Lab 6: Watch the doors

*Safe.*

```bash
strace -e trace=write echo hi
strace -c ls / > /dev/null
```

**[RAN]**

```
write(1, "hi\n", 3hi
)                     = 3
+++ exited with 0 +++
```

```
% time     seconds  usecs/call     calls    errors syscall
------ ----------- ----------- --------- --------- ----------------
 36.84    0.000007           0        24           close
 26.32    0.000005           0        23           fstat
 21.05    0.000004           4         1           write
 15.79    0.000003           1         2         2 ioctl
  0.00    0.000000           0         7           read
  0.00    0.000000           0        31           mmap
```

(The second table is cut to the first rows. Yours will have more.)

**How to read it.**

- `strace` runs a program and prints each syscall it makes. It uses a kernel feature called `ptrace`, which lets one process stop, watch and control another. minibox's `--trace` flag is a small version of the same idea: `trace_loop` ([`src/minibox.c:836`](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L836)) stops the container at each syscall.
- In the first output, the word `hi` appears in the middle of the line, because strace printed the call just as the program's own output arrived. The call is `write(1, "hi\n", 3) = 3`: file descriptor 1 (standard output), the text, 3 bytes, returned 3. That is the journey from section 3.
- In the second output, `strace -c` counts calls. Even `ls /` makes dozens of syscalls: opening libraries, getting memory (`mmap`), checking files (`fstat`). `errors` counts calls that returned a failure. Two `ioctl` calls failed. That is normal: `ls` asks whether output is a terminal, and here it is not.

### Lab 7: A container shares the host's kernel

*Needs sudo. Needs the minibox repo and rootfs from the project. Creates and removes a temporary cgroup folder. VM only.*

```bash
cd ~/minibox
echo "host:      $(uname -r)  $(grep ^PRETTY /etc/os-release)"
sudo ./build/minibox run ./rootfs /bin/sh -c 'echo "container: $(uname -r)  $(grep ^PRETTY /etc/os-release)"' 2>&1 | grep container:
```

**[RAN]**

```
host:      6.8.0-155-generic  PRETTY_NAME="Ubuntu 24.04.5 LTS"
container: 6.8.0-155-generic  PRETTY_NAME="Alpine Linux v3.25"
```

**How to read it.** Same kernel, different distribution. The container has Alpine's files, but the moment it asks "what kernel are you?", the answer comes from the host's kernel. A container has no kernel of its own. A VM boots its own kernel, so it could report a different release.

---

## 7. Where this shows up in minibox

Commit `46feebd`. Links open the exact lines on GitHub.

| Concept | Where in `src/minibox.c` | What it shows |
|---|---|---|
| A syscall with no glibc wrapper | `sys_pivot_root`, [lines 155-158](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L155-L158) | The comment on line 154 says glibc has no wrapper, so the code calls `syscall(SYS_pivot_root, ...)` itself. This is the raw `syscall(2)` function from section 3. |
| Creating the container | `clone(...)` at [line 1346](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1346), flags at line 1344 | One syscall asks the kernel for a new process with new namespaces. |
| Asking the kernel for memory | `mmap(...)` at [line 1323](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1323) | The child's stack comes from the kernel. |
| Setting the hostname | `sethostname(...)` at [line 1243](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1243), in `child_main` | A syscall that only changes the container's own view (module 8). |
| The list of open doors | `allowed_syscalls[]` at [line 371](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L371) | The seccomp filter's allowlist (module 9). |
| Watching the doors | `trace_loop`, [line 836](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L836) | Your own strace. |

The whole file is user-space code. It never runs in ring 0. Everything it achieves, it achieves by asking the kernel.

---

## 8. Review questions

**1. Name two jobs the kernel does, and say what would go wrong without it.**

*Answer:* Any two of: sharing CPU and memory, protecting programs from each other, hiding hardware differences, providing services such as files and networking. Without the kernel, one buggy program could overwrite another's memory, or hog the CPU, and every program would need to know how to drive every device.

**2. What is the difference between user space and kernel space, and what enforces it?**

*Answer:* Kernel space is where the kernel's code and data live and run, in ring 0. User space is where all other programs run, in ring 3. The CPU enforces the split: ring 3 cannot run privileged instructions, and the memory is split so ring-3 code cannot reach kernel memory.

**3. A program runs as root. Can it run the `hlt` instruction? Explain.**

*Answer:* No. Root is a user account that the kernel treats specially when checking permissions. It is still running in ring 3, so the CPU refuses a privileged instruction. Lab 5 showed the same crash as a normal user. Root and ring 0 are different things.

**4. Describe what happens between `write(1, "hi\n", 3)` in your program and the text appearing on the terminal.**

*Answer:* The glibc wrapper puts the syscall number in `rax` and the arguments in `rdi`, `rsi` and `rdx`, then runs the `syscall` instruction. The CPU switches to ring 0 and jumps into the kernel. The kernel checks the arguments, finds what file descriptor 1 refers to, hands the bytes to the terminal, and returns the byte count in `rax`. The CPU drops back to ring 3, and the wrapper returns 3.

**5. Is a container a small VM? Explain, with evidence from Lab 7.**

*Answer:* No. A VM runs its own kernel on virtual hardware under a hypervisor. A container is an ordinary process on the host's kernel with a restricted view. In Lab 7 the host (Ubuntu) and the container (Alpine) reported the same kernel release, `6.8.0-155-generic`. The consequence: a kernel vulnerability can affect every container, which is why sandboxing the syscalls matters.

---

## 9. Practical exercise

**Goal:** see the same syscalls on the host and inside a container, and prove the container shares the kernel.

**Write** a C program `kinfo.c` that prints its process ID, the kernel release and the machine type in one line, like:

```
pid=17871 kernel=6.8.0-155-generic machine=x86_64
```

Hints: `getpid()` gives the process ID. The `uname()` function (header `<sys/utsname.h>`) fills a `struct utsname` with fields `release` and `machine`.

**Then:**

1. Compile it **statically** (`gcc -static`), so it carries its own copy of the C library. Alpine uses a different C library than Ubuntu, so a normal build would not run there.
2. Run it on the host. Run it again under `strace -e trace=uname,getpid,write ./kinfo`.
3. Copy it into a **temporary copy** of your rootfs (not the real one) and run it in minibox with `--trace`.
4. Answer: Which syscalls did you see in both runs? Which numbers differ, and why? Why is the kernel release the same?

Needs sudo for the copy and the minibox run. VM only. Delete the temporary rootfs when you finish.

<details>
<summary>Solution (try first)</summary>

```c
#include <stdio.h>
#include <sys/utsname.h>
#include <unistd.h>

int main(void)
{
    struct utsname u;

    if (uname(&u) == -1) {
        perror("uname");
        return 1;
    }
    printf("pid=%d kernel=%s machine=%s\n", getpid(), u.release, u.machine);
    return 0;
}
```

```bash
mkdir -p /tmp/ex && cd /tmp/ex
gcc -Wall -Wextra -static -o kinfo kinfo.c
./kinfo
strace -e trace=uname,getpid,write ./kinfo
sudo cp -a ~/minibox/rootfs /tmp/ex/rootfs && sudo cp kinfo /tmp/ex/rootfs/kinfo
cd ~/minibox && sudo ./build/minibox run --trace /tmp/ex/rootfs /kinfo
sudo rm -rf /tmp/ex
```

**[RAN]** on the host:

```
pid=17871 kernel=6.8.0-155-generic machine=x86_64
uname({sysname="Linux", nodename="minibox-lab", ...}) = 0
getpid()                                = 17875
write(1, "pid=17875 kernel=6.8.0-155-gener"..., 50pid=17875 kernel=6.8.0-155-generic machine=x86_64
) = 50
+++ exited with 0 +++
```

(The first line and the strace lines come from two separate runs, so the PIDs differ.)

**[RAN]** inside minibox with `--trace`:

```
[pid 1] uname(0x7fff54fe6c60) = 0
[pid 1] getpid() = 1
[pid 1] write(1, "pid=1 kernel=6.8.0-155-generic m"..., 46) = 46
```

**Answers:**

- Both runs make the same three syscalls: `uname`, `getpid`, `write`.
- The PID differs: 17875 on the host, 1 in the container. The container has its own PID namespace, so its first process is PID 1 (module 8). It is the same process; the number is a different view.
- The `write` length differs (50 versus 46) only because `pid=1` is shorter than `pid=17875`.
- The kernel release is identical. `uname` is a syscall, and both programs ask the same kernel.
- minibox's `--trace` printed `uname(0x7fff54fe6c60)` as a raw number, while strace printed the decoded structure. That is a limit of the small tracer, which decodes only about 85 common syscalls.

</details>

---

## 10. Sources and what I checked

**Checked by running** on the VM: every command output above marked [RAN]; the exercise.

**Checked in the man pages installed on the VM** (the same pages as man7.org, package `manpages` 6.7):

- `syscall(2)`: x86-64 uses the `syscall` instruction. The number goes in `rax`, the result comes back in `rax`, and the arguments go in `rdi`, `rsi`, `rdx`, `r10`, `r8`, `r9`. Also covers calling a syscall with no wrapper.
- `intro(2)`: a system call is an entry point into the kernel. Most syscalls return a negative error number, and the wrapper turns that into -1 plus `errno`.
- `capabilities(7)`: privileged processes (effective UID 0) bypass kernel permission checks.
- `bash(1)`: the exit status after a fatal signal N is 128+N.
- `signal(7)`: `SIGSEGV` is signal 11 on x86 and ARM.

**Checked on man7.org** (online):

- [syscalls(2)](https://man7.org/linux/man-pages/man2/syscalls.2.html): a system call is the fundamental interface between an application and the Linux kernel. The list varies by architecture.
- [proc_version(5)](https://man7.org/linux/man-pages/man5/proc_version.5.html) and [proc_kallsyms(5)](https://man7.org/linux/man-pages/man5/proc_kallsyms.5.html).
- [lsmod(8)](https://man7.org/linux/man-pages/man8/lsmod.8.html).

**Checked in kernel documentation:**

- [x86-64 virtual memory map](https://docs.kernel.org/arch/x86/x86_64/mm.html#complete-virtual-memory-map-with-4-level-page-tables): user space `0000000000000000` to `00007fffffffffff`, kernel space from `ffff800000000000`.
- [kernel sysctl: kptr_restrict](https://docs.kernel.org/admin-guide/sysctl/kernel.html#kptr-restrict).
- `segment.h`: I could not fetch it from git.kernel.org (access refused). I read the copy that ships in the Ubuntu 6.8.0-155 kernel headers on the VM, `/usr/src/linux-headers-6.8.0-155/arch/x86/include/asm/segment.h`, lines 135-138: `__KERNEL_CS` has no `+ 3`, `__USER_CS` has `+ 3`. This is Ubuntu's copy of the upstream file.

**History:** [Appendix A of *Open Sources*](https://www.oreilly.com/openbook/opensources/book/appa.html): Tanenbaum's post of 29 January 1992 and Torvalds' replies. I read the first part of the page only. I did not verify later parts of the thread.

**Not verified, so treat as background:**

- ARM privilege naming, and what other operating systems' kernels look like (I made no specific claims).
- The `y`/`m`/`n` meanings are the standard reading of Kconfig. The page [kconfig-language](https://docs.kernel.org/kbuild/kconfig-language.html) uses `=m` and `=n` but does not spell out the three meanings. Lab 2 shows them in practice.
- That the fault from `hlt` becomes `SIGSEGV` inside the kernel (observed, not traced).
- That the CPU stops ring-3 code from reading kernel memory. This is standard behaviour of the page tables (module 4); I did not demonstrate it.
- "Linux is only the kernel, and a distribution adds the rest": the usual definition, shown here only by Lab 7 and the `uname` output, not by a document I cite.
- Ubuntu's `6.8.0-155-generic` naming convention.

*Next: [Module 2: Linux architecture](02-linux-architecture.md).*
