# Module 6: Devices, drivers, kernel modules and interrupts

*About 100 minutes with the labs. Needs: the Ubuntu 24.04 VM. Builds on modules [1](01-what-a-kernel-is.md) to [5](05-filesystems.md).*

**By the end you can:**

- explain what a device file is, and what "major" and "minor" numbers are
- tell character devices from block devices, and read `lsblk` and `/proc/devices`
- explain what a driver is, and how `udev` and `/sys` fit in
- load, inspect and unload a kernel module, and explain what "loaded on demand" means
- explain what an interrupt is, and read `/proc/interrupts`
- explain why a container gets only a handful of device files, and what happens if it gets more

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64 (the throwaway VM for Labs 1 to 9, the minibox VM for Lab 10). The throwaway VM is a QEMU virtual machine with a virtual disk, so the device names that show up (`QEMU_HARDDISK`, `virtio`) belong to it. Your numbers will differ.

**Safety labels.** Labs 1 to 6 are **Safe** (a few use `sudo` only to read). Lab 7 loads and unloads a kernel module (**changes the system briefly**). Lab 8 creates device files in `/tmp`, removed afterwards. Lab 9 writes 300 MiB to disk. Lab 10 **turns two container protections off** on purpose and reads 512 bytes of the host's disk. Run Labs 7 to 10 only in a VM.

---

## 1. The problem

A computer has many kinds of hardware: disks, network cards, keyboards, screens, clocks, random-number chips. Each speaks its own language. Two problems follow:

1. **Programs should not need to know the hardware.** `cat file` must work the same on any disk from any maker.
2. **Hardware talks first.** A network packet arrives when it wants to, not when the program asks. The CPU cannot sit and check every device constantly.

Linux answers with **device files** and **drivers** (a uniform door to each device), and **interrupts** (the hardware taps the CPU on the shoulder when it needs attention).

---

## 2. Devices and device files

### Everything is a file, again

In module 5 you saw that `cat` works on files, on `/proc`, and so on. Linux goes one step further: **hardware too appears as files**, in the folder `/dev`. A program that wants to write to a disk or read random bytes opens a file and uses `read` and `write`, like any other. These special files are **device files** (also called device nodes).

Lab 1 shows them with `ls -l`. Look at the first character of each line:

```
crw-rw-rw- 1 root root 1, 3 ... /dev/null
brw-rw---- 1 root disk 8, 0 ... /dev/sda
```

`c` means **character device**, `b` means **block device**. And instead of a size, there are two numbers: `1, 3` and `8, 0`.

### Character and block devices

- A **character device** delivers or accepts a **stream of bytes**, one after another, usually without a fixed size or random access. Examples: a terminal, a keyboard, `/dev/null`, `/dev/urandom`.
- A **block device** stores data in fixed-size **blocks** and allows reading or writing any block at any position. Examples: disks, USB sticks. Module 5's filesystems sit on block devices.

(A third kind, **network devices**, is not a file in `/dev`. Network cards are reached through sockets, module 7.)

### Major and minor numbers

The two numbers are the **major** and **minor** device numbers. The man page for `mknod(2)` says the device numbers are what the call needs to identify a device node's device. In practice:

- The **major** number says **which driver** handles the device.
- The **minor** number says **which device** that driver should use.

So `/dev/sda` is major 8, minor 0, and `/dev/sda1` (the first partition) is 8, 1. The kernel keeps a list of major numbers and who owns them: `cat /proc/devices` (Lab 2). The official allocation list is in the kernel docs, `admin-guide/devices`. It lists, for instance, 3 as `/dev/null`, 5 as `/dev/zero` and 9 as `/dev/urandom` (all with major 1), and 8 as SCSI disks. Disks on virtual machines usually appear as `sd`, even though they are not SCSI. That is a naming convention.

**The file is only a name.** A device file holds no data. It is an inode (module 5) of a special type that says "major M, minor N". When you open it, the kernel looks up the driver registered for M and hands it the request. Lab 8 shows that you can create your own device file with `mknod`, and that a device file with a major number that nobody registered gives an error.

Creating device files needs the capability `CAP_MKNOD` (`capabilities(7)`: "create special files using mknod(2)"; `mknod(2)` names it in the `EPERM` description). This is why a container does not get it (Lab 10).

### Some devices have no hardware at all

A few device files are software only. `mknod`'s man page lists them in its examples, and `null(4)`, `random(4)` and `full(4)` describe them:

| Device | Major, minor | Behaviour |
|---|---|---|
| `/dev/null` | 1, 3 | writes are discarded; reads return end-of-file |
| `/dev/zero` | 1, 5 | reads return zero bytes; writes are discarded |
| `/dev/full` | 1, 7 | writes fail with "no space left on device" (`ENOSPC`) |
| `/dev/urandom` | 1, 9 | random bytes from the kernel's generator; the man page calls it "preferred and sufficient in all use cases" (except very early boot, where it recommends `getrandom(2)`) |

These are the three that minibox creates in every container (section 7).

### How `/dev` gets its files: devtmpfs and udev

Who creates all these files? Two helpers:

- The kernel itself mounts **devtmpfs** on `/dev` and puts a node there when it finds a device. In Lab 3 of module 5 you saw `udev devtmpfs` mounted on `/dev`.
- **udev** is a program (a daemon) that listens for **uevents**: messages the kernel sends when a device appears or disappears. `udev(7)` says it manages the permissions of device nodes, creates extra symbolic links such as `/dev/disk/by-label/`, and matches rules against device attributes. (It does not say that udev loads modules.)

Lab 5 shows the symbolic links udev made for my disk: `cloudimg-rootfs -> ../../sda1`.

### `/sys`: the structured view

In module 2 you met `/sys` as one of the three windows into the kernel. `sysfs(5)` says it provides an interface to kernel data structures, and lists `block`, `bus`, `class`, `devices`, `firmware`, `fs`, `kernel`, `module` and more. (The page itself says it is incomplete, so I describe directory contents from what I saw.) Lab 4 and 5 read from it: the size of the disk, whether it is a rotating disk, the path to the device on the (virtual) PCI bus.

---

## 3. Drivers

A **driver** is kernel code that knows how to talk to one kind of hardware. It translates the kernel's generic requests ("read block 100") into the device's own commands. The driver is the reason `cat` does not need to know your disk's brand.

The kernel documents a **driver model**: a common, uniform way of describing buses (such as PCI or USB) and the devices on them, giving each device a directory in sysfs. (The page I fetched is old and short. It does not cover how a driver is matched to a device, so I describe matching only in outline.) The general idea: a bus driver discovers the devices, each device announces an identity, and the kernel finds a driver that says it supports that identity and **binds** them together.

Most drivers are the biggest part of the kernel's code (this is general knowledge; I did not count). That is why the trade-off of module 1 matters:

- **Monolithic**: a buggy driver runs in ring 0 and can crash the whole system.
- **Microkernel**: drivers would be ordinary programs that can crash alone, at the cost of more switching.

Linux chose monolithic and made drivers **loadable**.

---

## 4. Kernel modules

A **kernel module** is a piece of kernel code (usually a driver) in a separate file, with the extension `.ko` (here `.ko.zst`, compressed). It can be loaded into and unloaded from the running kernel. In module 1 you saw `=m` for modules and `=y` for built-in.

The tools (all in the `kmod` package; man pages `lsmod(8)`, `modinfo(8)`, `modprobe(8)`, `depmod(8)`):

| Command | What it does |
|---|---|
| `lsmod` | lists loaded modules (it formats `/proc/modules`) |
| `modinfo NAME` | shows information stored in a module file: description, license, parameters, dependencies, aliases |
| `modprobe NAME` | loads a module, **and the modules it depends on**, finding them in `/lib/modules/<release>` |
| `modprobe -r NAME` | removes a module (and unused dependencies) |
| `depmod` | builds the dependency and alias maps (`modules.dep` and others) that `modprobe` reads |

`modprobe` is the one to use. A low-level `insmod` also exists, which loads one file with no dependency handling (I did not fetch its page; I mention it from general knowledge).

### On-demand loading

Modules also load automatically. When a program asks the kernel for something that a module provides, the kernel can call `modprobe` itself, using an **alias**: a name the module declares for what it can do. The `veth` module declares the alias `rtnl-link-veth` (module 1, Lab 2). So when you run `ip link add ... type veth`, the kernel looks for `rtnl-link-veth` and loads the module. Lab 7 shows this happening live. (I did not read the kernel code for the mechanism, and the `modprobe(8)` page I fetched says little about aliases beyond `--show-alias`, so the mechanism is my reading of the observation.)

### Dangers and safeguards

A loaded module is **ring 0 code**: it has the power of the kernel itself. So:

- Loading modules needs the capability `CAP_SYS_MODULE` ("load and unload kernel modules", `capabilities(7)`). Module 9 will show that containers must not have it.
- The kernel remembers when something unusual was loaded: a **taint**. The kernel docs say that loading a proprietary module sets the `P` flag, and an out-of-tree module sets `O`, and that the kernel stays tainted afterwards. You read the state in `/proc/sys/kernel/tainted`: `0` means not tainted. Why does it matter? Developers often ignore bug reports from tainted kernels, since an unknown module may be the cause. My VM showed `0`.
- A module's removal can have effects you may not expect (Lab 7).

### Approaches and trade-offs

- **Built in (`y`) versus module (`m`).** Built in: always available, needed for booting, no loading step. Module: smaller kernel image, hardware-specific code loaded only when needed, but must be found at runtime (hence the initramfs, module 2).
- **Out-of-tree and proprietary modules** (for example some GPU drivers) allow vendors to ship drivers on their own schedule, at the cost of tainting and of breaking when the kernel changes internally (module 2: Linux keeps its system call interface stable, its internals not).

---

## 5. Interrupts

### The problem: waiting

A program asks the disk for a block. The disk takes a millisecond, which for a CPU is a very long time (millions of instructions). The CPU has two ways to find out when the data is ready:

1. **Polling**: keep asking "are you done yet?" in a loop. Simple, but burns CPU time on nothing, and if there are fifty devices, most of the checking is wasted.
2. **Interrupts**: do something else, and let the device **signal** the CPU when it is ready.

An **interrupt** is a signal from hardware to the CPU that makes it stop what it is doing, save its place, and run a specific piece of kernel code, the **interrupt handler**. When the handler finishes, the CPU resumes the interrupted work. The kernel documentation calls the request line an **IRQ** ("interrupt request"): "an interrupt request from a device", and an IRQ number is "a kernel identifier used to talk about a hardware interrupt source" (`core-api/irq/concepts`). The page does not define the handler or describe how the kernel treats interrupts, so the details below are the standard design, not a quote.

You already met two interrupts without the name:

- **The timer interrupt** is how the scheduler preempts a running process (module 3). A hardware clock fires regularly; each firing takes the CPU into the kernel, which can switch processes.
- **A device interrupt** wakes up a sleeping process when its data has arrived (module 3: the sleeping state).

### Handlers must be quick

While a handler runs, the CPU is busy and (typically) other interrupts of that kind wait. So handlers do the minimum, such as noting that data has arrived, and leave longer work for later. The kernel calls the deferred work **softirqs** and similar mechanisms. `/proc/softirqs` lists their counts (Lab 9). (I could not fetch the man page for `/proc/softirqs`: it returned a 404. The description of the deferral idea is general knowledge.)

### `/proc/interrupts`

The file records the number of interrupts per CPU per I/O device (`proc_interrupts(5)`), and includes internal interrupts, such as `NMI` and `LOC` on x86. The page does not explain the columns. From my output (Lab 9), a line reads: IRQ number, count per CPU, the interrupt controller type, the trigger type, and a name. For example `27: 31384 PCI-MSIX-0000:00:04.0 3-edge virtio1-request`. I read the columns from the output, not from a document.

### Approaches and trade-offs

- **Interrupt per event versus polling or batching.** At very high rates (a fast network card gets millions of packets per second), one interrupt per packet overloads the CPU. Real systems then switch to polling or batch several events per interrupt. (General knowledge, not tested here.)
- **DMA (direct memory access)**: the device writes data straight into RAM, without the CPU copying every byte, and then interrupts once when done. Lab 9 shows the interrupt count is far smaller than the number of blocks written. (The definition is general knowledge; the fetched pages do not cover it.)

---

## 6. Diagrams

### From `cat /dev/sda` to the hardware

![Diagram: read() on /dev/sda goes through the VFS, the block layer and the sd driver to the disk; the disk answers with an interrupt that wakes the program.](images/d6_1.png)

### Major and minor

![Diagram: ls -l of device files: the major number picks the driver, the minor number picks the device.](images/d6_2.png)

### An interrupt

![Diagram: an interrupt: save registers, run the handler in ring 0, return to the program.](images/d6_3.png)

---

## 7. Hands-on labs

Labs 1 to 9 ran on the throwaway VM (1 CPU, 1 GB, a virtual disk).

### Lab 1: Look at device files

*Safe.*

```bash
ls -l /dev/null /dev/zero /dev/full /dev/urandom /dev/tty /dev/sda /dev/sda1
```

**[RAN]**

```
crw-rw-rw- 1 root root 1, 7 Dec 24 17:31 /dev/full
crw-rw-rw- 1 root root 1, 3 Dec 24 17:31 /dev/null
brw-rw---- 1 root disk 8, 0 Dec 24 17:31 /dev/sda
brw-rw---- 1 root disk 8, 1 Dec 24 17:31 /dev/sda1
crw-rw-rw- 1 root tty  5, 0 Dec 24 17:31 /dev/tty
crw-rw-rw- 1 root root 1, 9 Dec 24 17:31 /dev/urandom
crw-rw-rw- 1 root root 1, 5 Dec 24 17:31 /dev/zero
```

**How to read it.**

- `c` for the character devices, `b` for the disk and its partition. The two numbers replace the size.
- Everyone can read and write `null`, `zero`, `full`, `urandom` and `tty` (`rw-rw-rw-`). The disk is `rw-rw----`: only root and the `disk` group. A normal user cannot write a raw disk, which is the sensible default. **A user in the `disk` group effectively has the power to read and overwrite everything.** (That is a consequence of the permissions shown, not something I tested.)
- The numbers match the kernel docs: major 1 holds `null` (3), `zero` (5), `full` (7) and `urandom` (9); major 8 holds SCSI-style disks, with minor 0 the whole disk and 1 the first partition.

### Lab 2: Which driver owns which number?

*Safe.*

```bash
sed -n '1,16p' /proc/devices
grep -A6 '^Block devices' /proc/devices
```

**[RAN]**

```
Character devices:
  1 mem
  4 /dev/vc/0
  4 tty
  4 ttyS
  5 /dev/tty
  5 /dev/console
  5 /dev/ptmx
  5 ttyprintk
  7 vcs
 10 misc
 13 input
 21 sg
 29 fb
 89 i2c
 99 ppdev
Block devices:
  2 fd
  7 loop
  8 sd
  9 md
 11 sr
 65 sd
```

**How to read it.** This is the kernel's own table: major number, then the name of the driver (or the device) that registered it. Major 1 is `mem`, the driver behind `/dev/null`, `zero`, `full` and `urandom`. Block major 8 is `sd`, the one behind `/dev/sda`; 7 is `loop` (disk images mounted as disks); `fd` and `sr` are floppy and optical drives (this VM has virtual ones). The numbers are those of Lab 1.

### Lab 3: The software-only devices

*Safe.*

```bash
head -c 16 /dev/zero | xxd | head -1
head -c 16 /dev/urandom | xxd | head -1
echo hi > /dev/null && echo "wrote to /dev/null: ok"
echo hi > /dev/full; echo "exit=$?"
dd if=/dev/zero bs=1M count=5 2>/dev/null | wc -c
```

**[RAN]**

```
00000000: 0000 0000 0000 0000 0000 0000 0000 0000  ................
00000000: 0224 37c3 c12e cffd 5fad 2724 34db 25db  .$7....._.'$4.%.
wrote to /dev/null: ok
bash: line 5: echo: write error: No space left on device
exit=1
5242880
```

**How to read it.** `zero` gives zeros, `urandom` gives different bytes every time (yours will differ), `null` swallows what you write, and `full` always fails with `No space left on device` (`ENOSPC`), as `full(4)` says. The last line pulled 5 MiB (5,242,880 bytes) from `/dev/zero`: the device is an endless source. A useful pattern: `dd if=/dev/zero of=file bs=1M count=100` makes a 100 MiB file.

### Lab 4: Block devices

*Safe. The last command needs sudo, and only reads 512 bytes.*

```bash
lsblk -o NAME,MAJ:MIN,RM,SIZE,RO,TYPE,MOUNTPOINTS
cat /sys/block/sda/size /sys/block/sda/queue/rotational /sys/block/sda/queue/logical_block_size
sudo dd if=/dev/sda bs=512 count=1 status=none | xxd | tail -2
```

**[RAN]**

```
NAME    MAJ:MIN RM  SIZE RO TYPE MOUNTPOINTS
fd0       2:0    1    4K  0 disk 
sda       8:0    0    6G  0 disk 
├─sda1    8:1    0    5G  0 part /
├─sda14   8:14   0    4M  0 part 
├─sda15   8:15   0  106M  0 part /boot/efi
└─sda16 259:0    0  913M  0 part /boot
sr0      11:0    1   54K  1 rom  
12582912 1 512 
000001e0: 0000 0000 0000 0000 0000 0000 0000 0000  ................
000001f0: 0000 0000 0000 0000 0000 0000 0000 55aa  ..............U.
```

**How to read it.**

- `lsblk` draws the disk `sda` (6 GB) and its partitions. `sda1` (5 GB) is the root filesystem of module 5. `/boot/efi` is the small UEFI partition from module 2. The partition `sda16` has major **259**, not 8: the kernel docs call 259 the "block extended major", used to hold additional partition minors beyond the normal range (the page's wording: "used dynamically to hold additional partition minor"). That is why `sda16` jumps out of the pattern.
- `lsblk` columns `RM`, `RO` mean removable and read-only. The man page I fetched did not define these. I read them from the output: the floppy and CD-ROM are removable, the CD-ROM is read-only.
- `/sys/block/sda/size` is 12,582,912, counted in 512-byte units: 12,582,912 × 512 = 6 GiB, matching `lsblk`. (The unit is my reading; the `sysfs(5)` page is incomplete.) `rotational` is `1`, which means the kernel thinks it is a spinning disk, although the virtual disk is not (a virtual disk reports whatever the hypervisor says). The logical block size is 512 bytes.
- The last two lines are the **end of the first 512 bytes** of the disk, the first sector. It ends with `55 aa`, the classic boot-sector signature. (That the signature is `55aa` is general knowledge, and I only show that the bytes are there.)

### Lab 5: udev and sysfs

*Safe.*

```bash
udevadm info /dev/sda | grep -E "^(E: (DEVNAME|DEVTYPE|SUBSYSTEM|ID_MODEL)|P:)"
ls /sys/class | head -8
cat /sys/class/net/lo/mtu
ls -l /dev/disk/by-label
```

**[RAN]**

```
P: /devices/pci0000:00/0000:00:04.0/virtio1/host0/target0:0:0/0:0:0:0/block/sda
E: DEVNAME=/dev/sda
E: DEVTYPE=disk
E: SUBSYSTEM=block
E: ID_MODEL=QEMU_HARDDISK
accel ata_device ata_link ata_port backlight bdi block bsg
65536
UEFI -> ../../sda15
cidata -> ../../sr0
cloudimg-rootfs -> ../../sda1
```

**How to read it.**

- `udevadm info` prints what udev knows. `P:` is the device's path under `/sys/devices`: the disk hangs off a PCI bus (`pci0000:00/0000:00:04.0`), then a `virtio` controller (the virtual-machine hardware), then a SCSI-style host, target and LUN. The `E:` lines are properties: name, type, subsystem and the model, `QEMU_HARDDISK`, which tells you this is a virtual disk.
- `/sys/class` groups devices **by function** (`net`, `block`, ...) rather than by bus. `/sys/class/net/lo/mtu` is the loopback interface's maximum packet size, 65536 (module 7).
- `/dev/disk/by-label/` holds symbolic links made by **udev**: the filesystem label `cloudimg-rootfs` points to `sda1`. This is the name used by the kernel command line in module 2 (`root=LABEL=cloudimg-rootfs`).

### Lab 6: Modules that are loaded

*Safe.*

```bash
lsmod | wc -l
lsmod | head -4
ls /lib/modules/$(uname -r)/ | head -8
find /lib/modules/$(uname -r) -name "*.ko*" | wc -l
cat /proc/sys/kernel/tainted
```

**[RAN]**

```
51
Module                  Size  Used by
overlay               212992  0
tls                   155648  0
isofs                  61440  0
build initrd kernel modules.alias modules.alias.bin modules.builtin modules.builtin.alias.bin modules.builtin.bin
1013
0
```

**How to read it.**

- 51 lines of `lsmod`, which is 50 loaded modules. The kernel has **1013 module files** available under `/lib/modules/6.8.0-155-generic`. So the large majority are not loaded: only the ones this VM needs.
- `overlay` (module 5's overlay filesystem) shows up because I had used it earlier in the same VM. `isofs` is loaded for the virtual CD-ROM.
- The folder has `modules.alias`, `modules.builtin` and other map files built by `depmod`. They list the aliases and the dependencies, and which features are built in (`=y`) instead.
- `tainted` is `0`: no proprietary or out-of-tree module was loaded (`admin-guide/tainted-kernels`).

### Lab 7: Load a module on demand

*Changes the system briefly: loads and unloads `veth`. Needs sudo. VM only.*

```bash
echo "before: $(lsmod | grep -E '^(veth|bridge) ' | wc -l) of veth,bridge loaded"
modprobe --show-depends bridge | sed "s#/lib/modules/$(uname -r)/kernel/##"
sudo modprobe -n -v veth
sudo ip link add vt0 type veth peer name vt1 && echo "created veth pair"
lsmod | grep -E "^(veth|Module)"
ls /sys/module/veth | tr '\n' ' '; echo
cat /sys/module/veth/refcnt
modinfo -F filename veth | sed "s#.*/kernel/##"; modinfo -F description veth; modinfo -F license veth
sudo modprobe -r veth
sudo ip link del vt0
sudo modprobe -r veth && echo "unloaded"
echo "after: $(lsmod | grep -c '^veth ') veth modules loaded"
```

**[RAN]**

```
before: 0 of veth,bridge loaded
insmod net/llc/llc.ko.zst 
insmod net/802/stp.ko.zst 
insmod net/bridge/bridge.ko.zst 
insmod /lib/modules/6.8.0-155-generic/kernel/drivers/net/veth.ko.zst
created veth pair
Module                  Size  Used by
veth                   45056  0
coresize holders initsize initstate notes refcnt sections srcversion taint uevent 
0
drivers/net/veth.ko.zst
Virtual Ethernet Tunnel
GPL v2
Cannot find device "vt0"
unloaded
after: 0 veth modules loaded
```

(The `0` after the `coresize ...` line is the content of `refcnt`. The first `modprobe -r veth` printed nothing. The `modprobe --show-depends` lines name only the first path pieces after `sed` shortened them.)

**How to read it.**

- `modprobe --show-depends bridge` lists what loading `bridge` would do: first `llc`, then `stp`, then `bridge`. **Dependencies are handled for you.** The `-n -v` dry run for `veth` shows one `insmod` (it has none).
- Before: neither module loaded. I then ran only `ip link add ... type veth`, and did **not** call `modprobe`. Afterwards, `lsmod` shows `veth` loaded (45,056 bytes). The kernel loaded it **on demand** because it needed the `rtnl-link-veth` alias (module 1). This is what happens the first time minibox runs `--net` on a fresh machine.
- `modinfo -F` prints one field: the file, the description, the license.
- **A surprise worth remembering.** `lsmod` said `Used by 0` (and `refcnt` is `0`), so `modprobe -r veth` was allowed, even though a `veth` pair existed. After the removal, my `ip link del vt0` failed with `Cannot find device "vt0"`: removing the module had **removed the interfaces** too. I did not look up why. The lesson I draw from the observation is that "Used by 0" does not mean "nothing uses it", so check before unloading a module on a machine that matters.
- I did not run `depmod` (the maps were already there).

### Lab 8: Make your own device file

*Needs sudo. Creates files in `/tmp` and removes them.*

```bash
sudo mknod -m 666 /tmp/mynull c 1 3
echo hi > /tmp/mynull && echo "wrote to my own null: ok"
ls -l /tmp/mynull; cat /tmp/mynull | wc -c
stat -c "%n: type=%F major=%t minor=%T (hex)" /tmp/mynull /dev/null
sudo mknod /tmp/bogus c 250 0; cat /tmp/bogus
sudo rm -f /tmp/mynull /tmp/bogus
```

**[RAN]**

```
wrote to my own null: ok
crw-rw-rw- 1 root root 1, 3 Dec 24 18:00 /tmp/mynull
0
/tmp/mynull: type=character special file major=1 minor=3 (hex)
/dev/null: type=character special file major=1 minor=3 (hex)
cat: /tmp/bogus: No such device or address
```

**How to read it.**

- I made a node named `/tmp/mynull` with major 1 and minor 3. It behaves exactly like `/dev/null`: writes are accepted, reads return nothing (0 bytes). **The name and location of the file do not matter. Only the numbers do.**
- The first time I ran this without `-m 666`, the file was created with mode `644` (the default minus root's umask 022) and my write failed with `Permission denied`. Device nodes have permissions like any file.
- `/tmp/bogus`, major 250 which no driver on this VM registered, fails with `No such device or address`: the node exists, but nothing answers behind it.

### Lab 9: Interrupts

*Safe (writes 300 MiB to `/tmp`, then deletes it).*

```bash
head -2 /proc/interrupts
grep -E "^ *(LOC|NMI|RES|CAL|TLB):|virtio|i8042|rtc|acpi|timer" /proc/interrupts
cnt() { awk '/virtio.*req/{s+=$2} END{print s+0}' /proc/interrupts; }
echo "before: $(cnt)"
dd if=/dev/zero of=/tmp/x bs=1M count=300 oflag=direct status=none
echo "after writing 300 MiB: $(cnt)"; rm /tmp/x
head -4 /proc/softirqs
a=$(awk '/LOC/{print $2}' /proc/interrupts); sleep 5; b=$(awk '/LOC/{print $2}' /proc/interrupts); echo "timer interrupts per second: $(( (b-a)/5 ))"
```

**[RAN]**

```
           CPU0       
  0:         54   IO-APIC   2-edge      timer
  1:          9   IO-APIC   1-edge      i8042
  8:          0   IO-APIC   8-edge      rtc0
  9:          0   IO-APIC   9-fasteoi   acpi
 11:      54268   IO-APIC  11-fasteoi   virtio0
 12:         15   IO-APIC  12-edge      i8042
 24:          0  PCI-MSIX-0000:00:04.0   0-edge      virtio1-config
 25:          0  PCI-MSIX-0000:00:04.0   1-edge      virtio1-control
 26:          0  PCI-MSIX-0000:00:04.0   2-edge      virtio1-event
 27:      31384  PCI-MSIX-0000:00:04.0   3-edge      virtio1-request
NMI:          0   Non-maskable interrupts
LOC:     153889   Local timer interrupts
RES:          0   Rescheduling interrupts
CAL:          0   Function call interrupts
TLB:          0   TLB shootdowns
before: 31384
after writing 300 MiB: 31919
                    CPU0       
          HI:          0
       TIMER:      29962
      NET_TX:          2
timer interrupts per second: 31
```

**How to read it.**

- Only one column, `CPU0`: this VM has 1 CPU. On a multi-core machine you get a column per CPU, and you can see which CPU handles which device.
- Each row is an interrupt source. `virtio0` is probably the network card and `virtio1-request` the disk's request queue (I named them from the line `virtio1` being the disk's path in Lab 5; `virtio0` is my guess). `i8042` is the keyboard and mouse controller. `LOC` ("local timer interrupts") is the scheduler's timer, with 153,889 so far. The `RES`, `CAL` and `TLB` rows are 0 because there is only one CPU, so no CPU needs to signal another (my reading).
- **Experiment.** The disk's interrupt count went from 31,384 to 31,919: **535 interrupts** to write 300 MiB. That is 300 × 1024 / 535, or about 574 KiB per interrupt. Data moves in big batches, and the device raises one interrupt per completed request. I did not check how many requests there were, so I do not claim a number of blocks per request.
- **Timer.** About 31 timer interrupts per second on this idle VM, measured over 5 seconds. That is the rate of the scheduler's clock here. It is not a fixed 100 or 250 per second: the kernel may skip ticks when idle (a general fact; my config check printed no `CONFIG_HZ` value I could use).
- `/proc/softirqs` shows the deferred work per type (`HI`, `TIMER`, `NET_TX`, ...). The `TIMER` softirq count is 29,962, far below the 153,889 local timer interrupts. I did not work out how the two relate.

### Lab 10: Devices in a container

*Needs sudo and minibox. VM only. **Turns protections off on purpose** in the last test. It only reads 512 bytes of the disk, in a temporary container.*

```bash
cd ~/minibox
sudo ./build/minibox run ./rootfs /bin/sh -c 'ls -l /dev; mknod /dev/mynull c 1 3; echo "mknod exit: $?"; echo hi > /dev/sda; echo "write /dev/sda exit: $?"'
sudo ./build/minibox run --keep-caps ./rootfs /bin/sh -c 'mknod /dev/mynull c 1 3; echo "mknod exit: $?"'
sudo ./build/minibox run --no-seccomp ./rootfs /bin/sh -c 'mknod /dev/mynull c 1 3; echo "mknod exit: $?"'
sudo ./build/minibox run --keep-caps --no-seccomp ./rootfs /bin/sh -c 'mknod /dev/sda b 8 0; echo "mknod sda exit: $?"; head -c 512 /dev/sda | od -An -tx1 | tail -2; ls -l /dev/sda'
```

**[RAN]** (minibox's own status lines filtered out)

```
total 0
crw-rw-rw-    1 root     root        1, 3 ... null
crw-rw-rw-    1 root     root        1, 5 ... zero
crw-rw-rw-    1 root     root        1, 9 ... urandom
mknod: /dev/mynull: Operation not permitted
mknod exit: 1
write /dev/sda exit: 0
--- --keep-caps (seccomp still on)
mknod: /dev/mynull: Operation not permitted
mknod exit: 1
--- --no-seccomp (capabilities still dropped)
mknod: /dev/mynull: Operation not permitted
mknod exit: 1
--- --keep-caps --no-seccomp (both OFF)
mknod sda exit: 0
*
 00 00 00 00 00 00 00 00 00 00 00 00 00 00 55 aa
brw-r--r--    1 root     root        8, 0 ... /dev/sda
```

(The `ls -l /dev` columns are shortened; I added the `---` labels. The last command's `ls` printed the node's major and minor as `8,` followed by the minor number, which I cut.)

**How to read it.**

- **Three device files.** The container's `/dev` is a small tmpfs with exactly `null`, `zero` and `urandom`. It has no `sda`, no `tty`, nothing else. The host's disks are invisible. That is deliberate: `setup_rootfs` makes only these three (section 8).
- **`mknod` fails in the default container** with `Operation not permitted`.
- **Each protection alone blocks it.** With capabilities kept but seccomp on: still blocked. With seccomp off but capabilities dropped: still blocked. I read the cause from the module 9 design, not from a trace: capabilities are about `CAP_MKNOD`, and the seccomp filter is an allowlist of 195 calls, which, as far as I know, does not include `mknod`. I did not verify that `mknod` is absent from `allowed_syscalls[]`.
- **With both protections off**, the container creates a block node `8, 0`, which is the host's real disk, and reads its first sector: it ends with `55 aa`, the same bytes as Lab 4. **The container just read the host's disk.** Nothing else stopped it: minibox does not restrict which devices a container may open (I found no such restriction in the code; I did not search for one exhaustively). A container runtime that wants to allow devices selectively needs a feature for it. I did not look at what Docker uses.
- **A gotcha.** `echo hi > /dev/sda` **succeeded** (exit 0) in the default container. There is no `/dev/sda` there, so the shell simply created an ordinary file with that name in the container's tmpfs. I confirmed a similar case with `/dev/zzz`, which came out as a regular file (`-rw-r--r--`). Not an error, but a trap: writing to a device that does not exist can silently write to a normal file.
- **A tidy-up.** The container's `/dev` was a tmpfs, so all of these nodes vanished when the container ended. The host's `/dev` is unchanged.

---

## 8. Where this shows up in minibox

Commit `46feebd`.

| Concept | Where | What it shows |
|---|---|---|
| A fresh `/dev` | `mount("tmpfs", "/dev", "tmpfs", MS_NOSUID, "mode=755")` at [line 187](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L187) | The container's `/dev` starts empty, so it cannot see the host's devices. |
| Three device files | `devs[]` at [lines 190-194](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L190): `null` (1, 3), `zero` (1, 5), `urandom` (1, 9) | The same major and minor numbers as Lab 1. |
| Creating them | `mknod(devs[i].path, S_IFCHR \| 0666, makedev(...))` at [line 196](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L196), `chmod` at 198 | `S_IFCHR` marks a **character device**. This runs **before** the capabilities are dropped, because the child needs `CAP_MKNOD` to do it (section 2; the order is visible in `child_main`, module 2). |
| Dropping the power | `drop_capabilities`, [line 426](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L426) | After this, the container cannot `mknod` (Lab 10). Module 9. |
| Network modules | `bridge_create` ([line 1028](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1028)) and `veth_create` ([line 1047](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1047)) | They ask the kernel (through netlink, module 7) for links of type `bridge` and `veth`. On a fresh machine, the kernel loads those modules on demand, as in Lab 7. |

minibox never loads a module itself: no `modprobe`, no `init_module` call. The kernel does it for the program. I based this on the observation in modules 1 and 6, not on a search of the whole source.

---

## 9. Review questions

**1. What do the numbers `8, 0` mean in `brw-rw---- 1 root disk 8, 0 /dev/sda`, and what does the `b` mean?**

*Answer:* `b` marks a block device (data in fixed blocks, any position). 8 is the major number: it selects the driver (`sd`, as `/proc/devices` shows). 0 is the minor number: which device of that driver, here the whole first disk. The device file holds no data. It is a name for (major, minor).

**2. I made a file `/tmp/mynull` with `mknod c 1 3`. Does it behave like `/dev/null`? What if I use major 250?**

*Answer:* Yes: only the numbers matter, not the name or the folder (Lab 8). With major 250, which no driver registered, opening it fails with `No such device or address`.

**3. Why can a container not just `mknod /dev/sda b 8 0`, and what happens if two protections are removed?**

*Answer:* Because `mknod` needs the capability `CAP_MKNOD`, which minibox drops, and it is also not allowed by the seccomp filter: each one alone blocked it (Lab 10). With both off, the container created the node and read the host disk's first sector. Other container runtimes need a way to control device access; I did not check which.

**4. What is an interrupt, and why is it better than polling for a disk?**

*Answer:* A signal from hardware that makes the CPU pause its work and run a handler. A disk takes a long time (for a CPU) to answer, and polling would waste CPU time asking again and again. With interrupts the CPU runs other programs and the disk taps it when done. In Lab 9, 300 MiB of writes produced only 535 interrupts.

**5. `lsmod` shows `Used by 0` for `veth`. Is it safe to remove it?**

*Answer:* Not necessarily. In Lab 7, `modprobe -r veth` was allowed with `Used by 0`, and it removed the existing `veth` interface as well. Check what depends on a module in other ways first (interfaces, processes). Also, loading and unloading need `CAP_SYS_MODULE`, since a module runs in ring 0.

---

## 10. Practical exercise

**Goal:** map one real device from hardware to file to driver, and watch its interrupts.

**Do this** (in the VM):

1. With `lsblk`, find your root disk and its major and minor number. Check the same numbers with `ls -l /dev/<disk>`. Find the driver name for that major in `/proc/devices` (block section).
2. With `udevadm info /dev/<disk>`, find the device's path under `/sys/devices`. Follow the path in `/sys` with `ls`. Which bus does the disk sit on?
3. Find the interrupt line for the disk in `/proc/interrupts`. Read its count, write 100 MiB with `dd ... oflag=direct`, read it again. How many interrupts per MiB?
4. Create a device file `/tmp/myzero` that behaves like `/dev/zero`, and show it with `head -c 8 /tmp/myzero | xxd`. Then create one with major 250 and show what `cat` says. Remove both.
5. Load the `veth` module on demand (as in Lab 7), unload it, and check `lsmod` before and after. Then explain why `modprobe -r` worked even though an interface existed.

<details>
<summary>Solution (try first)</summary>

On my VM:

1. `sda` is `8:0`, `ls -l` shows `8, 0`, and `/proc/devices` lists `8 sd` under block devices.
2. `udevadm info` gave the path `/devices/pci0000:00/0000:00:04.0/virtio1/host0/target0:0:0/0:0:0:0/block/sda`. The disk is behind a (virtual) PCI device with a `virtio` controller.
3. The line was `27: ... virtio1-request`. 31,384 before and 31,919 after 300 MiB, so 535 interrupts for 300 MiB, or about 1.8 interrupts per MiB. For 100 MiB, expect roughly a third as many (about 180), but I measured only the 300 MiB case. Your count will differ, because the batching depends on the disk and the kernel.
4. `sudo mknod -m 666 /tmp/myzero c 1 5` then `head -c 8 /tmp/myzero | xxd` prints eight zero bytes. `sudo mknod -m 666 /tmp/bogus c 250 0; cat /tmp/bogus` printed `No such device or address`. (I ran the null and bogus cases; the `zero` case follows from major 1, minor 5 in Lab 1 and the `zero(4)` description, but I did not run it.) Clean up: `sudo rm /tmp/myzero /tmp/bogus`.
5. Lab 7 shows the sequence. The unloading worked because `Used by` was 0: the module itself did not count the interface as a user. I did not find out why the interface disappeared with it.

</details>

---

## 11. Sources and what I checked

**Checked by running** on the VMs: every output marked **[RAN]**. Everything I created (device nodes in `/tmp`, the `veth` pair, the overlay from module 5) was removed, and `veth` ended unloaded.

**Checked on man7.org** (fetched pages, paraphrased):

- [mknod(2)](https://man7.org/linux/man-pages/man2/mknod.2.html): creating device nodes; `S_IFCHR`, `S_IFBLK`; `CAP_MKNOD` appears in the `EPERM` description.
- [null(4)](https://man7.org/linux/man-pages/man4/null.4.html) (the same page covers `zero`), [full(4)](https://man7.org/linux/man-pages/man4/full.4.html), [random(4)](https://man7.org/linux/man-pages/man4/random.4.html): the behaviour of the software devices; `/dev/full` is 1, 7; `urandom` is "preferred and sufficient in all use cases".
- [modprobe(8)](https://man7.org/linux/man-pages/man8/modprobe.8.html), [lsmod(8)](https://man7.org/linux/man-pages/man8/lsmod.8.html), [modinfo(8)](https://man7.org/linux/man-pages/man8/modinfo.8.html), [depmod(8)](https://man7.org/linux/man-pages/man8/depmod.8.html). The pages do not describe alias resolution in detail, and they do not compare `modprobe` with `insmod`.
- [udev(7)](https://man7.org/linux/man-pages/man7/udev.7.html): events from the kernel, rules, device node permissions and links. It does not say that udev loads modules.
- [sysfs(5)](https://man7.org/linux/man-pages/man5/sysfs.5.html): lists the directories; says it is incomplete.
- [proc_interrupts(5)](https://man7.org/linux/man-pages/man5/proc_interrupts.5.html) and [proc_devices(5)](https://man7.org/linux/man-pages/man5/proc_devices.5.html): they do not explain the column layout. [proc_softirqs(5)](https://man7.org/linux/man-pages/man5/proc_softirqs.5.html) returned a 404 when I fetched it.
- [lsblk(8)](https://man7.org/linux/man-pages/man8/lsblk.8.html): it does not define `RM`, `RO` and `TYPE`.
- [capabilities(7)](https://man7.org/linux/man-pages/man7/capabilities.7.html): `CAP_MKNOD` ("create special files using mknod(2)") and `CAP_SYS_MODULE` ("load and unload kernel modules").

**Checked in kernel documentation:**

- [Allocated devices](https://docs.kernel.org/admin-guide/devices.html): major 1 minors 3, 5, 7, 8, 9; major 8 as SCSI disks; major 259 as the block extended major. I read the start and the end of this very long page, not the middle.
- [IRQ concepts](https://docs.kernel.org/core-api/irq/concepts.html): the definitions of IRQ and IRQ number. It does not describe handlers.
- [Driver model overview](https://docs.kernel.org/driver-api/driver-model/overview.html): a common data model for buses and devices. It is an old draft and does not cover matching drivers to devices.
- [Tainted kernels](https://docs.kernel.org/admin-guide/tainted-kernels.html): the `P` and `O` flags; `0` means not tainted.

**Not verified, so treat as background:**

- How drivers are matched to devices; that drivers are the biggest part of the kernel's code.
- How the kernel triggers the on-demand module load (I observed it; I did not read the mechanism).
- Why removing the `veth` module removed the interface although `Used by` was 0.
- What `insmod` does exactly (not fetched); `softirqs` and the deferred-work design; DMA; polling versus interrupt batching at high rates.
- Which interrupt is which device: `virtio0` as a network card is a guess; the rest of the table follows the line names.
- That `mknod` is absent from the seccomp allowlist (I saw the effect, not the list).
- That a user in the `disk` group can read and overwrite everything; what mechanism Docker uses for device access.
- `rotational` being `1` on a virtual disk (a hypervisor report).
- Where exactly the 55aa signature is defined (I only show the bytes).

*Next: [Module 7: Networking](07-networking.md).*
