# Module 4: Memory

*About 110 minutes with the labs. Needs: the Ubuntu 24.04 VM and `gcc`. Builds on modules [1](01-what-a-kernel-is.md) to [3](03-processes-and-scheduling.md).*

**By the end you can:**

- explain virtual memory, pages, page tables and page faults, in plain words
- explain why a program can "have" 512 MiB and use almost none of it
- read `free`, `/proc/meminfo` and `/proc/<pid>/maps` and know what each number means
- explain the page cache and why "free memory" is the wrong number to watch
- explain swap and overcommit, and what they trade away
- explain how the OOM killer picks a victim, why exit code 137 shows up, and how a container's memory limit triggers it

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64. Most labs used a throwaway VM with 1 CPU and about 1 GB of RAM, so memory runs out quickly. Lab 8 used the minibox VM. Your numbers will differ.

**Safety labels.** Labs 1 to 4 are **Safe**. Lab 5 **changes the system, harmlessly** (it drops the file cache, which the kernel refills). Lab 6 creates a swap file and removes it. Lab 7 **deliberately runs the machine out of memory** and a process gets killed. Run Labs 5 to 7 only in a VM you can afford to lose, never on a machine with work in progress. Lab 8 needs `sudo` and minibox.

---

## 1. The problem

A computer has a fixed amount of **RAM** (random-access memory: fast, temporary storage that holds the data programs are working on). Fifty programs want to use it at once. This causes four problems:

1. **Protection.** Program A must not be able to read or overwrite program B's data. (In module 1 you saw that this is a main job of the kernel.)
2. **Fitting.** The programs together may want more memory than the machine has.
3. **Simplicity.** A programmer should not have to know where in RAM the program ended up, or what else is running.
4. **Waste.** Most programs ask for much more memory than they use at any moment.

The solution is **virtual memory**: every process gets its own imaginary memory, and the kernel and the CPU quietly connect that imaginary memory to the real RAM, only where and when it is needed.

---

## 2. Virtual memory, step by step

### Addresses

Every byte of RAM has a number, its **address**. A program uses addresses to say where its data is. In module 1 you saw such addresses, like `0x7ffc3a127000`.

There are two kinds:

- A **physical address** is a real location in RAM chips.
- A **virtual address** is the number a program uses. It does not point at RAM directly. The CPU **translates** every virtual address to a physical one, each time a program touches memory.

Why translate? Because the translation is different for every process. Process A's virtual address `0x1000` and process B's `0x1000` can lead to different places in RAM. Neither can even name the other's memory. That gives you protection (problem 1) and simplicity (problem 3) at once. The kernel documentation says virtual memory abstracts physical memory from applications and provides protection and controlled sharing of data between processes (`admin-guide/mm/concepts`).

### Pages

Translating every single byte separately would need a huge table. So memory is cut into equal blocks called **pages**. The translation works page by page. On x86-64 a page is normally 4096 bytes (4 KiB). The kernel docs say the page size is architecture specific. On my VM `getconf PAGESIZE` printed `4096`. Pieces of physical RAM of that size are called **page frames**.

An address then has two parts: which page, and the position inside the page. Only the "which page" part is translated.

### Page tables

The **page table** is the data structure that records, for one process, which virtual page maps to which physical page frame. The kernel builds it and the CPU reads it. The page table is organized as a hierarchy, with several levels (module 1 mentioned "4-level paging"; the kernel docs say page tables are hierarchical). Each process has its own page table, and the kernel switches to the right one when it switches processes (module 3). The page tables themselves take memory. `/proc/meminfo` shows it as `PageTables` (Lab 1).

The part of the CPU that does the translation is the **MMU** (memory management unit), and it keeps recently used translations in a small fast cache called the **TLB** (translation lookaside buffer). These two terms are general computer-architecture knowledge; I did not verify them against a kernel document for this course.

### What if the page is not there? Page faults

Each page-table entry says whether the virtual page currently has a physical page behind it. If not, the CPU cannot translate and raises a **page fault**: an alarm to the kernel (like the faults in module 1). Then the kernel decides what to do. Three cases:

1. **The page was never given RAM yet** (the program just allocated it and now touches it for the first time). The kernel finds a free page frame, fills it with zeros, records it in the page table and lets the program continue. This is called **demand paging**: memory is given out when first used, not when requested.
2. **The page's content is somewhere else** (in a file on disk, or in swap). The kernel reads it in, then continues.
3. **The access is not allowed** (the address is not part of the program's memory at all, or a write to read-only memory). The kernel sends the process `SIGSEGV`, the "Segmentation fault" you saw in module 1.

Cases 1 and 2 differ in cost. `getrusage(2)` calls a fault that needs no disk I/O a **minor fault** and one that needs I/O a **major fault**. Lab 2 counts minor faults.

The key consequence of demand paging is this: **a program can ask for far more memory than it uses, and pay only for what it touches.**

### The size of a process: three numbers

For one process, the kernel reports (`proc_pid_status(5)`):

- **VmSize**: the total size of its **virtual** address space, everything it has mapped, whether touched or not.
- **VmRSS**: the **resident set size**, how much of it is **currently in RAM**. This is the part that really costs memory.
- (`proc_pid_smaps(5)` also gives **Pss**, "proportional share": shared pages are split between the processes that share them, which gives a fairer total.)

Tools like `top` and `ps` show both, often as `VIRT`/`VSZ` and `RES`/`RSS`. When someone says "this process uses 4 GB", ask which number.

### The layout of a process's memory

`/proc/<pid>/maps` lists every region of a process's address space (`proc_pid_maps(5)`). The columns are: address range, permissions (`r` read, `w` write, `x` execute, `p` private copy-on-write or `s` shared), offset into the file, device, inode, and path. Regions come in two kinds:

- **File-backed**: the content comes from a file. The program's own code, and the shared libraries (like `libc`), are mapped from their files, read-only and executable.
- **Anonymous**: no file behind it. Starts as zeros. The **heap** (memory a program asks for while running) and the **stack** (the working space for function calls) are anonymous. So is anything you get from `malloc` of a large size.

The system call that creates a region is **`mmap`** (`mmap(2)`): "create a new mapping in the virtual address space". `MAP_ANONYMOUS` means no file, zero-filled. `MAP_PRIVATE` means a private copy-on-write mapping (changes are not shared and not written back). `MAP_SHARED` means changes are visible to other processes that map the same thing.

### Copy-on-write, again

In module 3 you read that `fork` uses copy-on-write. Now you can say how: after `fork`, parent and child page tables point to the **same** physical pages, marked read-only. When one of them writes, the CPU raises a page fault, the kernel copies that one page, and gives the writer its own copy. Untouched pages stay shared forever. I describe the mechanism from the standard design; `fork(2)` states only that Linux uses copy-on-write pages.

### Approaches and trade-offs

- **Small pages versus huge pages.** Bigger pages need fewer page-table entries and fewer TLB entries, which is faster for programs with large data. But they waste memory if used in small pieces. The kernel docs say x86 can map 2 MiB and even 1 GiB pages, as **huge pages**, and describe **Transparent Huge Pages (THP)**, which use huge pages automatically for anonymous memory. On my VM, `/sys/kernel/mm/transparent_hugepage/enabled` shows `always [madvise] never`: the bracket marks the current choice, `madvise`, meaning only memory that a program asks for with the `madvise` call.
- **Per-process address spaces** cost page-table memory and some translation work, and in return give isolation. A system with no virtual memory is faster to build but cannot protect programs from each other. (The usual argument; I did not measure it.)

---

## 3. What fills RAM

RAM is not just "program memory". The kernel uses it for several things. `free` and `/proc/meminfo` show the pieces.

| Field (`/proc/meminfo`) | What it is | Source |
|---|---|---|
| `MemTotal` | total usable RAM | `proc_meminfo(5)` |
| `MemFree` | completely unused RAM | |
| `MemAvailable` | an estimate of how much a new program could get **without swapping** | |
| `AnonPages` | anonymous memory in use (heap, stack...) | |
| `Cached` | the **page cache**: files read from disk, kept in RAM | |
| `Buffers` | temporary storage for raw disk blocks | |
| `Dirty` | file data changed in memory, not yet written to disk | |
| `Mapped` | files mapped with `mmap`, such as libraries | |
| `Slab` | the kernel's own data structures | |
| `PageTables` | memory used for page tables | |
| `SwapTotal`, `SwapFree` | swap space (section 5) | |

### The page cache

Reading a file from disk is slow compared with RAM. So when you read a file, the kernel keeps a copy of its pages in RAM: the **page cache**. The next read of the same data comes from RAM. Writes go into the cache first, and the changed pages are marked **dirty**; the kernel writes them to disk a little later (`admin-guide/mm/concepts`: file data read or written goes into the cache, and written pages are marked dirty).

This is why a machine that has been running for a while always looks "full": the kernel uses idle RAM as cache. That is good, not bad, because the cache is **reclaimable**: if a program needs memory, the kernel drops cache pages first. Hence:

> **`free` is the wrong number. Look at `available`.**

`free(1)` defines `available` as an estimate of the memory available for new applications without swapping (the same as `MemAvailable`). Lab 1 and Lab 5 show it.

### Reclaim

When RAM runs low, the kernel **reclaims** pages: it frees pages that can be recovered. The kernel docs describe two modes: a background thread, `kswapd`, which starts at a low watermark, and **direct reclaim**, where the program that asked for memory has to wait while the kernel frees some (at a lower "min" watermark). What can be reclaimed:

- **Clean page-cache pages**: just drop them, the file still has the data.
- **Dirty page-cache pages**: write them to disk first, then drop.
- **Anonymous pages**: they have no file to go back to. They can only be moved to swap, if there is swap.

---

## 4. Swap

**Swap** is disk space (a partition or a file) used as an overflow for anonymous pages. When RAM is short, the kernel can **swap out** a rarely used anonymous page to disk, freeing the RAM. If the program touches that page later, there is a major page fault, and the kernel **swaps it in**.

Benefit: the system survives memory pressure, and idle pages stop wasting RAM. Cost: disk is far slower than RAM. If a machine constantly swaps pages out and in, it spends its time moving pages and no work gets done. This state is called **thrashing**. (A usual term; I did not trigger it in the labs.)

The setting `vm.swappiness` tunes how eager the kernel is to swap compared to dropping cache (`admin-guide/sysctl/vm`: a value between 0 and 200, default 60; my VM showed 60).

**Containers and swap.** A container limit on RAM is easy to defeat if the container can spill into swap. So minibox writes `0` to `memory.swap.max` (section 8). I did not check what Docker or Kubernetes do by default.

---

## 5. Overcommit

When a program asks for memory with `mmap` or `malloc`, should the kernel say yes only if it has enough RAM+swap to back it? That would be safe but wasteful, because most programs never touch most of what they ask for. Linux decides with the **overcommit policy**, `vm.overcommit_memory` (`mm/overcommit-accounting`):

| Mode | Name | Rule |
|---|---|---|
| 0 | heuristic (default) | "Obvious overcommits of address space are refused" |
| 1 | always | always say yes |
| 2 | never | total commitments cannot exceed swap plus a share of RAM (by default 50%) |

In mode 0, a request is refused only if it is clearly impossible. Lab 4 shows this. So memory can be **overcommitted**: promised to programs but not backed by actual RAM. The danger comes later: if all programs then touch their memory, the promises cannot be kept. At that moment the kernel has no good option except to kill something. That is the OOM killer.

**The trade-off:** overcommit gives high utilization and fast `fork`/`mmap`, and risks a kill at an unpredictable moment. Mode 2 gives an error at `malloc` time instead (predictable and easier to handle), but wastes memory and breaks programs that map large spaces. I did not test modes 1 or 2.

---

## 6. The OOM killer

**OOM** means out of memory. When the kernel cannot free enough pages by reclaim, the **OOM killer** chooses a process and kills it with `SIGKILL`, so that its memory is freed. The kernel docs say it "selects a task to sacrifice for the sake of the overall system health".

**Which process?** Each process has an **oom score**: a number computed from its memory use. `proc_pid_oom_score(5)` says a higher score makes a process more likely to be chosen. You can read it in `/proc/<pid>/oom_score`. You can bias the choice with `/proc/<pid>/oom_score_adj`, which runs from -1000 to +1000. The man page says -1000 is equivalent to disabling OOM-killing for that task entirely. The sshd daemon on my VM had -1000 (Lab 7), so the kernel will never pick it, and you can still log in when everything else is dying.

**What do you see afterwards?**

- The victim dies of `SIGKILL`: exit status 137 (128 + 9, module 3). Docker and Kubernetes report this as exit code 137, and Kubernetes shows `OOMKilled` (I did not verify the Kubernetes wording in this course).
- The kernel log (`dmesg`) has a line `Out of memory: Killed process ...` with sizes.

**Global OOM versus cgroup OOM.** The kernel can run out of memory for the whole machine (**global** OOM), or one **cgroup** (a group of processes with a resource limit; module 8) can hit its own limit. In the second case, the OOM killer only picks a victim **inside that cgroup**. The cgroup v2 docs say that when a cgroup's usage reaches `memory.max` and cannot be reduced, the OOM killer is invoked in the cgroup. Related files:

| File | What it does (cgroup v2 docs) |
|---|---|
| `memory.max` | hard limit; reaching it invokes the OOM killer in the cgroup |
| `memory.high` | soft limit: the cgroup is throttled and reclaimed hard, but "never invokes the OOM killer" |
| `memory.current` | current usage |
| `memory.events` | counters, including `oom` and `oom_kill` |
| `memory.oom.group` | if set, kill all tasks of the cgroup together |
| `memory.swap.max` | limit for swap use (not covered by the fetched text above; minibox uses it) |

A Kubernetes memory limit becomes a cgroup memory limit on the container. I know this from general knowledge and did not verify it in this course. It explains why a pod can be OOM-killed while the node has plenty of free memory: the kill is decided by the **cgroup**, not by the machine's total.

Two settings change global OOM behaviour (`admin-guide/sysctl/vm`): `oom_kill_allocating_task` (default 0: scan for the best victim; non-zero: kill the process that triggered it) and `panic_on_oom` (default 0: kill a process; 1: panic the machine).

### Approaches and trade-offs

- **Let the kernel kill (default)** versus **a user-space OOM daemon** that acts earlier, versus **`panic_on_oom`**, which is best for clusters that prefer a fast reboot to unpredictable survivors. I did not examine user-space OOM daemons.
- **Limits per container versus the whole machine.** A limit makes the damage local (only that container dies), at the price of killing a container that might have been fine if the machine had spare memory.

---

## 7. Diagrams

### Address translation

![Diagram: the page tables of processes A and B map virtual pages to physical RAM frames; page 3 of A has no frame yet.](images/d4_1.png)

### A page fault on first touch

![Diagram: a page fault: the kernel checks the mapping, then either gives a zeroed frame or sends SIGSEGV.](images/d4_2.png)

### What fills 1 GiB of RAM

![Diagram: what fills RAM: anonymous memory, kernel memory, page cache and free; available is free plus the reclaimable part.](images/d4_3.png)

### When memory runs out

![Diagram: when memory runs out the kernel reclaims cache, then swaps, then the OOM killer sends SIGKILL (exit code 137).](images/d4_4.png)

---

## 8. Hands-on labs

For Labs 2 to 7, use the small program `memlab.c`. It maps memory, touches part of it, and prints the three numbers from section 2.

```c
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

/* Print the process's virtual size, resident size and minor page faults. */
static void show(const char *label)
{
    struct rusage ru;
    char line[256];
    long vsize = 0, rss = 0;
    FILE *f = fopen("/proc/self/status", "r");

    getrusage(RUSAGE_SELF, &ru);
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            sscanf(line, "VmSize: %ld kB", &vsize);
            sscanf(line, "VmRSS: %ld kB", &rss);
        }
        fclose(f);
    }
    printf("%-18s VmSize=%6ld MiB  VmRSS=%6ld MiB  minor_faults=%ld\n",
           label, vsize / 1024, rss / 1024, ru.ru_minflt);
    fflush(stdout);
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s ALLOC_MiB TOUCH_MiB HOLD_SECONDS\n", argv[0]);
        return 2;
    }
    size_t alloc = (size_t)atol(argv[1]) << 20;
    size_t touch = (size_t)atol(argv[2]) << 20;
    int hold = atoi(argv[3]);
    long page = sysconf(_SC_PAGESIZE);

    show("start");
    char *p = mmap(NULL, alloc, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        perror("mmap");
        return 1;
    }
    show("after mmap");
    for (size_t off = 0; off < touch && off < alloc; off += page) {
        p[off] = 1;                       /* first write to a page: page fault */
        if (off && (off % (256UL << 20)) == 0) {
            char label[32];
            snprintf(label, sizeof(label), "touched %zu MiB", off >> 20);
            show(label);
        }
    }
    show("after touching");
    if (hold > 0)
        sleep(hold);
    return 0;
}
```

```bash
mkdir -p ~/m4 && cd ~/m4
# save the code above as memlab.c
gcc -Wall -Wextra -o memlab memlab.c      # it compiled with no warnings for me
```

At the end: `rm -rf ~/m4`.

### Lab 1: How full is my RAM?

*Safe.*

```bash
free -m
grep -E "^(MemTotal|MemFree|MemAvailable|Buffers|Cached|SwapTotal|SwapFree|Dirty|AnonPages|Mapped|Slab|PageTables):" /proc/meminfo
vmstat 1 3
```

**[RAN]** (1 GB VM)

```
               total        used        free      shared  buff/cache   available
Mem:             955         305         164           4         647         650
Swap:              0           0           0
MemTotal:         978380 kB
MemFree:          167972 kB
MemAvailable:     665804 kB
Buffers:           24768 kB
Cached:           590692 kB
SwapTotal:             0 kB
SwapFree:              0 kB
Dirty:               292 kB
AnonPages:         62000 kB
Mapped:            49988 kB
Slab:              90488 kB
PageTables:         2344 kB
procs -----------memory---------- ---swap-- -----io---- -system-- -------cpu-------
 r  b   swpd   free   buff  cache   si   so    bi    bo   in   cs us sy id wa st gu
 0  0      0 167972  24768 637996    0    0   496  1106  210    2  5  2 92  1  0  0
 1  0      0 167972  24768 638040    0    0     0     0   49   51  0  0 100  0  0  0
 0  0      0 167972  24768 638040    0    0     0     0   26   29  0  0 100  0  0  0
```

**How to read it.**

- `free` shows only **164 MiB free** out of 955, which looks alarming. But **650 MiB is available**: 647 MiB sits in `buff/cache`, and the kernel will drop it the moment a program needs room. The machine is healthy. (Note the two views: `free` says 647 for buff/cache; `/proc/meminfo` says `Cached` is 590 MiB. `free(1)` defines `cache` as page cache plus reclaimable slab, so the numbers differ.)
- `AnonPages` is only 62 MB: the actual memory of programs. The rest is cache, kernel structures (`Slab` 88 MB) and page tables (2.3 MB).
- There is no swap: `SwapTotal` is 0.
- `vmstat` columns (`vmstat(8)`): `r` runnable processes, `b` blocked on I/O, `swpd` swap used, `si`/`so` memory swapped in/out per second, `bi`/`bo` blocks in/out per second, `us`/`sy`/`id`/`wa` CPU time in user code, kernel, idle, waiting for I/O. The first row is an average since boot; the following rows are per second. Here the machine is idle (99-100% `id`) and nothing is swapping.

### Lab 2: Virtual is not real

*Safe.*

```bash
./memlab 512 0 0        # map 512 MiB, touch nothing
echo ---
./memlab 512 256 0      # map 512 MiB, touch half
```

**[RAN]**

```
start              VmSize=     2 MiB  VmRSS=     1 MiB  minor_faults=80
after mmap         VmSize=   514 MiB  VmRSS=     1 MiB  minor_faults=83
after touching     VmSize=   514 MiB  VmRSS=     1 MiB  minor_faults=83
---
start              VmSize=     2 MiB  VmRSS=     1 MiB  minor_faults=79
after mmap         VmSize=   514 MiB  VmRSS=     1 MiB  minor_faults=82
after touching     VmSize=   514 MiB  VmRSS=   257 MiB  minor_faults=65618
```

**How to read it.**

- After `mmap` of 512 MiB, `VmSize` jumped by 512 MiB, but `VmRSS` did not move. The kernel only wrote down "this range is valid". No RAM was given out yet.
- In the second run, the program wrote one byte into every 4096th byte of the first 256 MiB. That is 256 × 1024 / 4 = **65,536 pages**. `minor_faults` rose from 82 to 65,618, which is **exactly 65,536 more**. Each first touch caused one page fault, and the kernel handled each by giving out a zeroed page. `VmRSS` grew by 256 MiB, as expected.
- The 512 MiB mapping with half touched uses 257 MiB of RAM, not 514.
- This is demand paging, measured.

### Lab 3: The address space of a process

*Safe.*

```bash
sleep 30 & P=$!
head -12 /proc/$P/maps
grep -E "\[(heap|stack|vvar|vdso)\]" /proc/$P/maps
wc -l < /proc/$P/maps
kill $P
```

**[RAN]** (columns cut to fit)

```
5e58fba24000-5e58fba26000 r--p 00000000 08:01 1997        /usr/bin/sleep
5e58fba26000-5e58fba2a000 r-xp 00002000 08:01 1997        /usr/bin/sleep
5e58fba2a000-5e58fba2b000 r--p 00006000 08:01 1997        /usr/bin/sleep
5e58fba2b000-5e58fba2c000 r--p 00007000 08:01 1997        /usr/bin/sleep
5e58fba2c000-5e58fba2d000 rw-p 00008000 08:01 1997        /usr/bin/sleep
5e590986c000-5e590988d000 rw-p 00000000 00:00 0           [heap]
73fa57000000-73fa572eb000 r--p 00000000 08:01 7679        /usr/lib/locale/locale-archive
73fa57400000-73fa57428000 r--p 00000000 08:01 6578        /usr/lib/x86_64-linux-gnu/libc.so.6
73fa57428000-73fa575b0000 r-xp 00028000 08:01 6578        /usr/lib/x86_64-linux-gnu/libc.so.6
73fa575b0000-73fa575ff000 r--p 001b0000 08:01 6578        /usr/lib/x86_64-linux-gnu/libc.so.6
73fa575ff000-73fa57603000 r--p 001fe000 08:01 6578        /usr/lib/x86_64-linux-gnu/libc.so.6
73fa57603000-73fa57605000 rw-p 00202000 08:01 6578        /usr/lib/x86_64-linux-gnu/libc.so.6
...
5e590986c000-5e590988d000 rw-p 00000000 00:00 0           [heap]
7ffc86412000-7ffc86433000 rw-p 00000000 00:00 0           [stack]
7ffc865ac000-7ffc865b0000 r--p 00000000 00:00 0           [vvar]
7ffc865b0000-7ffc865b2000 r-xp 00000000 00:00 0           [vdso]
37
```

**How to read it.**

- **The program itself:** five regions of `/usr/bin/sleep`. The one with `r-xp` (read, execute, private) is the **code**. `r--p` regions are read-only data. The `rw-p` one is writable data.
- **The heap:** `rw-p`, device `00:00`, inode `0`: anonymous, no file behind it. Size: `0x21000` bytes, about 132 KiB.
- **Shared libraries:** `libc.so.6` appears in several regions, again with `r-xp` for the code. Many processes map the same library file, and the kernel keeps **one copy** of its code in RAM and shares it.
- **The stack** is anonymous too, and `[vvar]` and `[vdso]` are the kernel's pages from module 2.
- 37 regions in a 30-second `sleep`. Note the layout: the program and heap are around `0x5e..`, the libraries around `0x73..`, the stack at `0x7ffc...`. These addresses are randomized on every run (a defence against attacks; I did not test this here, I only noticed that the numbers differ from the module 1 run).
- I did not run `smaps`, so I have no output for `Pss`.

### Lab 4: The kernel says yes, and the kernel says no

*Safe.* This VM has 955 MiB of RAM and no swap.

```bash
cat /proc/sys/vm/overcommit_memory
./memlab 600 0 0 | tail -1
./memlab 1500 0 0; echo "exit=$?"
./memlab 8192 0 0; echo "exit=$?"
```

**[RAN]**

```
0
after touching     VmSize=   602 MiB  VmRSS=     1 MiB  minor_faults=102
start              VmSize=     2 MiB  VmRSS=     1 MiB  minor_faults=81
mmap: Cannot allocate memory
exit=1
start              VmSize=     2 MiB  VmRSS=     1 MiB  minor_faults=81
mmap: Cannot allocate memory
exit=1
```

**How to read it.**

- Mode 0 (heuristic). A 600 MiB mapping, well within RAM, was accepted. 1500 MiB (more than RAM plus swap) was **refused** with `ENOMEM` ("Cannot allocate memory"), and so was 8 GiB. That matches "obvious overcommits of address space are refused".
- Note what the experiment does **not** show: how much you can map before the refusal. I tried only three sizes. My claim that the rule compares one request with RAM plus swap is my reading of the docs' wording ("obvious"), not something I measured.
- Refusal happens at `mmap` time, with a clean error. An OOM kill (Lab 7) happens later, with no warning to the program.

### Lab 5: The page cache

*Changes the system, harmlessly: drops the file cache. Needs sudo.* Make a 300 MiB file, drop all caches, then read it twice.

```bash
TIMEFORMAT="  took %R s"
cached() { awk '/^Cached/{print int($2/1024)}' /proc/meminfo; }
dd if=/dev/urandom of=big bs=1M count=300 status=none; sync
echo "Cached before drop: $(cached) MiB"
echo 3 | sudo tee /proc/sys/vm/drop_caches >/dev/null
echo "Cached after drop:  $(cached) MiB"
echo "cold read:"; time cat big > /dev/null
echo "Cached after read:  $(cached) MiB"
echo "warm read:"; time cat big > /dev/null
rm big
```

**[RAN]**

```
Cached before drop: 681 MiB
Cached after drop:  56 MiB
cold read:
  took 0.227 s
Cached after read:  356 MiB
warm read:
  took 0.034 s
```

**How to read it.**

- `drop_caches` with `3` frees the page cache and reclaimable kernel structures (`admin-guide/sysctl/vm`). It never frees dirty data, and the docs advise against using it outside testing. That is why I ran `sync` first. `Cached` fell from 681 to 56 MiB.
- The first `cat` read from the (virtual) disk in 0.227 s, and `Cached` grew by 300 MiB: the file now lives in RAM.
- The second read took 0.034 s, about **7 times faster**, straight from RAM. On a VM the "disk" is itself fast and cached by the host, so the gap is small here. I would expect it to be larger on a real disk, but I did not measure that.
- `fincore` (`fincore(1)`: reports how many pages of a file are in memory) is not installed on my VMs, so I measured through `Cached` instead.

### Lab 6: Swap

*Changes the system temporarily: creates a swap file and removes it. Needs sudo. VM only.*

```bash
sudo fallocate -l 512M /swapfile && sudo chmod 600 /swapfile
sudo mkswap /swapfile >/dev/null && sudo swapon /swapfile
swapon --show
./memlab 900 900 6 > /dev/null & H=$!
vmstat 1 7
free -m | sed -n 1,3p
wait $H
sudo swapoff /swapfile; sudo rm /swapfile
```

**[RAN]** (`vmstat` lines cut to 80 characters)

```
NAME      TYPE SIZE USED PRIO
/swapfile file 512M   0B   -2
procs -----------memory---------- ---swap-- -----io---- -system-- -------cpu----
 r  b   swpd   free   buff  cache   si   so    bi    bo   in   cs us sy id wa st
 2  0      0 669544   2916  72312    0    0   784  1359  207    2  5  2 92  1  0
 0  0 244628 115004    512  48088  220 244508   408 244508  840  827  2 44 41 13
 0  0 244628  66532    512  48128   84    0   124     0  106   90  0  5 95  0  0
 0  0 244628  66532    644  48104    0    0   132     0   36   51  0  0 99  1  0
 ...
               total        used        free      shared  buff/cache   available
Mem:             955         942          64           4          48          12
Swap:             511         238         273
```

**How to read it.**

- A program touched 900 MiB on a machine with 955 MiB, of which about 300 MiB were already in use. Something had to give.
- Second `vmstat` row: `so` (swapped out per second) is **244,508 KiB**: in that one second the kernel pushed about 239 MiB of anonymous pages to the swap file. `swpd` becomes 244,628 KiB. `bo` (blocks out) shows the same disk write. `sy` (kernel CPU) jumped to 44% and `wa` (I/O wait) to 13%: moving pages costs CPU and disk time.
- `buff/cache` shrank to 48 MiB: the kernel threw away the page cache **before** swapping (section 3: cache is reclaimed first). `available` fell to 12 MiB. The machine was at the edge.
- `free -m` confirms: 238 MiB in swap, 273 MiB free of 511.
- Nothing was killed. Swap absorbed the shortage. That is the benefit. The cost is the slowdown visible as `sy` and `wa`. Even here the effect was short, because the data was touched once and not used again. A program that constantly re-used all 900 MiB would swap in and out repeatedly (thrashing). I did not run that.
- The first row of `vmstat` is the average since boot, with `swpd 0`.

### Lab 7: Run out of memory on purpose

***Deliberately gets a process killed. VM only. Needs sudo for `dmesg`.*** There is no swap here (Lab 6 removed it).

```bash
swapon --show | wc -l      # 0 means no swap
sudo dmesg -C              # clear the kernel log first
bash -c 'echo 500 > /proc/self/oom_score_adj; exec ./memlab 900 900 0'; echo "exit code: $?"
sudo dmesg | grep -E "Out of memory|oom-kill:" | cut -c1-260
```

The `echo 500 > /proc/self/oom_score_adj` line makes the hog a likelier victim, so that the kernel kills it and not something important. Raising your own score does not need root.

**[RAN]**

```
swap devices: 0
start              VmSize=     2 MiB  VmRSS=     1 MiB  minor_faults=218
after mmap         VmSize=   902 MiB  VmRSS=     1 MiB  minor_faults=221
touched 256 MiB    VmSize=   902 MiB  VmRSS=   257 MiB  minor_faults=65758
touched 512 MiB    VmSize=   902 MiB  VmRSS=   513 MiB  minor_faults=131294
bash: line 2:  3984 Killed                  bash -c "echo 500 > /proc/self/oom_score_adj; exec ./memlab 900 900 0"
exit code: 137
[ 1052.514845] oom-kill:constraint=CONSTRAINT_NONE,nodemask=(null),cpuset=/,mems_allowed=0,global_oom,task_memcg=/user.slice/user-1000.slice/session-18.scope,task=memlab,pid=3984,uid=1000
[ 1052.514863] Out of memory: Killed process 3984 (memlab) total-vm:924280kB, anon-rss:774528kB, file-rss:1536kB, shmem-rss:0kB, UID:1000 pgtables:1564kB oom_score_adj:500
```

**How to read it.**

- The 900 MiB `mmap` succeeded (Lab 4: it was not an obvious overcommit). The program was killed while touching it: it printed the 512 MiB line but never the 768 MiB line.
- Shell message: `Killed`. Exit code **137**: 128 + 9, `SIGKILL`.
- Kernel log, line 1: `global_oom` and `constraint=CONSTRAINT_NONE` mean the whole machine was out of memory, not a cgroup limit. Line 2 names the victim: `memlab`, PID 3984, with `anon-rss` of 774,528 kB (about 756 MiB resident when killed) and the `oom_score_adj` of 500 I gave it.
- **A first attempt failed, usefully:** I first asked for 3000 MiB (3000 MiB mapping, touching all). `mmap` refused it at once (Lab 4's rule), so no kill happened. To trigger OOM, the request must be accepted first and exceed RAM only through use.
- **About `oom_score`.** I read these values on the 1 GB VM: PID 1 (systemd): 0. sshd: 0, with `oom_score_adj` -1000. My idle shell: 668. A 300 MiB hog while it ran: 877. In a longer listing, many ordinary services scored between 666 and 740. The hog scoring higher than a shell fits "more memory, higher score". But I **cannot explain why an idle shell or an idle service scores near 666** instead of near 0, and I did not find it in the man page. So use `oom_score` only to compare processes with each other, and treat the absolute number with caution.

### Lab 8: A memory limit in minibox

*Needs sudo and the minibox project. VM only. Uses a temporary copy of the rootfs.*

```bash
mkdir -p /tmp/m4x && cd /tmp/m4x
# save memlab.c here, then build it STATIC so it runs inside the Alpine rootfs
gcc -Wall -Wextra -static -o memlab memlab.c
sudo cp -a ~/minibox/rootfs /tmp/m4x/rf && sudo cp memlab /tmp/m4x/rf/memlab
cd ~/minibox
sudo ./build/minibox run --mem 50M /tmp/m4x/rf /memlab 200 200 0; echo "minibox exit code: $?"
sudo ./build/minibox run --mem 50M /tmp/m4x/rf /memlab 200 20 0
sudo dmesg | grep -E "Memory cgroup out of memory|oom-kill:" | tail -2
sudo rm -rf /tmp/m4x
```

**[RAN]** (some lines cut or removed)

```
--- under a 50M limit, touching 200 MiB
[parent] child's pid on the host: 39303
[parent] cgroup: /sys/fs/cgroup/minibox/39303
[child] my pid inside the namespace: 1
[child] sandbox: no_new_privs=on capabilities=dropped seccomp=on (195 syscalls allowed)
start              VmSize=     1 MiB  VmRSS=     0 MiB  minor_faults=123
after mmap         VmSize=   201 MiB  VmRSS=     0 MiB  minor_faults=125
[parent] summary: peak_processes=1 peak_memory=51200KiB cpu_time=390ms throttled=0
[parent] the kernel OOM-killed 1 process(es) in this container
minibox exit code: 137
--- under a 50M limit, touching only 20 MiB
after touching     VmSize=   201 MiB  VmRSS=    20 MiB  minor_faults=5244
[parent] summary: peak_processes=1 peak_memory=20820KiB cpu_time=9ms throttled=0
[69094.701267] oom-kill:constraint=CONSTRAINT_MEMCG,nodemask=(null),cpuset=/,mems_allowed=0,oom_memcg=/minibox/39303,task_memcg=/minibox/39303,task=memlab,pid=39303,uid=0
[69094.701279] Memory cgroup out of memory: Killed process 39303 (memlab) total-vm:205964kB, anon-rss:50944kB, file-rss:768kB, shmem-rss:0kB, UID:0 pgtables:136kB oom_score_adj:0
```

**How to read it.**

- This machine had 4 GB of RAM, and plenty free. The program was killed anyway, at 50 MiB. The kernel line says `constraint=CONSTRAINT_MEMCG` and `oom_memcg=/minibox/39303`: the limit of the **cgroup** was hit, not the machine's memory. Compare with Lab 7's `CONSTRAINT_NONE` / `global_oom`.
- The victim's `anon-rss` was 50,944 kB, just about the 50 MiB limit (51,200 KiB).
- minibox's own summary shows `peak_memory=51200KiB`, which is exactly the limit, and "the kernel OOM-killed 1 process(es)". The exit code of minibox is 137: the container's process died of `SIGKILL`.
- The second run touched only 20 MiB and finished normally: `peak_memory=20820KiB`, and `minor_faults` rose by about 5120 (20 MiB / 4 KiB) over the baseline of about 123.
- The program reached `after mmap` before dying and never printed `after touching`, because the kill came during the loop.
- No page of the limit was ever borrowed from swap, because minibox sets `memory.swap.max` to 0 (next section).

---

## 9. Where this shows up in minibox

Commit `46feebd`.

| Concept | Where | What it shows |
|---|---|---|
| The memory limit | `cg_write(cg, "memory.max", lim->mem, 1)` at [line 270](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L270) in `cgroup_setup` | The `--mem 50M` value goes into `memory.max`. Reaching it invokes the OOM killer inside the cgroup (Lab 8). |
| No swap for the container | `memory.swap.max` set to `0` at [line 272](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L272) (comment: "no borrowing from the disk") | Without this, a container could exceed its RAM limit by swapping. |
| Reading the results | `report()`, [lines 327-348](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L327): `memory.peak` (line 330) and `memory.events` / `oom_kill` (line 333) | The `peak_memory` figure and the "OOM-killed" line in Lab 8. |
| Memory from `mmap` | the child's stack at [lines 1323-1324](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1323): `mmap(NULL, STACK_SIZE, ..., MAP_PRIVATE \| MAP_ANONYMOUS \| MAP_STACK, ...)`, with `STACK_SIZE` of 1 MiB ([line 33](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L33)) | An anonymous, private mapping, the same kind that `memlab` made. Only the pages the child touches become real RAM. |
| Passing the stack to `clone` | `clone(child_main, stack + STACK_SIZE, ...)` at [line 1346](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1346) | The code passes the **top** of the mapping. That is the standard way on x86, because stacks grow towards lower addresses (general knowledge; I did not verify it in a document). |
| Reading memory of another process | `process_vm_readv` at [line 712](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L712) | The tracer reads the container's memory from outside, to print strings in `--trace`. It works because the two are separate address spaces, and the kernel does the copy (a syscall; module 1). |

I did not test the `process_vm_readv` row in this module; it is from the code map in the project.

---

## 10. Review questions

**1. A program calls `mmap` for 2 GiB, and `top` shows VIRT of 2 GiB but RES of 4 MiB. Is this a bug? Explain.**

*Answer:* No. VIRT is the size of the virtual address space, RES is what is actually in RAM. `mmap` only records that the range is valid. RAM is given out one page at a time, on the first touch (demand paging). Lab 2: a 512 MiB mapping had a resident size of 1 MiB until pages were touched.

**2. What is a page fault, and what are the three things that can follow?**

*Answer:* An alarm the CPU raises when the page-table entry for an address is missing or does not allow the access. Then the kernel either (1) gives a zeroed page to a never-used page of the program (a minor fault), (2) loads the page from a file or swap (a major fault, which needs I/O), or (3) finds the address invalid and sends `SIGSEGV`.

**3. `free` shows 100 MiB free and 4 GiB in buff/cache on a 8 GiB machine. Is the machine out of memory?**

*Answer:* No. Page cache is reclaimable: the kernel drops it when programs need memory. Look at `available`, which estimates what new programs could get without swapping. The machine is out of memory only when `available` is near zero and reclaim fails.

**4. Why does overcommit exist, and what is its cost?**

*Answer:* Programs usually ask for much more memory than they touch, so refusing requests that RAM cannot fully back would waste memory and break things. Mode 0 refuses only "obvious" overcommits. The cost: if programs later touch more than exists, there is no clean error, the kernel's only option is to kill a process (OOM killer), at an unpredictable moment.

**5. A Kubernetes pod is `OOMKilled` (exit code 137), but the node shows 10 GiB free. How is that possible?**

*Answer:* The pod's memory limit is enforced through a cgroup's `memory.max`. When the pod's cgroup hits its limit, the OOM killer runs inside that cgroup and kills one of its processes, regardless of the machine's free memory. Lab 8 reproduced this with minibox: a 4 GB machine, a 50 MiB cgroup limit, `CONSTRAINT_MEMCG` in the kernel log, exit code 137. (That Kubernetes limits map to `memory.max` is general knowledge that I did not verify here.)

---

## 11. Practical exercise

**Goal:** predict memory behaviour with arithmetic, then check it.

**Do this:**

1. Build `memlab` (above). Predict **before running**: if you map 1 GiB and touch 100 MiB, what will `VmSize`, `VmRSS` and the increase in `minor_faults` be? (Page size: `getconf PAGESIZE`.)
2. Run it. Was your prediction right?
3. Pick a mapping size that is larger than your machine's RAM plus swap. Predict what happens, run it, and say which message you get and why.
4. In minibox, run `memlab` with `--mem 30M`, touching 10 MiB, then touching 60 MiB. Predict both results, including the exit code, and the line in `dmesg`.
5. Explain in your own words why these two runs differ although `memlab` asked for the same mapping both times.

*Do 3 and 4 in the VM.*

<details>
<summary>Solution (try first)</summary>

1. 1 GiB mapped, 100 MiB touched: `VmSize` about 1026 MiB (the mapping plus about 2 MiB for the program itself, as in Lab 2), `VmRSS` about 101 MiB, and about 100 × 1024 / 4 = **25,600 more minor faults**. Lab 2's measured version for 256 MiB gave exactly 65,536 extra faults, which is 256 × 1024 / 4.
2. If your numbers differ by a small amount (tens of faults), that is the program's own start-up work (the baseline is about 80 faults). A difference of thousands means your prediction was wrong.
3. `mmap: Cannot allocate memory`, exit status 1. Reason: overcommit mode 0 refuses obviously impossible requests (Lab 4). On a machine with `vm.overcommit_memory=1`, this request would succeed, and the kill would come only on touching. (I did not test mode 1.)
4. With a 30M limit: touching 10 MiB works (peak about 10-11 MiB). Touching 60 MiB: killed, `minibox` prints that the kernel OOM-killed 1 process, exit code 137, and `dmesg` shows `Memory cgroup out of memory: Killed process ...`. I ran this for 50M with 20 and 200 MiB (Lab 8), not for 30M, so the numbers here are a prediction from Lab 8, not a measurement.
5. Mapping (`mmap`) costs no RAM. RAM is charged to the cgroup page by page when the pages are touched, so only the touched amount counts against `memory.max`. With 10 MiB touched, usage stays below the limit. With 60 MiB, usage hits the limit and the OOM killer runs inside the cgroup.

</details>

---

## 12. Sources and what I checked

**Checked by running** on the VMs: every output marked **[RAN]**. `memlab.c` compiled with `-Wall -Wextra` and no warnings, and also built statically for Lab 8. The cleanup was done: swap file removed, temp folders removed, no leftover cgroup folders.

**Checked in kernel documentation** (fetched pages, paraphrased):

- [Concepts overview](https://docs.kernel.org/admin-guide/mm/concepts.html): virtual memory, pages, huge pages, page cache and dirty pages, anonymous memory, reclaim (`kswapd`, direct reclaim), OOM.
- [Overcommit accounting](https://docs.kernel.org/mm/overcommit-accounting.html): modes 0, 1, 2.
- [vm sysctls](https://docs.kernel.org/admin-guide/sysctl/vm.html): `swappiness`, `overcommit_memory`, `drop_caches`, `oom_kill_allocating_task`, `panic_on_oom`.
- [cgroup v2: memory](https://docs.kernel.org/admin-guide/cgroup-v2.html#memory): `memory.max`, `memory.high`, `memory.current`, `memory.events`, `memory.oom.group`. The page text I used did not cover `memory.swap.max`, so my description of it rests on minibox's own comment and Lab 8.
- [Transparent hugepage support](https://docs.kernel.org/admin-guide/mm/transhuge.html): the `enabled` values `always`, `madvise`, `never`. The page does not state the default for the top-level `enabled` file, so I only report what my VM showed.

**Checked on man7.org:**

- [proc_meminfo(5)](https://man7.org/linux/man-pages/man5/proc_meminfo.5.html), [free(1)](https://man7.org/linux/man-pages/man1/free.1.html), [vmstat(8)](https://man7.org/linux/man-pages/man8/vmstat.8.html), [mmap(2)](https://man7.org/linux/man-pages/man2/mmap.2.html), [proc_pid_maps(5)](https://man7.org/linux/man-pages/man5/proc_pid_maps.5.html), [proc_pid_smaps(5)](https://man7.org/linux/man-pages/man5/proc_pid_smaps.5.html), [proc_pid_oom_score(5)](https://man7.org/linux/man-pages/man5/proc_pid_oom_score.5.html), [proc_pid_oom_score_adj(5)](https://man7.org/linux/man-pages/man5/proc_pid_oom_score_adj.5.html), [getrusage(2)](https://man7.org/linux/man-pages/man2/getrusage.2.html), [fincore(1)](https://man7.org/linux/man-pages/man1/fincore.1.html).

**Not verified, so treat as background:**

- What the MMU and TLB are, and that stacks grow downward (general architecture knowledge).
- The step-by-step description of copy-on-write after `fork` (the standard design; `fork(2)` only says copy-on-write is used).
- Overcommit modes 1 and 2 in practice (not run), and the exact refusal threshold in mode 0.
- That a swap-heavy workload thrashes (I showed one burst of swap-out, not sustained thrashing).
- Why an idle shell has an `oom_score` of about 666 on my VMs.
- That `fincore` was missing on both VMs: it was "command not found", I did not look for the package.
- Kubernetes: that limits become `memory.max` and that `OOMKilled` goes with exit code 137. Also Docker's swap default.
- That address randomization applies to the layout in Lab 3 (I only saw the numbers differ between runs).
- The reason `drop_caches` is "not recommended" beyond what the sysctl page states.
- Access to `/proc/<pid>/maps` of other users' processes: the man page says it needs a ptrace permission check; I only read my own.

*Next: [Module 5: Filesystems](05-filesystems.md).*
