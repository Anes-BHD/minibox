# Module 13: Troubleshooting

*About 150 minutes with the labs. Needs: the Ubuntu 24.04 VM (a throwaway one) and everything before it: this module uses modules [2](02-linux-architecture.md) (system calls), [3](03-processes-and-scheduling.md) (processes), [4](04-memory.md) (memory), [5](05-filesystems.md) (files), [7](07-networking.md) (networking), [9](09-capabilities-seccomp-security.md) (seccomp) and [11](11-admin-systemd-logs-storage.md) (systemd and logs).*

**Learning goals:**

- follow a method instead of guessing: describe the symptom, check each resource, narrow down, change one thing, verify
- read `uptime`, `top`, `vmstat`, `free`, `ps` and `ss`, and say what each number counts
- tell "busy" (a program using the CPU) from "waiting" (a program stuck on a disk or a network)
- use `strace` to see which system call fails and why, and `perf` to see which function burns the CPU
- find the real reason a service did not start, a process was killed, or a disk is "full"
- diagnose a program somebody else wrote, such as a broken minibox, from its symptoms

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64 (the throwaway VM; Lab 9 ran in the minibox VM, on temporary copies). Numbers such as PIDs, times and addresses are different on every run: other runs will not match.

**Safety labels.** Lab 1 only reads (**Safe**, one command needs `sudo`). The others start a test program that I wrote, or a test service, and remove it again at the end (**Changes the system**). **`strace` slows a program down a lot and `perf` can read kernel addresses: on a production machine, attach to a process only when it is unavoidable, and only for a short time.** Do not run the labs on a machine that matters; I ran them in a VM. Lab 3 writes to the disk for about 15 seconds; Lab 7 makes a program eat memory inside a 40 MB limit; Lab 4 and the exercise use a network namespace (module 8) so nothing outside it is touched.

---

## 1. The problem

Something is wrong. A person says "the server is slow", "the site is down", "the disk is full". That is a **symptom**: what a person sees. It is not a **cause**: what is actually broken. Between the two there is a gap, and the beginner's way to cross it is to restart things, change settings, and hope.

That fails for three reasons:

- A restart destroys the evidence (the stuck process, the full memory, the open connections) and often "fixes" the problem for an hour, so it returns.
- Changing several things at once means nobody learns which one mattered.
- "Slow" can come from the CPU, the memory, the disk, the network, or from the program's own logic. Each needs a different fix.

Troubleshooting is a skill with a method, and the tools are the easy part. Everything in this course so far is what troubleshooting works **with**: the process states of module 3, the memory numbers of module 4, the `df` and `du` of module 5, the connection states of module 7, the `journalctl` of module 11.

---

## 2. A method, in plain words

1. **Say the symptom exactly.** "Slow" is not enough. *What* is slow, *since when*, *for whom*, *compared to what*? "The `/report` page takes 12 s instead of 2 s, since 14:00" is a symptom that can be worked with.
2. **Look before touching anything.** Take a snapshot of the machine's state (Lab 1) **before** restarting anything. Evidence first.
3. **Check each resource.** The **USE method** (Brendan Gregg) says: "for every resource, check utilization, saturation, and errors". Those three words:
   - **Utilization**: how busy the resource is, as a share of time (a CPU at 90% busy).
   - **Saturation**: how much extra work is **waiting** because the resource is too busy (a queue of programs that want the CPU, a pile of requests for a disk).
   - **Errors**: how many times it reported a failure (a disk read error, a dropped network packet).
   The **resources** are the CPUs, the memory, the storage devices and the network interfaces (the page lists more physical parts; I use these four).
4. **Narrow down** from the whole machine to one process, then to one system call or one function.
5. **Form one guess, test it, change one thing.** Then check that the symptom went away. If it did not, put the change back.
6. **Write it down.** The next person (often the same one) needs it.

### What the tools actually read

Almost all the tools in this module are **readers**: they show data the kernel already keeps (module 5: `/proc` and `/sys` are files that are views into the kernel). A few are **tracers**: they ask the kernel to watch another program.

| Question | Tool | Where it gets its data |
|---|---|---|
| Is the machine busy? | `uptime`, `top` | `/proc/loadavg`, `/proc/stat` and per-process files (my reading of how top works; I did not look at its source) |
| What do the CPU, memory and disk do over time? | `vmstat`, `iostat`, `free` | `/proc` and `/sys` files |
| Which process, in which state? | `ps`, `top` | `/proc/PID/...` |
| What does this one program ask the kernel for? | `strace` | the kernel's trace facility `ptrace`: the kernel stops the program at each system call and tells `strace` |
| Which function uses the CPU? | `perf` | the kernel's performance events: it samples what the CPUs run, many times a second |
| What does the network look like? | `ss` | the kernel's sockets, asked over netlink (module 7; my reading: I did not check) |
| Why did a service or the kernel say no? | `journalctl`, `dmesg` | the journal (module 11) and the kernel's message buffer |
| Who holds this file? | `lsof`, `/proc/PID/fd` | `/proc` |

(The `ptrace` and `perf` mechanisms are general knowledge about how they work; I did not read their source. What I did verify is what each tool **prints**, in the labs.)

---

## 3. The numbers that must be read correctly

### Load average

`uptime` and `top` print three **load averages**: for the last 1, 5 and 15 minutes. `uptime(1)` says they count processes "either in a runnable or uninterruptible state". **Runnable** = ready to run, waiting for a CPU (state `R`). **Uninterruptible** = waiting in the kernel for something, usually a disk, and it cannot be interrupted (state `D`, below). So:

- The load average is **not** the CPU percentage. A machine can have a high load and an idle CPU (Lab 3: the load rises while all the time is "wait").
- It is **not divided by the number of CPUs**: the `uptime(1)` page says so. A load of 4 is a lot on 1 CPU and nothing on 16. (This VM has 1 CPU: `nproc` in Lab 1.)

### Process states (from `ps(1)`)

| Code | Meaning |
|---|---|
| `R` | running, or ready to run (on the run queue) |
| `S` | interruptible sleep: waiting for an event (most processes, most of the time) |
| `D` | **uninterruptible sleep**, usually I/O: it cannot be killed until the wait ends |
| `T` | stopped by a job-control signal (or `t`: stopped by a debugger while tracing) |
| `Z` | zombie: finished, but its parent has not collected the exit status (module 3) |
| `I` | an idle kernel thread |

The `ps` column **`WCHAN`** is "the name of the kernel function in which the process is sleeping" (`ps(1)`): a free clue to *what* it waits for (Labs 3 and 4).

### CPU time: `us`, `sy`, `id`, `wa`, `st`

`top(1)` and `vmstat(8)` split CPU time like this:

| Field | Meaning |
|---|---|
| `us` | running **user** code (programs) |
| `sy` | running **kernel** code (system calls, interrupts) |
| `id` | idle |
| `wa` | idle **and waiting for I/O** to complete |
| `st` | **stolen**: the hypervisor ran something else instead of this virtual machine |

A busy program shows `us` high. A program that makes millions of system calls shows `sy` high (the exercise). A program stuck on a disk shows `wa` high and little else (Lab 3).

### Memory: `free`

`free -m` prints `total`, `used`, `free`, `shared`, `buff/cache` and **`available`**. The number to read is **`available`**: "how much memory is available for starting new applications, without swapping" (`free(1)`). `free` alone is small on a healthy machine because Linux uses spare memory as a cache (module 5); that is good, not a leak.

### `vmstat`

`vmstat 1 5` prints one line per second, five lines. **The first line is the average since boot** (`vmstat(8)`: "averages since the last reboot"), so ignore it. The useful columns: `r` (runnable processes), `b` (processes **blocked** waiting for I/O), `si`/`so` (memory swapped in/out), `bi`/`bo` (blocks read/written, KiB per second), and the CPU split above.

### `ss` and TCP states

`ss -tn` lists TCP connections without name lookup. States that come up: `LISTEN` (a server waiting), `ESTAB` (a working connection), `SYN-SENT` (the client has sent the first packet and waits for an answer), `TIME-WAIT` (a closed connection lingering for a short while), `CLOSE-WAIT` (the other side closed and the program has not yet). (These descriptions are general TCP knowledge; the `ss` page lists the names only.) Module 7 showed the handshake: **if `SYN-SENT` stays for a long time, nothing answers**: a packet was dropped on the way (a firewall or a dead host), which is different from "refused", where a RST comes back at once.

---

## 4. The tools, and what each one costs

- **`top`** shows machine and processes together. `top -b -n 1` prints one snapshot and exits (batch mode: output for files and other programs). It costs almost nothing.
- **`ps`** with `-o` chooses columns: `ps -eo pid,ppid,stat,%cpu,%mem,rss,etime,comm --sort=-%cpu`. `%cpu` is "CPU time used divided by the time the process has been running", a **lifetime average**, so it differs from `top`'s figure for the last few seconds (Lab 2: 99.3 against 99.9).
- **`strace`** "intercepts and records the system calls made by a process". **"A traced process runs more slowly than a non-traced one"** (`strace(1)`); Lab 5 and the exercise show how much. Useful options: `-p PID` (attach to a running one), `-f` (follow child processes), `-e trace=openat` (only these calls), `-c` (a summary table of counts and times), `-T` (time spent in each call), `-o FILE` (write to a file). A failed call is printed with its **errno name** (`ENOENT`, `EACCES`...): the exact reason.
- **`perf`** samples the CPUs. `perf record -F 99 -g -p PID` takes 99 samples per second of the program's code position with call stacks (`-g`), and `perf report --stdio` prints the functions that were found most often. It has much lower cost than `strace`, but it sees *where the CPU time goes*, not what a program waits for.
- **`journalctl`** and **`dmesg`**: the logs. `journalctl -u NAME` for a service, `journalctl -k` or `dmesg` for the kernel (module 11). Always limit by time with `--since` or the output is old history.
- **`lsof`** lists open files; `lsof +L1` lists open files that have been **unlinked** (deleted) ("link count less than 1", `lsof(8)`).
- **`namei -l PATH`** shows the permissions of **every folder** on the way to a file: the fastest way to see why `Permission denied` happens (Lab 5).

### Approaches and trade-offs

- **Top-down (USE) versus symptom-first.** USE checks every resource quickly and finds the busy one. Symptom-first follows the one slow thing. USE is better when it is not known where to start; symptom-first is better when it is.
- **`strace` versus `perf`.** `strace` answers *what does it ask the kernel for?*: exact, but slow, and blind to a program that burns CPU without system calls (Lab 2: `strace` printed nothing). `perf` answers *where does the CPU time go?*: cheap, statistical, blind to waiting. They complement each other.
- **Live tools versus logs.** Live tools show now; logs show what happened while nobody was looking (Labs 6 and 7). A problem that comes and goes needs the logs.
- **Restart now, or diagnose first?** Restarting restores service quickly and loses evidence. In production, many teams save a snapshot (`ps`, `ss`, `journalctl`, `dmesg` into a file) in one minute **then** restart. I did not test any incident process; this is common practice, not something I verified here.
- **The observer effect.** Tools change what they measure: `strace` slows the program, `top` itself shows up as a process using the CPU (Lab 1, where `top` is the only running process), and a lab that fills a disk changes the disk.

---

## 5. Diagrams

### The questions, in order

![Diagram: the troubleshooting method in five steps: snapshot, which resource, which process, what does it do, change one thing.](images/d13_1.png)

### Where each tool looks

![Diagram: where each tool looks: the terminal tools read /proc and /sys, trace through ptrace and perf events, or read logs; all of it ends in the running kernel.](images/d13_2.png)

---

## 6. Hands-on labs

All labs ran on the throwaway VM as the user `ubuntu` (with `sudo` without a password), except Lab 9, which ran in the minibox VM. I started every test program myself, and every lab ends by removing what it made. The test programs are my own, written so that each shows one failure.

### Lab 1: The first minute

*Safe (the `dmesg` line needs `sudo`).*

```bash
uptime; cat /proc/loadavg; echo "CPUs: $(nproc)"
free -m
vmstat 1 3
top -b -n1 | head -12
ps -eo pid,ppid,stat,%cpu,%mem,rss,etime,comm --sort=-%cpu | head -6
ss -s | head -3
sudo dmesg | tail -2 | cut -c1-110
journalctl -p err -b --no-pager -q | tail -3 | cut -c1-120
```

**[RAN]**

```
 19:06:00 up  1:34,  2 users,  load average: 0.00, 0.02, 0.05
0.00 0.02 0.05 1/131 26261
CPUs: 1
               total        used        free      shared  buff/cache   available
Mem:             955         343         368           4         435         611
Swap:              0           0           0
procs -----------memory---------- ---swap-- -----io---- -system-- -------cpu-------
 r  b   swpd   free   buff  cache   si   so    bi    bo   in   cs us sy id wa st gu
 0  0      0 377832  20848 425632    0   43   328   683  109    1  3  1 96  0  0  0
 0  0      0 377832  20848 425652    0    0     0     0   39   42  0  0 100  0  0  0
 0  0      0 377832  20848 425652    0    0     0     0   39   45  0  0 100  0  0  0
top - 19:06:03 up  1:34,  2 users,  load average: 0.00, 0.02, 0.05
Tasks: 107 total,   1 running, 106 sleeping,   0 stopped,   0 zombie
%Cpu(s):  0.0 us,  9.1 sy,  0.0 ni, 90.9 id,  0.0 wa,  0.0 hi,  0.0 si,  0.0 st 
MiB Mem :    955.4 total,    364.6 free,    347.7 used,    436.3 buff/cache     
MiB Swap:      0.0 total,      0.0 free,      0.0 used.    607.7 avail Mem 

    PID USER      PR  NI    VIRT    RES    SHR S  %CPU  %MEM     TIME+ COMMAND
  26265 ubuntu    20   0   12364   5548   3420 R   9.1   0.6   0:00.01 top
      1 root      20   0   22668  11840   7468 S   0.0   1.2   0:13.31 systemd
      2 root      20   0       0      0      0 S   0.0   0.0   0:00.00 kthreadd
      3 root      20   0       0      0      0 S   0.0   0.0   0:00.00 pool_wo+
      4 root       0 -20       0      0      0 I   0.0   0.0   0:00.00 kworker+
    PID    PPID STAT %CPU %MEM   RSS     ELAPSED COMMAND
  26210     983 Ss    0.4  1.0 10428       00:02 sshd
      1       0 Ss    0.2  1.2 11840    01:34:19 systemd
   7952       1 Ssl   0.1  5.0 49584       38:12 fwupd
    789       1 Ss    0.0  0.5  5356    01:34:08 dbus-daemon
    283       1 S<s   0.0  1.3 13596    01:34:17 systemd-journal
Total: 170
TCP:   6 (estab 2, closed 0, orphaned 0, timewait 0)

[ 5181.454359] [UFW BLOCK] IN=veth-h OUT= MAC=d6:ce:68:ea:22:a3:0a:cc:d0:fd:bd:48:08:00 SRC=10.77.0.2 DST=10.7
[ 5182.470329] [UFW BLOCK] IN=veth-h OUT= MAC=d6:ce:68:ea:22:a3:0a:cc:d0:fd:bd:48:08:00 SRC=10.77.0.2 DST=10.7
Dec 24 18:47:22 course-lab kernel: I/O error, dev fd0, sector 0 op 0x0:(READ) flags 0x0 phys_seg 1 prio class 2
Dec 24 18:47:23 course-lab kernel: I/O error, dev fd0, sector 0 op 0x0:(READ) flags 0x0 phys_seg 1 prio class 2
Dec 24 18:47:23 course-lab kernel: I/O error, dev fd0, sector 0 op 0x0:(READ) flags 0x0 phys_seg 1 prio class 2
```

**How to read it.**

- **`uptime`**: the machine is 1 h 34 min up, load averages `0.00, 0.02, 0.05`: nothing is waiting. `/proc/loadavg` has the same three numbers, then `1/131` (one runnable of 131 scheduling entities) and the last PID created. This VM has **1 CPU**, so a load of 1.0 would mean one thing running all the time.
- **`free -m`**: 955 MB total, 343 used, and **611 MB available**; there is no swap (`Swap: 0`). `buff/cache` is 435 MB: a cache, not a leak.
- **`vmstat 1 3`**: the first row is the **average since boot** (`us 3 sy 1 id 96`), the next two are live: `us 0 sy 0 id 100`: idle. `r` and `b` are 0: nobody waits for CPU or disk. There is a column `gu` at the end that I did not look up (it is not in the page text I read).
- **`top -b -n1`**: `Tasks: 107 total, 1 running`, and the one running is `top` itself (observer effect). The `%Cpu(s)` line is `us`, `sy`, `ni`... as in section 3; `st` 0.0 means the hypervisor takes nothing. The `top -b -n1` percentages here move in steps of about 9% (`9.1 sy`, `90.9 id`); I believe that is because the sample is short, but I did not check. Do not over-read a single snapshot.
- **`ps ... --sort=-%cpu`**: the top is `sshd` with 0.4%: my own SSH session. `STAT` `Ss` means "sleeping, session leader"; `Ssl` has a multi-threaded `l`; `S<s` has a high priority `<` (my reading of the suffix letters; I did not check the page text for them).
- **`ss -s`**: 170 sockets in total, TCP 6, 2 established.
- **`dmesg | tail`** shows **`[UFW BLOCK]`** lines: these come from **my own module 12 lab**, where `ufw` logged the packets it dropped, and they were still in the kernel's buffer. A reminder that logs keep history: always look at the timestamps.
- **`journalctl -p err -b`** (priority `err` or worse, since this boot) shows three lines about **`I/O error, dev fd0`**: the VM has a virtual **floppy drive** (`fd0`) that does not work. I did not investigate it; it is not a problem for these labs, and a good example of an error in the log that is **not** the cause of what is being chased. Do not fix what is not related to the symptom.

### Lab 2: A program burns the CPU

*Changes the system: compiles and runs a small program of mine for about 20 seconds, then removes it.*

```bash
mkdir -p /tmp/t13 && cd /tmp/t13
cat > hog.c <<'XEOF'
#include <stdio.h>
#include <stdlib.h>

__attribute__((noinline)) static unsigned long slow_hash(const char *s, int rounds)
{
    unsigned long h = 5381;
    for (int r = 0; r < rounds; r++)
        for (const char *p = s; *p; p++)
            h = h * 33 + (unsigned char)*p;
    return h;
}

__attribute__((noinline)) static unsigned long handle_request(int n)
{
    char buf[64];
    snprintf(buf, sizeof buf, "request-%d", n);
    return slow_hash(buf, 200000);
}

int main(void)
{
    unsigned long sum = 0;
    for (int n = 0; ; n++)
        sum += handle_request(n % 100);
    return (int)sum;
}
XEOF
gcc -O1 -g -fno-omit-frame-pointer -Wall -Wextra -o hog hog.c && echo "compiled clean"
./hog & HP=$!
sleep 3
echo "--- 1. who is using the CPU?"
top -b -n1 | sed -n '1,4p;7,9p'
ps -o pid,stat,%cpu,etime,wchan:12,comm -p $HP
echo "--- 2. does it make system calls?"
sudo timeout 3 strace -p $HP 2>&1 | head -3
echo "--- 3. where in the code? (perf, 5 s, 99 samples per second)"
sudo perf record -q -F 99 -g -p $HP -o /tmp/t13/perf.data -- sleep 5 2>&1 | tail -2
sudo perf report -i /tmp/t13/perf.data --stdio --no-children 2>/dev/null | grep -v '^#' | grep -v '^$' | head -14 | cut -c1-100
kill $HP; wait $HP 2>/dev/null
cd /; sudo rm -rf /tmp/t13
```

**[RAN]**

```
compiled clean
--- 1. who is using the CPU?
top - 19:06:28 up  1:34,  2 users,  load average: 0.27, 0.09, 0.07
Tasks: 108 total,   2 running, 106 sleeping,   0 stopped,   0 zombie
%Cpu(s): 90.9 us,  9.1 sy,  0.0 ni,  0.0 id,  0.0 wa,  0.0 hi,  0.0 si,  0.0 st 
MiB Mem :    955.4 total,    357.9 free,    351.0 used,    439.7 buff/cache     
    PID USER      PR  NI    VIRT    RES    SHR S  %CPU  %MEM     TIME+ COMMAND
  26534 ubuntu    20   0    2548   1412   1320 R  99.9   0.1   0:03.20 hog
      1 root      20   0   22668  11840   7468 S   0.0   1.2   0:13.32 systemd
    PID STAT %CPU     ELAPSED WCHAN        COMMAND
  26534 R    99.3       00:03 -            hog
--- 2. does it make system calls?
strace: Process 26534 attached
strace: Process 26534 detached
--- 3. where in the code? (perf, 5 s, 99 samples per second)
    99.59%  hog      hog                [.] slow_hash
            |
            ---slow_hash
               main
               0x78ce5082a1ca
               __libc_start_main
               _start
     0.20%  hog      libc.so.6          [.] 0x0000000000069d7f
     0.20%  hog      [kernel.kallsyms]  [k] pvclock_clocksource_read_nowd
     0.00%  hog      [kernel.kallsyms]  [k] perf_adjust_freq_unthr_context
     0.00%  hog      [kernel.kallsyms]  [k] native_write_msr
     0.00%  hog      [kernel.kallsyms]  [k] irqentry_exit_to_user_mode
     0.00%  hog      [kernel.kallsyms]  [k] update_cfs_group
```

**How to read it.**

1. **`top`:** `%Cpu(s)` shows `90.9 us`: the CPU time is in **user** code. The first process is `hog` at 99.9%. Load average starts to climb (0.27). **`ps`** agrees: `STAT R`, `%CPU 99.3` (the lifetime average, slightly different from `top`'s), `WCHAN -`: it is never sleeping, so there is no kernel function to name.
2. **`strace -p`** attached for 3 seconds and printed **nothing but "attached" and "detached"**: `hog` makes **no system calls** while it works. That alone is information: the time is spent in the program's own loops, not in the kernel, so `strace` cannot help.
3. **`perf`:** `slow_hash` takes **99.59%** of the samples; the call chain shows `main` above it. The kernel functions at the bottom of the list (`[k]` marks kernel code) have fractions of a percent: they are the cost of perf itself and the clock. I compiled with `-fno-omit-frame-pointer`, which keeps the chain of function calls readable for `perf`; I did not test what the chain looks like without it. **`handle_request` does not appear in the chain** although it exists and I marked it `noinline`; I did not find out why. The `0x78ce5082a1ca` line is a frame that perf could not give a name (`libc` has no symbols here).

**What would come next:** open the function perf pointed at (`slow_hash`) and ask why it runs so much: here, it repeats a loop 200 000 times for every request, by design.

*(A mistake of mine, first run: I started `hog` under `timeout 90`, so `$!` was the PID of `timeout`, not of `hog`. `top` and `ps` showed `timeout` asleep in `sigsuspend` and `strace` attached to the wrong process and showed `rt_sigsuspend`. The block above starts `./hog` directly. Lesson: **check that the PID being attached to is the program meant**, with `ps -p PID`.)*

### Lab 3: The CPU is idle, and the machine is slow

*Changes the system: writes 64 MB to the disk with synchronous writes, then removes the file.*

```bash
vmstat 1 9 > /tmp/vm13.txt &
dd if=/dev/zero of=/tmp/io.bin bs=64k count=1000 oflag=direct,dsync status=none & DP=$!
sleep 3
echo "--- the CPU looks idle, but..."
top -b -n1 | sed -n 1,3p
echo "--- processes in D state"
ps -eo pid,stat,wchan:28,comm | awk '$2 ~ /^D/ || NR==1'
cat /proc/loadavg
iostat -dx 1 2 sda | grep -E "^sda" | tail -1 | awk '{print $1, "w/s="$8, "wkB/s="$9, "w_await="$12, "util="$NF}'
wait $DP; wait
echo "--- vmstat during the run (b = blocked, bo = KiB written/s, wa = % waiting for I/O)"
cat /tmp/vm13.txt | cut -c1-90
rm -f /tmp/io.bin /tmp/vm13.txt
```

**[RAN]**

```
--- the CPU looks idle, but...
top - 19:14:33 up  1:42,  2 users,  load average: 0.36, 0.60, 0.39
Tasks: 108 total,   1 running, 107 sleeping,   0 stopped,   0 zombie
%Cpu(s):  0.0 us,  0.0 sy,  0.0 ni,  0.0 id,100.0 wa,  0.0 hi,  0.0 si,  0.0 st 
--- processes in D state
    PID STAT WCHAN                        COMMAND
    209 D    -                            jbd2/sda1-8
  28359 D    jbd2_log_wait_commit         dd
0.36 0.60 0.39 1/132 28365
sda w/s=282.00 wkB/s=8272.00 w_await=3.51 util=98.90
--- vmstat during the run (b = blocked, bo = KiB written/s, wa = % waiting for I/O)
procs -----------memory---------- ---swap-- -----io---- -system-- -------cpu-------
 r  b   swpd   free   buff  cache   si   so    bi    bo   in   cs us sy id wa st gu
 0  1      0 306668  74396 442120    0   39   301  1442  138    3  3  1 92  4  0  0
 0  1      0 306668  74440 442132    0    0     0  7572  736 1262  0  2  0 98  0  0
 0  1      0 306668  74476 442132    0    0     0  8984  787 1380  1  2  0 97  0  0
 2  1      0 306668  74476 442132    0    0     0  8452  787 1393  0  4  0 96  0  0
 0  1      0 302636  74476 442132    0    0     0  8192  806 1450  1  4  0 95  0  0
 0  1      0 302636  74476 442132    0    0     0  8360  793 1404  0  2  0 98  0  0
 0  1      0 302636  74508 442132    0    0     0  8544  809 1398  0  4  0 96  0  0
 0  1      0 302636  74540 442132    0    0     0  8624  810 1424  0  3  0 97  0  0
 0  1      0 302636  74584 442132    0    0     0  8356  782 1356  0  2  0 98  0  0
```

**How to read it.**

- **`top`:** `0.0 us, 0.0 sy ... 100.0 wa`. The CPU is not busy; it is **waiting for I/O**. This is the case where "the CPU is fine" and the machine is still slow.
- **`ps` with `STAT D`:** `dd` is in `D` (uninterruptible), and its `WCHAN` is **`jbd2_log_wait_commit`**: it waits for the file system's journal to commit. (`jbd2` is the journaling layer of ext4, which module 5 introduced; the meaning of the name is general knowledge, not something I read here.) The second `D` process is the journal's own kernel thread `jbd2/sda1-8`.
- **`/proc/loadavg`:** the 1-minute load is `0.36` only 3 seconds into the run and rising: **`D` processes count in the load** (`uptime(1)`) although the CPU shows nothing. (An earlier run of the same lab, a few minutes before, printed `load average: 1.79, 1.02, 0.45` at the same point: the figure depends on how long the load has lasted.)
- **`iostat -dx`** for `sda`: about 282 writes per second, 8272 kB/s, each write takes 3.5 ms on average (`w_await`), and **`%util` 98.9**: the **disk is the saturated resource**: it is busy nearly all the time. The `awk` picks columns by position; the first version of this lab printed the header row and its labels matched my picks (`w/s`, `wkB/s`, `w_await`, `%util`).
- **`vmstat`:** `b` is 1 (a process blocked on I/O), `bo` about 7500 to 9000 KiB/s, `wa` **95 to 98** (the first row is the average since boot: ignore it), and `us`/`sy` near zero. That is the signature: **`wa` high, `b` above 0, `bo` at the disk's limit**.

**Why this is slow on purpose:** `oflag=direct,dsync` makes `dd` wait until each 64 KiB write is on the disk. (My first version wrote 1.5 GB with `oflag=direct` and no `dsync`; the virtual disk took 2 seconds, 723 MB/s, and nothing was visible: the lab finished before I could look. Measuring first showed that the synchronous write is what makes the symptom last: 7.1 MB/s.) A real case: a database that calls `fsync` after every row.

### Lab 4: A connection that never finishes

*Changes the system, but only inside a network namespace (module 8): a namespace `fw13` with a firewall that drops packets, and a client that connects to it. Removed at the end.*

```bash
sudo ip netns add fw13
sudo ip link add v13h type veth peer name v13c
sudo ip link set v13c netns fw13
sudo ip addr add 10.78.0.1/24 dev v13h; sudo ip link set v13h up
sudo ip netns exec fw13 ip addr add 10.78.0.2/24 dev v13c
sudo ip netns exec fw13 ip link set v13c up; sudo ip netns exec fw13 ip link set lo up
sudo ip netns exec fw13 nft -f - <<'XEOF'
table inet filter {
  chain input {
    type filter hook input priority 0; policy drop;
    iifname "lo" accept
    ct state established,related accept
    counter
  }
}
XEOF
echo "--- the symptom: a client that never returns"
S=$(date +%s)
nc 10.78.0.2 5000 & CP=$!
sleep 4
ps -o pid,stat,wchan:20,etime,args -p $CP
echo "--- what is it doing? (strace, 3 s)"
sudo timeout 3 strace -p $CP 2>&1 | head -3 | cut -c1-120
echo "--- what does the network say, and the other side's counter, as time passes"
for i in 1 2 3; do
  echo "t=$(( $(date +%s) - S ))s  $(ss -tno state syn-sent | tail -1 | awk '{print $4, $5, $6}')  | $(sudo ip netns exec fw13 nft list ruleset | grep -o 'counter packets [0-9]* bytes [0-9]*')"
  sleep 3
done
echo "retries before giving up: $(cat /proc/sys/net/ipv4/tcp_syn_retries)"
kill $CP
echo "--- remove the firewall and try again"
sudo ip netns exec fw13 nft flush ruleset
nc -zv -w 3 10.78.0.2 5000 2>&1 | tail -1
sudo ip netns del fw13
echo "left: namespaces=$(ip netns list | wc -l) veth=$(ip link | grep -c v13)"
```

**[RAN]**

```
--- the symptom: a client that never returns
    PID STAT WCHAN                    ELAPSED COMMAND
  28452 S    do_select                  00:04 nc 10.78.0.2 5000
--- what is it doing? (strace, 3 s)
strace: Process 28452 attached
pselect6(4, NULL, [3], NULL, NULL, NULLstrace: Process 28452 detached
 <detached ...>
--- what does the network say, and the other side's counter, as time passes
t=7s  10.78.0.2:5000 timer:(on,059ms,5)   | counter packets 6 bytes 360
t=10s  10.78.0.2:5000 timer:(on,1.066ms,6)   | counter packets 7 bytes 420
t=13s  10.78.0.2:5000 timer:(on,6.079ms,7)   | counter packets 8 bytes 480
retries before giving up: 6
--- remove the firewall and try again
nc: connect to 10.78.0.2 port 5000 (tcp) failed: Connection refused
left: namespaces=0 veth=0
```

**How to read it.**

- **The symptom:** `nc` has been running 4 seconds without an answer. `STAT S`, `WCHAN do_select`: it sleeps in the kernel waiting for something to happen on a socket.
- **`strace`:** one call, `pselect6(4, NULL, [3], NULL, NULL, ...)`: it waits until file descriptor 3 can be written to. For a connection that has been started and not yet finished, this is how the wait looks (my reading, from how non-blocking connects work in general; I did not read `nc`'s source). The call **does not return** during the 3 seconds. A program that waits has nothing for `strace` to show except the wait itself.
- **`ss -tno state syn-sent`:** one connection in `SYN-SENT`, with a **timer**: `timer:(on,059ms,5)` is "the retransmit timer, 59 ms until the next try, 5 retransmissions so far". The client keeps resending its first packet.
- **The other side's counter:** the firewall's last rule is a bare `counter`, and it grows: 6 packets at 7 s, 7 at 10 s, 8 at 13 s. **Each is a retransmitted SYN, dropped by the policy**: the other side is not answering because its firewall drops the packets, silently, which is exactly module 7's "timeout, not refused".
- **How the retries are spaced:** `/proc/sys/net/ipv4/tcp_syn_retries` says **6**. I had expected the gaps to double (1, 2, 4, 8 seconds, from the `tcp(7)` default I read about); the counter shows **5 retries within 7 seconds** and then one more about every 3 seconds. **I do not know why the first seconds are faster than I expected**; I did not capture the packets, and I did not wait for the client to give up. (This also means my remark in module 12, "one retransmission after about a second", was a guess that I could not confirm.)
- **The fix test:** I flushed the firewall rules and tried again: `Connection refused`, **instantly**, because nothing listens on port 5000 in the namespace. The failure changed from a **timeout** (a packet was dropped) to a **refusal** (the packet arrived, nobody listens). Same destination, two different problems, two different fixes.

### Lab 5: `strace` as a magnifying glass

*Changes the system: creates a few files in `/tmp` and removes them.*

```bash
mkdir -p /tmp/t13/a/b; echo secret > /tmp/t13/a/b/file; sudo chown root:root /tmp/t13/a/b; sudo chmod 700 /tmp/t13/a/b
cd /tmp/t13
echo "--- 1. Permission denied: which call, which path?"
cat /tmp/t13/a/b/file
strace -e trace=openat cat /tmp/t13/a/b/file 2>&1 | grep -E "t13"
namei -l /tmp/t13/a/b/file
echo "--- 2. No such file: where does a program look?"
strace -f -e trace=openat bash -c 'cat /etc/nonexistent.conf' 2>&1 | grep -E "nonexistent"
echo "--- 3. a summary of a whole run (-c)"
strace -c ls /usr/bin 2>&1 >/dev/null | head -7
echo "--- 4. time spent inside each call (-T)"
strace -T -e trace=clock_nanosleep,nanosleep sleep 1 2>&1 | grep -E "nanosleep"
echo "--- 5. follow children, log to a file (-f -o)"
strace -f -o /tmp/t13/trace.txt -e trace=execve bash -c 'ls / >/dev/null; id >/dev/null'
grep -c execve /tmp/t13/trace.txt | xargs echo "execve lines:"
grep -o 'execve("[^"]*"' /tmp/t13/trace.txt | tr '\n' ' '; echo
cd /; sudo rm -rf /tmp/t13
```

**[RAN]**

```
--- 1. Permission denied: which call, which path?
cat: /tmp/t13/a/b/file: Permission denied
openat(AT_FDCWD, "/tmp/t13/a/b/file", O_RDONLY) = -1 EACCES (Permission denied)
cat: /tmp/t13/a/b/file: Permission denied
f: /tmp/t13/a/b/file
drwxr-xr-x root   root   /
drwxrwxrwt root   root   tmp
drwxrwxr-x ubuntu ubuntu t13
drwxrwxr-x ubuntu ubuntu a
drwx------ root   root   b
                          file - Permission denied
--- 2. No such file: where does a program look?
openat(AT_FDCWD, "/etc/nonexistent.conf", O_RDONLY) = -1 ENOENT (No such file or directory)
cat: /etc/nonexistent.conf: No such file or directory
--- 3. a summary of a whole run (-c)
% time     seconds  usecs/call     calls    errors syscall
------ ----------- ----------- --------- --------- ----------------
 43.24    0.000272          90         3           getdents64
 15.42    0.000097           2        34        12 openat
  8.43    0.000053           1        32           mmap
  6.68    0.000042           1        24           close
  5.41    0.000034           4         7           read
--- 4. time spent inside each call (-T)
clock_nanosleep(CLOCK_REALTIME, 0, {tv_sec=1, tv_nsec=0}, 0x7fff3aaf6ee0) = 0 <1.000266>
--- 5. follow children, log to a file (-f -o)
execve lines: 3
execve("/usr/bin/bash" execve("/usr/bin/ls" execve("/usr/bin/id" 
```

**How to read it.**

1. **`Permission denied`** is a message; the **system call** is the evidence: `openat(... "/tmp/t13/a/b/file", O_RDONLY) = -1 EACCES`. (The message `cat: ...: Permission denied` appears twice because the first is the plain run, the second is the traced run.) `namei -l` then shows **which folder** blocks: `b` is `drwx------ root root`, and `file - Permission denied` is the last line. The file's own permission is not the problem: a folder on the path is (module 5).
2. **`No such file`** (`ENOENT`): the call shows the **exact path** the program tried. A program that "cannot find its config" shows where it looked. With `-f`, `strace` follows the child processes too (here, the `cat` that `bash -c` started).
3. **`strace -c`** prints a **table**: calls, errors, time per call. `ls /usr/bin` made 34 `openat` calls with **12 errors**, 32 `mmap`, 24 `close`. I cut the table with `head -7`, so only the top rows are shown.
4. **`-T`** shows how long a call took: `clock_nanosleep(...) = 0 <1.000266>`, one second in the call, as `sleep 1` should.
5. **`-f -o FILE -e trace=execve`** logs only the program launches: `bash`, then `ls`, then `id`. **A short way to see "what did this script run?"**: the answer to "what is this installer doing to my machine?".

### Lab 6: A service that will not start

*Changes the system: two test services under `/etc/systemd/system`, removed at the end.*

```bash
sudo tee /etc/systemd/system/bad-path.service >/dev/null <<'XEOF'
[Service]
ExecStart=/usr/local/bin/does-not-exist
XEOF
sudo tee /etc/systemd/system/port-clash.service >/dev/null <<'XEOF'
[Service]
ExecStart=/usr/bin/python3 -m http.server 8000 --bind 127.0.0.1 --directory /tmp
XEOF
python3 -m http.server 8000 --bind 127.0.0.1 --directory /tmp >/dev/null 2>&1 & HP=$!
sleep 1
T=$(date '+%F %T')
sudo systemctl daemon-reload
sudo systemctl start bad-path 2>&1 | cut -c1-110; sudo systemctl start port-clash 2>&1 | cut -c1-110
sleep 2
echo "--- unit 1"
systemctl status bad-path --no-pager -n 3 | sed -n '1,3p;6,9p' | cut -c1-120
systemctl show bad-path -p Result -p ExecMainStatus | tr '\n' ' '; echo
echo "--- unit 2"
systemctl show port-clash -p Result -p ExecMainStatus | tr '\n' ' '; echo
journalctl -u port-clash --since "$T" --no-pager -o cat | grep -E 'OSError|exited|Failed' | cut -c1-120
echo "--- who has the port?"
ss -ltnp | grep ':8000 ' | awk '{print $4, $6}' | cut -c1-80
echo "(that PID is my own server: $HP)"
kill $HP; sleep 1
sudo systemctl start port-clash; sleep 1; echo "after freeing the port: $(systemctl is-active port-clash)"
sudo systemctl stop port-clash
sudo systemctl reset-failed bad-path port-clash 2>/dev/null; sudo rm -f /etc/systemd/system/bad-path.service /etc/systemd/system/port-clash.service; sudo systemctl daemon-reload
```

**[RAN]**

```
--- unit 1
× bad-path.service
     Loaded: loaded (/etc/systemd/system/bad-path.service; static)
     Active: failed (Result: exit-code) since Thu 2026-12-24 19:15:59 CET; 2s ago
   Main PID: 28874 (code=exited, status=203/EXEC)
        CPU: 1ms

Dec 24 19:15:59 course-lab systemd[1]: Started bad-path.service.
Result=exit-code ExecMainStatus=203 
--- unit 2
Result=exit-code ExecMainStatus=1 
OSError: [Errno 98] Address already in use
port-clash.service: Main process exited, code=exited, status=1/FAILURE
port-clash.service: Failed with result 'exit-code'.
--- who has the port?
127.0.0.1:8000 users:(("python3",pid=28822,fd=3))
(that PID is my own server: 28822)
after freeing the port: active
```

**How to read it.**

- **Unit 1, `bad-path`:** `Active: failed (Result: exit-code)`, `status=203/EXEC`. The command path does not exist, so `systemd` could not even start it, and uses its own number 203 for "execution failed" (I observed the code; I did not look up the table of such codes). `CPU: 1ms`: it died at once. The `Loaded:` line says `static`: the unit has no `[Install]` section, so it cannot be enabled (module 11). **A status of 203 means look at the path and the file mode, not at the program's own logic**, because the program never ran.
- **Unit 2, `port-clash`:** `ExecMainStatus=1`. This time the program **did** run, and **the journal has the reason**: `OSError: [Errno 98] Address already in use`. Another process has the port. `ss -ltnp | grep :8000` names it (here my own test server, started on purpose). After I killed that server, the service started (`active`).
- **The method:** `systemctl status` for the state and the exit code; `journalctl -u NAME --since "$T"` for **what the program said**; `ss -ltnp` for **who holds a port**. Notice the pattern from Lab 4: the symptom ("it did not start") has two causes (a missing file, a busy port) that look alike in the first line and are different in the log.

### Lab 7: Killed by the out-of-memory killer

*Changes the system: a test service with a 40 MB memory limit, which the kernel will kill. Removed at the end.*

```bash
mkdir -p /tmp/t13 && cd /tmp/t13
cat > leak.c <<'XEOF'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    size_t total = 0;
    for (;;) {
        char *p = malloc(4 << 20);
        if (!p) {
            perror("malloc");
            return 1;
        }
        memset(p, 1, 4 << 20);        /* touch every page, so it really uses memory */
        total += 4;
        printf("allocated %zu MB\n", total);
        fflush(stdout);
        sleep(1);
    }
}
XEOF
gcc -O1 -g -Wall -Wextra -o leak leak.c && echo "compiled clean"
T=$(date '+%F %T')
sudo systemd-run --quiet --unit=leak --property=MemoryMax=40M --property=MemorySwapMax=0 /tmp/t13/leak
for i in 1 2 3 4; do sleep 2; P=$(systemctl show leak -p MainPID --value); [ "$P" != 0 ] && echo "t=$((i*2))s rss=$(ps -o rss= -p $P) KB  cgroup memory.current=$(( $(cat /sys/fs/cgroup/system.slice/leak.service/memory.current 2>/dev/null || echo 0) / 1048576 )) MB"; done
sleep 8
echo "--- afterwards"
echo "state: $(systemctl is-active leak) result=$(systemctl show leak -p Result --value)"
journalctl -u leak --since "$T" --no-pager -o cat | tail -4 | cut -c1-130
sudo journalctl -k --since "$T" --no-pager -q | grep -E "oom|Killed" | cut -c1-170 | head -4
sudo systemctl reset-failed leak; cd /; rm -rf /tmp/t13
```

**[RAN]**

```
compiled clean
t=2s rss=13976 KB  cgroup memory.current=12 MB
t=4s rss=22176 KB  cgroup memory.current=20 MB
t=6s rss=30376 KB  cgroup memory.current=28 MB
t=8s rss=38576 KB  cgroup memory.current=36 MB
--- afterwards
state: failed result=oom-kill
allocated 36 MB
leak.service: A process of this unit has been killed by the OOM killer.
leak.service: Main process exited, code=killed, status=9/KILL
leak.service: Failed with result 'oom-kill'.
Dec 24 19:11:28 course-lab kernel: leak invoked oom-killer: gfp_mask=0xcc0(GFP_KERNEL), order=0, oom_score_adj=0
Dec 24 19:11:28 course-lab kernel:  oom_kill_process+0x118/0x280
Dec 24 19:11:28 course-lab kernel: [  pid  ]   uid  tgid total_vm      rss rss_anon rss_file rss_shmem pgtables_bytes swapents oom_score_adj name
Dec 24 19:11:28 course-lab kernel: oom-kill:constraint=CONSTRAINT_MEMCG,nodemask=(null),cpuset=/,mems_allowed=0,oom_memcg=/system.slice/leak.service,task_memcg=/system.sl
```

**How to read it.**

- **Growth:** the program takes 4 MB every second, and both the process's `rss` (the memory it really holds in RAM, module 4) and the **cgroup's `memory.current`** grow: 12, 20, 28, 36 MB. The limit is 40 MB (`MemoryMax=40M`, module 11).
- **The end:** `state: failed result=oom-kill`. `journalctl -u leak` shows three lines: "A process of this unit has been killed by the OOM killer", `status=9/KILL` (signal 9, `SIGKILL`, cannot be caught: `signal(7)`), and `Failed with result 'oom-kill'`. The program's last output was `allocated 36 MB`.
- **The kernel log says more:** `leak invoked oom-killer`, a table of processes, and the key line **`constraint=CONSTRAINT_MEMCG`** with `oom_memcg=/system.slice/leak.service`. **`MEMCG` means the limit was the cgroup's** (module 8), **not the whole machine's memory**. On a machine that is really out of memory, the constraint says something else (I did not run that case; it could freeze this 1 GB VM). The service name in the message shows which cgroup hit its limit: the first question to ask in a container platform when a pod "disappears".
- **Why this is a typical trap:** the application log of a killed program is **empty**. A `SIGKILL` gives it no time to write anything. The evidence is **outside** the program: in the journal and in the kernel log. Always check `dmesg`/`journalctl -k` when a process vanishes without an error.

### Lab 8: "The disk is full, but I deleted the files"

*Changes the system: a 20 MB RAM-backed file system (`tmpfs`, module 5) mounted on `/mnt/t13`, unmounted at the end.*

```bash
sudo mkdir -p /mnt/t13; sudo mount -t tmpfs -o size=20M tmpfs /mnt/t13
sudo chown ubuntu /mnt/t13
dd if=/dev/zero of=/mnt/t13/app.log bs=1M count=15 status=none
python3 -c 'import time; f=open("/mnt/t13/app.log","a"); time.sleep(600)' & PP=$!
sleep 1
rm /mnt/t13/app.log
echo "the log was deleted, but..."
df -h /mnt/t13 | tail -1
du -sh /mnt/t13 2>/dev/null | cut -f1 | xargs echo "du says:"
echo "--- find the holder"
ls -l /proc/$PP/fd | grep deleted | awk '{print $9,$10,$11,$12}'
sudo lsof +L1 2>/dev/null | grep t13 | awk '{print $1,$2,$4,$7,$8,$10,$11}'
echo "--- free the space without killing it: truncate through /proc"
: > /proc/$PP/fd/3
df -h /mnt/t13 | tail -1
kill $PP; sleep 1
sudo umount /mnt/t13; sudo rmdir /mnt/t13
echo "left: $(findmnt -n /mnt/t13 | wc -l) mounts"
```

**[RAN]**

```
the log was deleted, but...
tmpfs            20M   15M  5.0M  75% /mnt/t13
du says: 0
--- find the holder
3 -> /mnt/t13/app.log (deleted)
python3 27795 3w 15728640 0 /mnt/t13/app.log (deleted)
--- free the space without killing it: truncate through /proc
tmpfs            20M     0   20M   0% /mnt/t13
left: 0 mounts
```

**How to read it.**

- **The paradox:** after `rm`, `df` still says **15M used (75%)** but `du` says the folder holds **0**. `df` asks the **file system** how many blocks are in use; `du` walks the **directory tree** and adds up what it finds (module 5, module 11). A deleted file that a program still has open has no name any more (so `du` cannot see it) but the kernel cannot free its data until the last user closes it (module 5: a file is data plus a link count; `lsof +L1` finds link count below 1).
- **Who holds it:** `/proc/PID/fd` lists the process's open files, and file descriptor 3 is `/mnt/t13/app.log (deleted)`. `lsof +L1` prints the same with the owner (`python3`, PID, mode `3w` = descriptor 3 open for writing) and the size, `15728640` bytes = 15 MB.
- **Freeing the space without killing the program:** `: > /proc/PID/fd/3` truncates the file **through the open descriptor**; `df` then shows `0` used. The program still runs and keeps writing to the (now empty) file. Restarting the program would also free the space; this is the right trick when the program must not be interrupted. **Do this only when it is certain that the data is not needed.**
- **Real cause in practice:** a log file that was deleted by hand (or rotated badly) while the service kept it open. The fix for the future is `logrotate` with the right signal or the `copytruncate` option, or have the program reopen its log (module 11; I did not test those options here).

### Lab 9: Break minibox on purpose, then find the cause

*Needs sudo. Ran in the **minibox VM**, on **temporary copies** of the source built into `/tmp/mut13`; the repository, its binary and its rootfs are never touched, and the lab checks that at the end. The copies are removed.*

```bash
M=$HOME/minibox
W=/tmp/mut13; rm -rf $W; mkdir -p $W
cp $M/src/minibox.c $W/orig.c
count() { find /sys/fs/cgroup/minibox -mindepth 1 -maxdepth 1 -type d 2>/dev/null | wc -l; }
echo "--- baseline: the real binary; 'sleep 1' should take about one second"
( time sudo $M/build/minibox run $M/rootfs /bin/sh -c 'sleep 1' >/dev/null 2>&1 ) 2>&1 | grep real
echo "--- mutant A: a typo in a cgroup file name (memory.max -> memory.mxx)"
sed 's/"memory.max"/"memory.mxx"/' $W/orig.c > $W/a.c
diff $W/orig.c $W/a.c | grep '^[<>]' | cut -c1-90
gcc -Wall -Wextra -Werror -O2 -g -o $W/mutA $W/a.c -lseccomp && echo "mutant A compiled"
sudo $W/mutA run --mem 64M $M/rootfs /bin/true 2>&1 | head -2 | cut -c1-120
echo "minibox exit code: ${PIPESTATUS[0]}"
echo "--- where exactly? strace the failing call"
sudo strace -f -e trace=openat -o $W/trace.txt $W/mutA run --mem 64M $M/rootfs /bin/true >/dev/null 2>&1
grep "memory.mxx" $W/trace.txt | head -1 | cut -c1-140
echo "cgroup folders left behind: $(count)"
echo "--- mutant B: the seccomp allowlist loses nanosleep and clock_nanosleep"
sed 's/"nanosleep", "clock_nanosleep", //' $W/orig.c > $W/b.c
diff $W/orig.c $W/b.c | grep '^[<>]' | cut -c1-110
gcc -Wall -Wextra -Werror -O2 -g -o $W/mutB $W/b.c -lseccomp && echo "mutant B compiled"
( time sudo $W/mutB run $M/rootfs /bin/sh -c 'sleep 1; echo "sleep exit code: $?"' 2>&1 | grep -v '^\[' ) 2>&1 | grep -E "exit code|real"
echo "--- strace on the host, following the container (-f)"
sudo strace -f -o $W/traceB.txt $W/mutB run $M/rootfs /bin/sh -c 'sleep 1' >/dev/null 2>&1
grep -E "nanosleep" $W/traceB.txt | head -1 | cut -c1-120
echo "--- is anything in the kernel log?"
sudo journalctl -k --since "-60s" --no-pager -q | grep -ciE "seccomp|SIGSYS" | xargs echo "matching kernel log lines:"
echo "--- cleanup"
sudo rm -rf $W
echo "cgroup folders left: $(count); git changes: $(cd $M && git status --porcelain | wc -l); rootfs/tmp entries: $(ls $M/rootfs/tmp | wc -l)"
```

**[RAN]**

```
--- baseline: the real binary; 'sleep 1' should take about one second
real	0m1.031s
--- mutant A: a typo in a cgroup file name (memory.max -> memory.mxx)
<         if (cg_write(cg, "memory.max", lim->mem, 1) == -1)
>         if (cg_write(cg, "memory.mxx", lim->mem, 1) == -1)
mutant A compiled
cgroup: cannot write '64M' to /sys/fs/cgroup/minibox/42708/memory.mxx: No such file or directory
[parent] child's pid on the host: 42708
minibox exit code: 1
--- where exactly? strace the failing call
42713 openat(AT_FDCWD, "/sys/fs/cgroup/minibox/42714/memory.mxx", O_WRONLY) = -1 ENOENT (No such file or directory)
cgroup folders left behind: 0
--- mutant B: the seccomp allowlist loses nanosleep and clock_nanosleep
<     "nanosleep", "clock_nanosleep", "clock_gettime", "clock_getres", "gettimeofday",
>     "clock_gettime", "clock_getres", "gettimeofday",
mutant B compiled
sleep exit code: 0
real	0m0.027s
--- strace on the host, following the container (-f)
42742 nanosleep({tv_sec=1, tv_nsec=0}, 0x7ffc89288058) = -1 EPERM (Operation not permitted)
--- is anything in the kernel log?
matching kernel log lines: 0
--- cleanup
cgroup folders left: 0; git changes: 0; rootfs/tmp entries: 0
```

**How to read it.**

- **Baseline:** the real minibox runs `sleep 1` in 1.03 seconds. That number is what "normal" looks like.
- **Mutant A, a typo in a cgroup file name.** I changed one string, `memory.max` to `memory.mxx`, and compiled it (`-Werror` still passes: the compiler cannot know what the file is called). minibox **prints the cause itself**: `cgroup: cannot write '64M' to /sys/fs/cgroup/minibox/42708/memory.mxx: No such file or directory`, and exits with code 1. This message comes from `cg_write` in the source: the author made the error say **what** it tried to write, **where**, and **why it failed** (`strerror`). `strace` confirms it from outside: `openat(... "memory.mxx", O_WRONLY) = -1 ENOENT`. Same fact, from two directions. **The message is the best tool when the program has a good one.** Afterwards: 0 cgroup folders were left behind.
- **Mutant B, a missing entry in the seccomp allowlist.** I removed `nanosleep` and `clock_nanosleep` from `allowed_syscalls` (module 9). It compiles. And now: **`sleep 1` returns in 0.027 seconds with exit code 0, and prints nothing.** No error, no kill, no log line: `matching kernel log lines: 0`. The program *thinks* it succeeded; but the sleep did not happen. This is the most dangerous kind of fault: a **silent** one.
- **How `strace` found it:** `nanosleep({tv_sec=1, tv_nsec=0}, ...) = -1 EPERM (Operation not permitted)`, the very next lines are `exit_group(0)`: the program asked to sleep, was refused with `EPERM`, and went on as if nothing happened (the busybox `sleep` in the Alpine rootfs does not report the error, as the exit code shows). minibox's filter **answers `EPERM`** for a call that is not allowed (module 9) instead of killing the program, which is why nothing shows in the kernel log. **When a program "works but does the wrong thing", `strace -f` from the host is the first tool**: it sees through the container's isolation (module 8).
- **What this teaches:** a security rule (seccomp) can cause a *functional* bug that looks like anything but security. Before blaming the application, ask: which system call fails, and who says no? `strace` answers the first; the **errno** (`EPERM`, `EACCES`, `ENOENT`) shows which layer: `ENOENT` = a path does not exist, `EACCES` = permissions, `EPERM` = a rule or a missing capability (module 9).

---

## 7. Practical exercise

**The complaint:** "Copying an 8 MB file with our tool `slowcopy` takes several seconds. The server's CPU is at 100%, but the app team says that the code only copies bytes."

**Do this** (in the VM): save the program below as `slowcopy.c` and build it (the code is shown only so that it can be built: **pretend it is a binary someone handed over**). Run it on an 8 MB file, and find the cause with `top` or `ps`, then `strace -c`, **without reading the code**. Then fix it (with a command-line change only) and show the difference.

```c
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s IN OUT BUFSIZE\n", argv[0]);
        return 2;
    }
    size_t bufsize = (size_t)atol(argv[3]);
    char *buf = malloc(bufsize);
    int in = open(argv[1], O_RDONLY);
    int out = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (!buf || in < 0 || out < 0) {
        perror("open");
        return 1;
    }
    ssize_t n;
    while ((n = read(in, buf, bufsize)) > 0)
        if (write(out, buf, (size_t)n) != n) {
            perror("write");
            return 1;
        }
    return 0;
}
```

**Predict first:** (a) in `top`, will the CPU time be mostly `us` or `sy`? (b) what will `strace -c` count most? (c) what changes, and by how much will the time drop?

<details>
<summary>Solution (try first)</summary>

```bash
mkdir -p /tmp/ex13 && cd /tmp/ex13
cat > slowcopy.c <<'XEOF'
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 4) {
        fprintf(stderr, "usage: %s IN OUT BUFSIZE\n", argv[0]);
        return 2;
    }
    size_t bufsize = (size_t)atol(argv[3]);
    char *buf = malloc(bufsize);
    int in = open(argv[1], O_RDONLY);
    int out = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (!buf || in < 0 || out < 0) {
        perror("open");
        return 1;
    }
    ssize_t n;
    while ((n = read(in, buf, bufsize)) > 0)
        if (write(out, buf, (size_t)n) != n) {
            perror("write");
            return 1;
        }
    return 0;
}
XEOF
gcc -O2 -Wall -Wextra -o slowcopy slowcopy.c && echo "compiled clean"
head -c 8000000 /dev/urandom > in.bin
echo "--- the complaint: 'copying 8 MB takes seconds' (buffer size 1)"
( time ./slowcopy in.bin out.bin 1 ) 2>&1 | grep -E "real|user|sys"
echo "--- 1. top while it runs: user or system time?"
./slowcopy in.bin out.bin 1 & CP=$!
sleep 1
top -b -n1 -p $CP | sed -n '3p;7,8p'
ps -o pid,stat,%cpu,wchan:10,comm -p $CP
wait $CP
echo "--- 2. strace -c on a small input"
head -c 100000 in.bin > small.bin
strace -c -o /tmp/ex13/sum.txt ./slowcopy small.bin small.out 1
head -5 /tmp/ex13/sum.txt
echo "--- 3. the fix: a 64 KiB buffer"
( time ./slowcopy in.bin out.bin 65536 ) 2>&1 | grep -E "real|user|sys"
cmp in.bin out.bin && echo "copy is identical"
cd /; rm -rf /tmp/ex13
```

**[RAN]** on the VM. Output:

```
compiled clean
--- the complaint: 'copying 8 MB takes seconds' (buffer size 1)
real	0m5.377s
user	0m0.497s
sys	0m4.867s
--- 1. top while it runs: user or system time?
%Cpu(s): 10.0 us, 90.0 sy,  0.0 ni,  0.0 id,  0.0 wa,  0.0 hi,  0.0 si,  0.0 st 
    PID USER      PR  NI    VIRT    RES    SHR S  %CPU  %MEM     TIME+ COMMAND
  28190 ubuntu    20   0    2680   1344   1252 R  99.9   0.1   0:01.19 slowcopy
    PID STAT %CPU WCHAN      COMMAND
  28190 R    99.1 -          slowcopy
--- 2. strace -c on a small input
% time     seconds  usecs/call     calls    errors syscall
------ ----------- ----------- --------- --------- ----------------
 52.55    0.177970           1    100000           write
 47.36    0.160413           1    100002           read
  0.05    0.000183         183         1           execve
--- 3. the fix: a 64 KiB buffer
real	0m0.016s
user	0m0.000s
sys	0m0.006s
copy is identical
```

**What the results mean.**

- (a) **`sy`**: `top` shows `10.0 us, 90.0 sy`, and `time` says `user 0.497 s, sys 4.867 s`. Almost all the time is **in the kernel**, not in the program's code. `STAT R`, `WCHAN -`: it never sleeps, it computes (in the kernel). That alone points to **too many system calls**.
- (b) **`read` and `write`**, in equal number: 100 000 each for a 100 000-byte file. **One byte per call.** `strace -c` also shows each call costs about 1 microsecond *under strace*; for the 8 MB file that is 8 million reads plus 8 million writes: 16 million crossings between user and kernel (module 2) in 5.4 seconds, about 0.34 microseconds each. **Each system call is cheap; sixteen million are not.**
- (c) **A 64 KiB buffer instead of 1 byte**: `real 0.016 s`, from 5.377 s: more than 300 times faster, and `cmp` says the copy is identical. The fix is in how the program is called (`BUFSIZE`), not in the algorithm.
- **Why `perf` was not needed:** the clue was `sy` against `us`. In Lab 2 the answer was user time (`perf` found the function); here it was kernel time (`strace -c` found the call). The split decides the tool.

</details>

---

## 8. Where this shows up in minibox

Commit `46feebd`. minibox was written to be diagnosable: it prints what it was doing and why it failed. Where it does not (Lab 9, mutant B), the course used `strace`.

| Concept | Where | What it shows |
|---|---|---|
| An error that says what, where and why | `cg_write`, [`src/minibox.c` L239-L250](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L239): `cgroup: cannot write '%s' to %s/%s: %s` | The message of Lab 9, mutant A. It names the value, the file and the `strerror` text |
| `die()` | [`src/minibox.c` L60-L64](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L60): `perror(what)` then `_exit(1)` | Every fatal step in the child prints the step's name plus the system's reason (`perror`), then exits with code 1: a failing `pivot_root` would print `pivot_root: <reason>`. I did not trigger that one. The comment explains `_exit`: the child must not flush buffers that it copied from the parent |
| The exit code as a signal | `exit(2)` for a usage error at [L74](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L74); 1 for failures | Scripts and CI read the exit code: `2` means "called wrongly" (CI checks it), `1` a failure, as in Lab 9, mutant A |
| Reading limits and what happened | `report`, [L327-L348](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L327): `pids.peak`, `memory.peak`, `cpu.stat`, `memory.events` `oom_kill` | The same OOM evidence as Lab 7, read from the cgroup files instead of the kernel log: how many processes, how much memory, how much CPU, how many OOM kills |
| A built-in tracer | the `--trace` option, [L1292](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1292) (the `trace` field at [L52](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L52)) | "let the parent watch every syscall": minibox has its own small `strace` for debugging seccomp (module 9). I did not use `--trace` in this module; I used the real `strace` |
| The allowlist that caused a silent failure | `allowed_syscalls[]`, [L371-L417](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L371); the sleep calls are at [L411](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L411) | Lab 9, mutant B: removing two strings makes `sleep` do nothing, silently |
| The tests as a regression net | [`tests/run.sh`](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/run.sh): `run_bounded`, [L39](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/run.sh#L39) (a test is stopped after N seconds so a hung container does not hang the suite) | The idea behind both mutants: **a good test suite is a set of known symptoms**. I did not run the suite against the mutants. I would expect mutant A to fail every test that sets `--mem`. The test at [L110](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/tests/run.sh#L110) runs `sleep 1` inside a container, so mutant B should change its behaviour too; whether it is *reported* as a failure I did not check. A silent failure is only found by a test that checks the behaviour |

---

## 9. Review questions

**1. A server has a load average of 6 and `top` shows the CPU 100% idle. What could cause that, and which two tools confirm it?**

*Answer:* The load average counts runnable **and uninterruptible (D state)** processes, so processes stuck waiting for a disk (or a network file system) raise the load without using CPU. `vmstat` (`b` above 0, `wa` high) and `ps -eo pid,stat,wchan,comm` (processes in `D`, and which kernel function they wait in) confirm it; `iostat -x` shows the busy disk (Lab 3).

**2. `strace -p PID` on a process that uses 100% CPU prints nothing. Does that mean strace is broken? What tool next?**

*Answer:* No. The process is working in its own code, with no system calls, so there is nothing to trace (Lab 2). Use `perf record -g -p PID` and `perf report` to see which function uses the CPU.

**3. A client's connection attempt hangs for a long time, then fails. Another fails instantly with "Connection refused". What does each one say about the other machine?**

*Answer:* A hang then timeout: packets are being **dropped** (firewall, dead host, wrong route); `ss` shows `SYN-SENT` and the retransmit timer (Lab 4). "Refused": the packet arrived and the machine answered with a reset because **nothing listens** on that port. Different causes, different fixes (module 7).

**4. A service was running, and now it is gone. Its own log is empty. Where should the search start, and what is it looking for?**

*Answer:* The journal for the unit (`journalctl -u NAME --since ...`) and the kernel log (`journalctl -k` or `dmesg`), for **`oom-kill`** / `killed by the OOM killer` and `status=9/KILL`. A `SIGKILL` gives the program no chance to log anything. The `constraint=CONSTRAINT_MEMCG` line says the limit was a cgroup's, not the machine's (Lab 7).

**5. `df` says a file system is 75% full, `du` says the folder is nearly empty. Why, and how is it found and fixed?**

*Answer:* A deleted file that a process still holds open keeps its data until the last user closes it; `du` cannot see it (no name), `df` counts the blocks. Find it with `lsof +L1` or `ls -l /proc/PID/fd | grep deleted`. Fix: restart the program, or, to keep it running, truncate through the descriptor with `: > /proc/PID/fd/N` (Lab 8).

---

## 10. Sources and what I checked

**Checked by running:** every output marked **[RAN]**. After the labs I checked that the throwaway VM had no namespaces, `veth` devices, test units, mounts, loop devices or test processes left, and that `ufw` was inactive, the firewall ruleset was empty and the real `sshd` was `active`. After Lab 9 the minibox VM had no cgroup folders left, no git changes and an empty `rootfs/tmp`.

**Checked in man pages and other sources** (fetched, paraphrased):

- [ps(1)](https://man7.org/linux/man-pages/man1/ps.1.html) (process state codes, `wchan`, `%cpu`), [top(1)](https://man7.org/linux/man-pages/man1/top.1.html) (the CPU fields, load average, `-b`, `-n`), [vmstat(8)](https://man7.org/linux/man-pages/man8/vmstat.8.html) (columns; the first line is since boot), [free(1)](https://man7.org/linux/man-pages/man1/free.1.html) (`available`), [uptime(1)](https://man7.org/linux/man-pages/man1/uptime.1.html) (load counts runnable and uninterruptible processes, not normalised by CPUs), [strace(1)](https://man7.org/linux/man-pages/man1/strace.1.html) (options, errno display, slowdown), [ss(8)](https://man7.org/linux/man-pages/man8/ss.8.html), [lsof(8)](https://man7.org/linux/man-pages/man8/lsof.8.html) (`+L1`), [namei(1)](https://man7.org/linux/man-pages/man1/namei.1.html), [signal(7)](https://man7.org/linux/man-pages/man7/signal.7.html) (`SIGKILL` cannot be caught; number 9 on x86), [tcp(7)](https://man7.org/linux/man-pages/man7/tcp.7.html) (`tcp_syn_retries`, default 6), and the `perf-record`, `perf-report`, `perf-stat` and `perf-top` pages (what each does, `-F`, `-g`).
- The `/proc` pages: [proc_loadavg(5)](https://man7.org/linux/man-pages/man5/proc_loadavg.5.html), [proc_pid_status(5)](https://man7.org/linux/man-pages/man5/proc_pid_status.5.html), [proc_pid_wchan(5)](https://man7.org/linux/man-pages/man5/proc_pid_wchan.5.html), [proc_pid_fd(5)](https://man7.org/linux/man-pages/man5/proc_pid_fd.5.html).
- The USE method: [Brendan Gregg, "The USE Method"](https://www.brendangregg.com/usemethod.html).

**Differences between what the pages say and what I saw:**

- The `ss(8)` page lists TCP state names in lowercase (`syn-sent`, `established`, ...); `ss` prints `ESTAB` in its table. `ss -o state syn-sent` accepted the lowercase filter (Lab 4).
- The `proc_pid_fd(5)` page does not describe how a deleted file appears; I saw `(deleted)` in the VM (Lab 8) and the `lsof(8)` page's `+L1` entry.
- `perf-record(1)` does not mention `cpu-clock`, and I did not use it: Lab 2 used perf's default event, which worked in this VM.
- The `strace(1)` page says nothing I could find about a ptrace restriction; I ran `strace -p` and `perf record -p` with `sudo`, so I did not hit one. Whether `strace -p` works for a normal user depends on the system's `ptrace_scope` setting, which I did not look at.

**Tried and did not help / mistakes of mine:**

- Lab 2, first run: started the program under `timeout`, so I traced `timeout`, not the program. Fixed (and explained in the lab).
- Lab 3, first run: no `dsync`, so the disk finished 1.5 GB in 2 seconds and nothing could be observed. I measured the write speed with and without `dsync` and chose the second.
- Lab 3, a version printed the `iostat` header row instead of the data row (a `grep` pattern matched the header). Fixed.
- Lab 6: the journal tail did not show the Python error, only systemd's lines. I filtered the journal for the error text and re-ran the whole lab.
- Lab 9: my first count of "cgroups left" was 48: it counted the control files **inside** `/sys/fs/cgroup/minibox`, not folders. I counted folders only (0). My first view of mutant B showed that my prediction ("the container will be killed or fail") was wrong: the filter returned an error and the program silently went on.

**Not verified, so treat as background:**

- The retransmit schedule of SYN packets (Lab 4: faster than I expected; unexplained), and what makes the 1.0 s timer in the page.
- That the disk wait in Lab 3 is caused by the journal commit as the `jbd2_log_wait_commit` name suggests (I read the name, I did not read the kernel source).
- Why `handle_request` is missing from the `perf` call chain (Lab 2).
- That `ss` uses netlink, that `strace` is built on `ptrace` and `perf` on kernel sampling events: general knowledge about how they work; their man pages as I read them did not say.
- A genuine whole-machine OOM (versus a cgroup one), `perf` flame graphs, `bpftrace`, `tcpdump`, `iotop`, `pidstat`: not run. (`pidstat`, `iostat` and `vmstat` were installed on the VM; I used only `iostat` and `vmstat`.)
- Incident-response practice (taking a snapshot before restarting, writing it down) is common practice, not something I tested.
- Whether minibox's own test suite would catch either mutant (not run).

*Back to the [course index](README.md#modules).*
