# Module 2: Linux architecture: boot, system calls, subsystems

*About 90 minutes with the labs. Needs: the Ubuntu 24.04 VM. Builds on [module 1](01-what-a-kernel-is.md).*

**By the end you can:**

- tell the story of a boot, from power button to a login prompt, naming each step
- say what the bootloader, the kernel image, the initramfs and PID 1 each do
- follow one system call from the `syscall` instruction to the kernel function that handles it
- name the main parts of the kernel (the subsystems) and say what each one owns
- find evidence of each step on your own machine

**Labels (same as module 1).** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64, and pasted the output. Your numbers will differ. Every lab here is **Safe** (read-only). A few need `sudo` only because the kernel hides some information from normal users. Those say **Needs sudo (read-only)**.

---

## 1. The problem

When you press the power button, the CPU wakes up with nothing. No kernel, no files, no memory manager, not even a disk driver. The kernel lives on a disk, but reading a disk needs a driver, and the driver is part of the kernel.

Something has to break this loop. It does so in stages, where each stage is small and dumb and only knows how to load the next, bigger stage. That is the **boot**.

The second problem is about size. The kernel is millions of lines of code. If it were a single tangled lump, nobody could change it safely. So it is split into parts, called **subsystems**, with clear jobs. You need a map of those parts before the rest of the course, because every later module is about one of them.

---

## 2. From power button to PID 1

### The stages

Here is the whole story in six steps. Each term is explained right after the list.

1. **Firmware** starts, checks the hardware, and finds something to boot.
2. The **bootloader** loads the kernel image and the initramfs into memory.
3. The **kernel** starts, sets up memory, the CPU and its drivers.
4. The kernel runs the **initramfs**, a small temporary root that helps find the real disk.
5. The kernel mounts the real **root filesystem** and starts **PID 1**.
6. PID 1 starts everything else.

**Firmware** is a small program stored on the motherboard itself, not on the disk, so it is the one thing the CPU can run at power-on. Modern PCs, and most VMs, use **UEFI** firmware. Older ones use **BIOS**. UEFI reads a small **EFI System Partition** on the disk and runs a program from it.

The **bootloader** is that program. On Ubuntu it is **GRUB**. It knows enough about disks to find files, so it can read the kernel from the disk. It also passes the kernel a string called the **kernel command line**, a list of settings such as which disk holds the root filesystem.

Two files matter:

- The **kernel image** (on Ubuntu, `vmlinuz-<release>`) is the kernel itself, compressed into one file. This is the "kernel image" from module 1.
- The **initramfs** (`initrd.img-<release>`) is a small archive that the bootloader loads next to the kernel. Its name means "initial RAM filesystem".

Why an initramfs? The kernel image includes only what every machine needs. Drivers for your specific disk may be **modules** (module 1), kept as files on that disk. But to read the disk, the kernel needs the driver. The initramfs breaks the loop: it is loaded into memory by the bootloader, and it carries the modules and the small tools needed to reach the real disk. The kernel docs describe the idea this way: the bootloader loads a RAM disk that the kernel can use as a first root, so startup can happen in two phases (the `initrd` page at docs.kernel.org).

A **root filesystem** is the tree of files that starts at `/`. The kernel needs one to find any program to run. After the initramfs has done its job, the kernel switches to the real one on disk.

**PID 1** is the first program the kernel starts in user space. The kernel starts exactly one program itself, then everything else descends from it. On Ubuntu, PID 1 is **systemd**. Its job is to start and watch all the services (module 11). If PID 1 ever exits, the kernel panics, because the machine would have no one left to run things. I know that behaviour from general kernel knowledge; I did not test it, because a kernel panic ends the VM.

One more actor, from the start of boot: an **EFI stub** is code added to the front of the kernel image so that UEFI firmware can run the kernel directly, as if it were an EFI program. The kernel docs describe it (`admin-guide/efi-stub`). Most distributions still use GRUB first. I did not check which path your VM uses, so do not assume.

### The story in one diagram

![Diagram: the boot sequence from power on: firmware, bootloader, kernel, initramfs, real root, PID 1.](images/d2_1.png)

### Approaches and trade-offs in booting

- **Everything built into the kernel versus an initramfs.** You could build every driver you will ever need into the kernel image (`y` in module 1). Then you would need no initramfs. But the image grows huge and carries drivers most machines never use. A distribution must work on a million different machines, so it ships a generic kernel and an initramfs. A custom embedded device, where the hardware is known, often builds everything in and skips the initramfs. (This is the general practice; I did not survey real devices.)
- **BIOS versus UEFI.** UEFI can read files from a partition and can verify signatures (Secure Boot). BIOS loads a tiny block from the first sector of the disk and has to chain from there. I did not cover Secure Boot in the labs.
- **systemd versus older init systems.** Module 11 covers this.

---

## 3. Inside the kernel: how a system call is dispatched

In module 1 you saw that a program asks the kernel for something by running the `syscall` instruction, with the **syscall number** in the `rax` register. Now follow what happens on the kernel side.

1. The CPU switches to ring 0 and jumps to a fixed address the kernel set up at boot. On x86-64, the kernel code at that address is called `entry_SYSCALL_64`. It saves the program's registers.
2. It calls a C function, `do_syscall_64`, with the saved registers.
3. That function uses the number from `rax` as a position in an array of function pointers, the **system call table** (`sys_call_table`). Each slot holds the address of one handler. Slot 1 holds the handler for `write`.
4. The handler, named `__x64_sys_write`, does the work.
5. The result goes back into `rax`, the registers are restored, and the CPU returns to ring 3.

In Lab 3 you will see that all four names exist in a running kernel. I got the order of the steps from the standard design of the x86-64 entry path, reading the names; I did not open the kernel source in this course, so treat the order as the standard explanation, not as something I traced.

A **function pointer** is a variable that holds the address of a function, so a program can pick which function to call at run time. A table of them is a fast way to turn "number 1" into "call the write code".

### Not every call needs the door: the vDSO

Crossing into ring 0 and back costs time. For calls that programs make very often and that only need to read information, such as "what time is it?", the kernel offers a shortcut. It maps a tiny shared library into every process, called the **vDSO** ("virtual dynamic shared object"). The C library calls the function inside it, and no mode switch happens. The man page `vdso(7)` says the vDSO exists because some system calls are used so often that their cost can dominate performance, and that the C library uses it for you.

You can see the mapping in every process (Lab 4). **Honest result from my machines:** I wrote a program that calls `clock_gettime` 1000 times and counted the calls with `strace`. All 1000 showed up as real syscalls, on the VM and on my host. If the vDSO had served them, `strace` would not have seen them. I do not know why. Possible causes are the clock source of the machine or the tracer itself, but I did not test those. So I cannot show you the shortcut working. I can only show you that it is mapped.

### Why the numbers differ between lists

Lab 3 compares two lists: the syscall names in the system header file, and the syscall handlers in the running kernel. They do not match. The kernel has more handlers than the header has names, and some names exist in only one of them. A look at the names suggests that many extras are older 32-bit variants (names ending in `_time32` or `16`). I did not check what each one is. This is a reminder that "how many syscalls does Linux have?" has no single answer. It depends on the architecture, the kernel version and what you count (`syscalls(2)`).

---

## 4. The map of the kernel: subsystems

A **subsystem** is a part of the kernel with one clear job and its own internal code. Here is the map. Every later module zooms into one of these.

| Subsystem | Its job | Module |
|---|---|---|
| **Process management and scheduler** | creates and ends processes; decides who runs on the CPU, for how long | 3 |
| **Memory management** | hands out RAM, gives each process its own address space, moves data to disk when RAM is short | 4 |
| **Virtual filesystem (VFS)** and filesystems | one common set of file operations over many kinds of storage | 5 |
| **Block layer** | the path from "read these disk blocks" to the disk driver | 5, 6 |
| **Device drivers** | code for each specific hardware device | 6 |
| **Interrupt handling** | reacts when hardware needs attention | 6 |
| **Network stack** | sockets, TCP/IP, routing, firewall hooks | 7 |
| **Namespaces and cgroups** | per-group views and limits (containers) | 8 |
| **Security** (capabilities, seccomp, Linux Security Modules) | decides who may do what | 9 |
| **IPC** (inter-process communication) | pipes, signals, shared memory, so that processes can talk | 3 |

The official map is the "subsystem APIs" page of the kernel documentation, which groups its documents into core subsystems, human interfaces, networking, storage and others. It lists, among others, memory management, the scheduler, locking, networking, filesystems, block, SCSI and NVMe.

**Linux Security Modules (LSMs)** are a framework that lets security code (AppArmor, for example) hook into the kernel and say yes or no to actions. The kernel docs describe the framework as general support for security modules, and say it can approximate stacking of several modules. Lab 5 shows which ones your VM has active.

### The kernel talks to you through three windows

You will constantly see three special places in the filesystem. None of them is stored on disk. The kernel generates what you read.

- **`/proc`**: information about processes and the kernel itself (`/proc/cpuinfo`, `/proc/meminfo`, `/proc/<pid>/`).
- **`/sys`**: a structured view of devices, drivers and kernel settings (module 6).
- **`/dev`**: files that stand for devices (module 6).

A program reading these files makes ordinary `open` and `read` system calls. The kernel answers by computing the content on the spot. This is why "everything is a file" works in Linux.

### Layers, once more

![Diagram: the layers of Linux: user space, system call interface, kernel subsystems, device drivers, security hooks, hardware.](images/d2_2.png)

(The "about 400 entry points" matches the 373 names in the header and 441 handlers in Lab 3, which is the right order of magnitude, not an exact number.)

### Approaches and trade-offs in the architecture

- **A stable user interface, an unstable inside.** Linux keeps its system calls stable, so old programs keep working, but changes the internals freely. I know this principle from general kernel practice; I did not find a single primary source to cite in this module, so treat it as background. The consequence for you: a container that only uses syscalls works across kernel versions, while a kernel module often breaks and must be rebuilt.
- **Layers cost speed, but give flexibility.** The VFS adds one indirection, and in return one `read` call works on ext4, a network share or `/proc`.

---

## 5. Hands-on labs

### Lab 1: The command line the bootloader gave the kernel

*Safe, read-only.*

```bash
cat /proc/cmdline
[ -d /sys/firmware/efi ] && echo "firmware: UEFI" || echo "firmware: legacy BIOS"
ls -l /boot | grep -E "vmlinuz|initrd|config|System.map"
```

**[RAN]**

```
BOOT_IMAGE=/vmlinuz-6.8.0-155-generic root=LABEL=cloudimg-rootfs ro console=tty1 console=ttyS0
firmware: UEFI
```

and, from `ls -l /boot` (columns trimmed to size and name):

```
  9161713 System.map-6.8.0-155-generic
   287761 config-6.8.0-155-generic
 30736456 initrd.img-6.8.0-155-generic
 15124872 vmlinuz-6.8.0-155-generic
```

(The listing also had `initrd.img`, `vmlinuz` and their `.old` versions: they are symbolic links to the files above.)

**How to read it.**

- `/proc/cmdline` shows the settings passed to the kernel at boot. `root=LABEL=cloudimg-rootfs` says which disk holds the root filesystem, found by its label. `ro` means mount it **read-only** first. `console=ttyS0` sends kernel messages to a serial port (how a VM exposes a console). `BOOT_IMAGE` is the kernel file the bootloader loaded.
- The kernel docs list the command-line parameters in an alphabetical reference (`admin-guide/kernel-parameters`). That page has `init=` ("run specified binary instead of /sbin/init as init process") and `root=` entries. I did not confirm the meaning of `quiet` from the page text.
- `/sys/firmware/efi` exists only when the machine booted through UEFI, so the VM uses UEFI.
- The kernel image is about 15 MB, the initramfs about 30 MB. The kernel is smaller than the archive that helps it start.
- `System.map` is a list of kernel symbol addresses for the debugger. `config-...` is the build configuration you saw in module 1.

### Lab 2: Inside the initramfs

*Safe, read-only. On this VM it worked without `sudo`.*

```bash
lsinitramfs /boot/initrd.img-$(uname -r) | wc -l
lsinitramfs /boot/initrd.img-$(uname -r) | grep -E "^(init|usr/bin/sh|usr/bin/mount)$"
lsinitramfs /boot/initrd.img-$(uname -r) | grep -c "\.ko"
lsinitramfs /boot/initrd.img-$(uname -r) | grep "\.ko" | head -3
```

**[RAN]**

```
882
init
usr/bin/sh
usr/bin/mount
295
usr/lib/modules/6.8.0-155-generic/kernel/arch/x86/crypto/aegis128-aesni.ko.zst
usr/lib/modules/6.8.0-155-generic/kernel/arch/x86/crypto/aesni-intel.ko.zst
usr/lib/modules/6.8.0-155-generic/kernel/arch/x86/crypto/aria-aesni-avx-x86_64.ko.zst
```

**How to read it.**

- The initramfs has 882 entries. One is a file named `init`: the first thing the kernel runs, as the next lab shows. It is a script, run by `sh`, with `mount` available. I did not read the script, so I do not claim what each of its steps does.
- 295 entries have `.ko` in their name: kernel modules, compressed with zstd (`.ko.zst`). This is the module story from module 1 in practice: the kernel image alone does not know every disk, so the initramfs carries drivers.
- Note that `systemd` itself is not in this list of exact matches. I searched for `usr/lib/systemd/systemd` and found nothing, so on this VM the initramfs runs its own script, not systemd. (I did not check whether other systemd files are present.)

### Lab 3: The kernel's own log, and the system call machinery

*Part A needs sudo (read-only). Part B too.*

```bash
dmesg | head -3                      # as a normal user
cat /proc/sys/kernel/dmesg_restrict
sudo dmesg | head -5                 # as root
sudo dmesg | grep -E "Run /init|EXT4-fs .*mounted filesystem|systemd\[1\]: systemd "
```

**[RAN]**

```
dmesg: read kernel buffer failed: Operation not permitted
1
[    0.000000] Linux version 6.8.0-155-generic (buildd@lcy02-amd64-014) (x86_64-linux-gnu-gcc-13 (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0, GNU ld (GNU Binutils for Ubuntu) 2.42) #155-Ubuntu SMP PREEMPT_DYNAMIC Wed Dec  2 12:32:28 UTC 2026 (Ubuntu 6.8.0-155.155-generic 6.8.12)
[    0.000000] Command line: BOOT_IMAGE=/vmlinuz-6.8.0-155-generic root=LABEL=cloudimg-rootfs ro console=tty1 console=ttyS0
[    0.000000] KERNEL supported cpus:
[    0.000000]   Intel GenuineIntel
[    0.000000]   AMD AuthenticAMD
[    1.343022] Run /init as init process
[    1.889623] EXT4-fs (sda1): mounted filesystem 49f4dbbd-3903-43fd-a853-f3182dc12f52 ro with ordered data mode. Quota mode: none.
[    2.187393] systemd[1]: systemd 255.4-1ubuntu8.19 running in system mode (+PAM +AUDIT +SELINUX ...
```

(Output trimmed. The first five `[0.000000]` lines come from `head -5`, the last three from the `grep`. Each line starts with a timestamp, in seconds since the kernel started.)

**How to read it.**

- `dmesg` prints the **kernel ring buffer**: a fixed-size memory area where the kernel writes its messages. A normal user is refused here because the setting `dmesg_restrict` is `1`. The kernel docs say that with `1`, users need the `CAP_SYSLOG` permission (a **capability**, a slice of root's power, module 9).
- The first line (time `0.000000`) is the kernel announcing itself and repeating the command line from Lab 1. This is the same text as `/proc/version` in module 1.
- At `1.343` seconds the kernel prints `Run /init as init process`. This is the step where the kernel starts its first user-space program, the `init` file inside the initramfs from Lab 2.
- At `1.890` the real root filesystem is mounted, **read-only** (`ro`, from the command line). So at this moment the kernel has found its disk.
- Messages tagged `systemd[1]` start at `2.143` (the first one in my log is "Inserted module 'autofs4'"), and the systemd version banner is at `2.187`. The `[1]` is the process ID, so PID 1 is running. The kernel log also carries messages from user programs, because systemd writes to it.
- The numbers show that kernel start-up to PID 1 took about two seconds here. This VM is small and warm; a different machine will differ.
- One loose end: the root filesystem was mounted read-only at boot, but `findmnt` now shows `rw`. Something remounted it read-write. I did not trace which step did that.

Now the system call machinery:

```bash
sudo grep -E " (entry_SYSCALL_64|do_syscall_64|sys_call_table|__x64_sys_write)$" /proc/kallsyms
sudo grep -c " T __x64_sys_" /proc/kallsyms
grep -c "^#define __NR_" /usr/include/x86_64-linux-gnu/asm/unistd_64.h
```

**[RAN]**

```
ffffffff85a00080 T entry_SYSCALL_64
ffffffff85868940 T do_syscall_64
ffffffff85c00320 D sys_call_table
ffffffff84afe990 T __x64_sys_write
441
373
```

**How to read it.** `/proc/kallsyms` lists kernel symbols (module 1). The letter after the address says the type: `T` is code, `D` is data. All the pieces of section 3 exist by name: the entry point, `do_syscall_64`, the table (data, since it is an array) and the `write` handler. All addresses begin with `ffff...`, the kernel half of the address space from module 1. Your addresses will differ, as the kernel randomizes its location on each boot. I know that is standard (it is called KASLR) but I did not demonstrate it.

The two counts: 441 handlers named `__x64_sys_...` in the kernel, but only 373 names in the header. A comparison of the two lists on this VM gave 83 names only in the kernel and 15 only in the header. I did not investigate individual names.

### Lab 4: The vDSO is in every process

*Safe.*

```bash
grep -E "vdso|vvar" /proc/self/maps | awk '{print $1, $6}'
```

**[RAN]**

```
7ffd919b1000-7ffd919b5000 [vvar]
7ffd919b5000-7ffd919b7000 [vdso]
```

**How to read it.** These are two small regions that the kernel placed into the process's memory before it started. `[vdso]` is the shared library from section 3. `[vvar]` is a read-only area where the kernel publishes data, such as the time, for the vDSO code to read. My `man 7 vdso` explains the vDSO; the `[vvar]` purpose is my reading of the layout, which I did not verify further.

### Lab 5: The subsystems you can see

*Safe.*

```bash
cat /sys/kernel/security/lsm; echo
wc -l < /proc/filesystems
head -3 /proc/devices
grep -E "^(MemTotal|MemFree)" /proc/meminfo
ls /sys
ps -p 1 -o pid,ppid,comm,args
```

**[RAN]**

```
lockdown,capability,landlock,yama,apparmor
33
Character devices:
  1 mem
  4 /dev/vc/0
MemTotal:        4003652 kB
MemFree:         2875272 kB
block bus class dev devices firmware fs hypervisor kernel module power 
    PID    PPID COMMAND         COMMAND
      1       0 systemd         /usr/lib/systemd/systemd --system --deserialize=112
```

**How to read it.**

- The first line is the list of active **security modules**. `capability` is the capability system (module 9). `apparmor` is the LSM Ubuntu uses to confine programs. The others are `lockdown`, `landlock` and `yama`. I did not look up each one here.
- `/proc/filesystems` lists the filesystem types the kernel knows. 33 lines here: the VFS from section 4 in action (module 5).
- `/proc/devices` lists the device drivers registered for **character devices** (devices that deliver a stream of bytes; module 6).
- `/proc/meminfo` is the memory manager reporting. The kernel reports in kilobytes; about 4 GB total here (module 4).
- `/sys` has top-level folders such as `block`, `class`, `devices`, `fs`, `kernel`, `module`. These are views of the block layer, device model and modules.
- PID 1 is `/usr/lib/systemd/systemd --system`, with parent PID 0. PID 0 is not a normal process you can list. It stands for "started by the kernel itself". That is my reading, and I did not find it in a man page.

### Lab 6: How long did the boot take?

*Safe, read-only.*

```bash
systemd-analyze
systemd-analyze critical-chain | head -6
```

**[RAN]**

```
Startup finished in 1.815s (kernel) + 6.694s (userspace) = 8.510s 
graphical.target reached after 6.228s in userspace.
```

```
graphical.target @6.228s
└─multi-user.target @6.226s
  └─snapd.seeded.service @5.336s +886ms
```

**How to read it.**

- `systemd-analyze` splits the boot at the moment the kernel hands over to PID 1: 1.8 seconds in the kernel, 6.7 seconds in user space. Total 8.5 seconds.
- `critical-chain` shows the chain of units that decided how long the boot took. The `@` time is when a unit became active, and `+` is how long it took. Here the last link was `snapd.seeded.service`, which took 886 ms. You will meet **units** and **targets** in module 11.
- `systemd-analyze blame` on this VM also listed a 40 s `apt-daily.service` entry. Since the boot finished in 8.5 s, that entry was not on the path to the end of boot. I did not investigate why it is so long. The lesson is that blame shows the time spent per unit, not the time added to boot.

---

## 6. Where this shows up in minibox

Commit `46feebd`. A container "boots" in miniature, and the sequence has the same shape as a real boot: a parent prepares, a child sets up its world, and the child finally runs the program that becomes its **PID 1**.

`child_main` ([line 1232](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1232)) does this, in this order:

| Step in `child_main` | Line | What it is |
|---|---|---|
| waits on a pipe until the parent has set up the cgroup | 1237-1241 | the parent "boots" the limits first |
| `sethostname` | [1243](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1243) | the new world gets a name |
| `setup_rootfs` | [1246](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1246) | the container's root filesystem, like step 5 of the boot story (module 5) |
| `net_setup_child` | [1249](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1249) | the network (module 7) |
| `mask_proc` | [1250](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1250) | locks `/proc` |
| `sandbox` | [1263](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1263) | drops privileges and installs seccomp (module 9) |
| `execvp` | [1265](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1265) | replaces the child with the user's command, which becomes PID 1 inside the container |

The order is not accidental. A comment at line 1248 notes that the network setup must come first because it writes under `/proc/sys`, and then `/proc/sys` is locked for good. Another comment at line 1255 says that `ptrace` must be requested before `sandbox()`, because once the syscall filter is on, `ptrace` is not on the allowed list.

I traced the kernel's view of the same sequence with `strace -f` on the VM. **[RAN]** (first lines, trimmed to fit):

```
execve("./build/minibox", ["./build/minibox", "run", "./rootfs", "/bin/true"], ...) = ...
clone(child_stack=0x706d04bffff0, flags=CLONE_NEWNS|CLONE_NEWUTS|CLONE_NEWIPC|CLONE_NEWPID|CLONE_NEWNET|SIGCHL...
sethostname("minibox", 7)         = 0
mount(NULL, "/", NULL, MS_REC|MS_PRIVATE, NULL) = 0
mount("./rootfs", "./rootfs", NULL, MS_BIND|MS_REC, NULL) = 0
pivot_root("./rootfs", "./rootfs/.pivot_old") = 0
umount2("/.pivot_old", MNT_DETACH) = 0
mount("proc", "/proc", "proc", MS_NOSUID|MS_NODEV|MS_NOEXEC, NULL) = 0
mount("tmpfs", "/dev", "tmpfs", MS_NOSUID, "mode=755") = 0
mount("/proc/sys", "/proc/sys", NULL, MS_BIND, NULL) = 0
```

This is the kernel's side of the table above: each line is one syscall crossing the door. `pivot_root` is the same idea as the kernel's own switch from the initramfs to the real root (the old initrd docs also describe using `pivot_root`, while Ubuntu's own initramfs may do it differently; I did not check).

---

## 7. Review questions

**1. Why does a computer need a bootloader and an initramfs, when the kernel is what runs the machine?**

*Answer:* At power-on nothing is loaded. The firmware can only start a small program, the bootloader, which knows enough about disks to read the kernel image and the initramfs into memory and pass the command line. The kernel may not contain the driver for the disk that holds the root filesystem, since drivers can be modules stored on that disk. The initramfs carries those modules and tools in memory, so the kernel can reach the real disk. It breaks the loop.

**2. What is PID 1, who starts it, and what is its job?**

*Answer:* PID 1 is the first user-space program. The kernel starts it directly, after mounting the root filesystem (on Ubuntu it is systemd). Its job is to start and supervise every other service. Everything else descends from it.

**3. Put these in order: kernel starts, firmware, systemd runs, bootloader, initramfs init runs, real root mounted.**

*Answer:* firmware; bootloader; kernel starts; initramfs init runs; real root mounted; systemd runs. (Lab 3 shows the last four in the log, with timestamps.)

**4. Describe how the kernel finds the code for `write` after a `syscall` instruction.**

*Answer:* The CPU jumps to the kernel's entry point (`entry_SYSCALL_64`), which saves the registers and calls `do_syscall_64`. That function uses the number in `rax` as a position in the system call table, an array of function pointers. Slot 1 points to the `write` handler (`__x64_sys_write`). The handler's result is put in `rax` and the CPU returns to ring 3. (The step order is the standard explanation; I verified that all four names exist in a running kernel, not the order.)

**5. Name four kernel subsystems and what each one owns. Which window into the kernel would you read to inspect each?**

*Answer:* Any four of: scheduler (the CPU; `/proc/<pid>/`), memory management (RAM; `/proc/meminfo`), VFS and filesystems (files; `/proc/filesystems`), network stack (`/proc/net`), device drivers (`/proc/devices`, `/sys`), security modules (`/sys/kernel/security/lsm`).

---

## 8. Practical exercise

**Goal:** build a timeline of your own machine's boot, from real data.

**Do this** (**Needs sudo (read-only)**):

1. Get the bootloader's command line, and say what `root=` and `ro` mean.
2. From `sudo dmesg`, find the timestamps of these four events: kernel announces itself, `Run /init as init process`, the root filesystem is mounted, systemd prints its version banner.
3. From `systemd-analyze`, get the kernel time and the user-space time.
4. In a table, fill each event with its timestamp and its row from the six-stage story in section 2.
5. Answer: why is the root mounted `ro` at first? (Hint: look at Lab 1 and think about what would happen if the machine lost power during boot, and what a read-only mount protects.)

<details>
<summary>Solution (try first)</summary>

```bash
cat /proc/cmdline
sudo dmesg | grep -E "Linux version|Run /init|EXT4-fs .*mounted filesystem|systemd\[1\]: systemd " | cut -c1-70
systemd-analyze | head -1
```

**[RAN]** on my VM (trimmed):

```
[    0.000000] Linux version 6.8.0-155-generic (buildd@lcy02-amd64-014) (x8
[    1.343022] Run /init as init process
[    1.889623] EXT4-fs (sda1): mounted filesystem 49f4dbbd-3903-43fd-a853-f
[    2.187393] systemd[1]: systemd 255.4-1ubuntu8.19 running in system mode
Startup finished in 1.815s (kernel) + 6.694s (userspace) = 8.510s 
```

| Time (s) | Event | Stage |
|---|---|---|
| 0.000 | kernel announces itself | 3: kernel starts |
| 1.343 | `Run /init as init process` | 4: initramfs |
| 1.890 | real root mounted, read-only | 5: real root |
| 2.187 | systemd version banner (`systemd[1]`; its first message is at 2.143) | 5-6: PID 1 |

`root=LABEL=cloudimg-rootfs` tells the kernel which disk holds the root filesystem by its label, and `ro` says to mount it read-only.

**Answer to 5.** The initial read-only mount lets the system check the filesystem for damage and replay its journal before anything writes to it. That is general practice for ext4; my sources here do not state it, and I did not test it. The `ro` itself is on the command line, which I did show.

**Note:** the 1.815 s "kernel" figure from `systemd-analyze` does not equal any of the single timestamps above. I did not work out how `systemd-analyze` places the boundary, so do not expect your numbers to line up exactly.

</details>

---

## 9. Sources and what I checked

**Checked by running** on the VM: every output marked **[RAN]** above. The vDSO test also ran on the host and printed the same result.

**Checked in man pages** (installed on the VM; same as man7.org):

- `vdso(7)`: the vDSO is a small shared library the kernel maps into every process, and exists because some syscalls are so frequent that their cost dominates.
- `syscalls(2)`, `syscall(2)`: the syscall list depends on the architecture.

**Checked in kernel documentation:**

- [initrd](https://docs.kernel.org/admin-guide/initrd.html): the bootloader loads a RAM disk the kernel can use as root, enabling two-phase startup; the page also describes the older `pivot_root` method.
- [kernel-parameters](https://docs.kernel.org/admin-guide/kernel-parameters.html): `init=` and `root=` entries. I read only parts of this very long page.
- [x86 boot protocol](https://docs.kernel.org/arch/x86/boot.html): documents the contract between bootloader and kernel. I read the opening only.
- [EFI stub](https://docs.kernel.org/admin-guide/efi-stub.html): a bzImage can be run directly by UEFI firmware.
- [LSM framework](https://docs.kernel.org/security/lsm.html): general support for security modules, stacking approximated. The page also says that part of its text is outdated.
- [Subsystem APIs](https://docs.kernel.org/subsystem-apis.html): the official subsystem list.
- [sysctl kernel: dmesg_restrict](https://docs.kernel.org/admin-guide/sysctl/kernel.html#dmesg-restrict): `1` means users need `CAP_SYSLOG`.

**Tried and did not help:**

- [admin-guide/init](https://docs.kernel.org/admin-guide/init.html) is about the "No working init found" boot failure. It does not say which program the kernel starts first, so it is not a source for that.
- [process/howto](https://docs.kernel.org/process/howto.html) does not describe the layout of the source tree (`kernel/`, `mm/`, `fs/`, `net/`). I made no claims about it in this module.

**Not verified, so treat as background:**

- The step order inside the syscall entry path (names verified, order not).
- That the kernel panics if PID 1 exits.
- That KASLR randomizes the addresses on each boot.
- That the stable-syscall, unstable-internals rule is a kernel policy.
- That GRUB is used before the kernel on this VM, and what Ubuntu's initramfs `init` script does step by step.
- The reason `clock_gettime` reached the kernel on both machines.
- Why the root is remounted read-write after boot.
- What each active security module (`lockdown`, `landlock`, `yama`) does.

*Next: [Module 3: Processes and scheduling](03-processes-and-scheduling.md).*
