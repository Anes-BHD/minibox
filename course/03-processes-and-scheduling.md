# Module 3: Processes and scheduling

*About 100 minutes with the labs. Needs: the Ubuntu 24.04 VM and `gcc` (`sudo apt-get install -y build-essential`). Builds on [module 1](01-what-a-kernel-is.md) and [module 2](02-linux-architecture.md).*

**By the end you can:**

- explain what a process is and what the kernel keeps for each one
- explain `fork`, `exec` and `wait`, and why Linux splits "make a process" from "run a program"
- explain what `clone` adds, and how threads are processes that share things
- explain zombies and orphans, and who cleans them up
- explain signals: what they are, which can be caught, and what exit code 137 means
- explain how the scheduler shares one CPU between many processes, and what `nice` does
- explain why PID 1 in a container behaves differently

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64 (a 1-CPU throwaway VM for most labs, your minibox VM for Lab 8) and pasted the output. Your numbers (PIDs, times) will differ. Every lab here is **Safe**. Lab 8 needs `sudo` and the minibox project. Nothing changes your system, apart from small files in your home folder that you delete at the end. Two labs start CPU-hungry loops: they stop by themselves or the lab tells you to kill them.

---

## 1. The problem

Open a terminal. In it, you run `ls`. A moment later you run `sleep 100 &`, and `ls` again. Your machine is doing a hundred things at once, but your CPU can run only a few streams of instructions at a time. (This VM has exactly one.)

Three problems follow:

1. **How does a new program come to life?** Something that already runs must create it.
2. **How do many programs share one CPU?** Each must get turns, fast enough that it feels simultaneous, and no program may hog the CPU.
3. **How do you tell a program from outside "stop", "pause", or "your child died"?** You need a way to send short messages to a running program.

The answers are: **processes** (units of running), **the scheduler** (the turn-giver) and **signals** (the short messages).

---

## 2. What a process is

A **process** is a running program, with everything the kernel needs to keep it separate from other programs. For each process the kernel tracks:

- an **ID**, the **PID** (process ID), a unique number
- its **parent**'s ID, the **PPID**
- its **memory**: a private address space (module 4)
- its **open files**, kept in a table of file descriptors (module 1)
- its **state**: running, sleeping, stopped and so on
- its **user and permissions** (module 9)
- how much CPU it used

In the kernel source, this record is a structure; I did not open the source for this course, so I do not name it here beyond saying it exists. You can read most of it through `/proc/<PID>/`, the folder per process (module 2).

### Credentials: IDs you will meet

`credentials(7)` defines the IDs. In short:

- **PID**: unique number given when the process is created.
- **PPID**: the PID of the process that created this one.
- **Process group**: a set of processes that can be signalled together, like a shell **job** (`ls | grep x` is one group). A **session** is a set of process groups, such as everything started from one terminal login.
- **TGID** (thread group ID): the ID shared by all threads of one process. A process's TGID equals its PID. This is explained under threads below.

### Process states

A process is always in one state (`proc_pid_status(5)` lists them). The ones you see most:

| Letter | State | Meaning |
|---|---|---|
| `R` | running | on a CPU, or ready and waiting for one |
| `S` | sleeping | waiting for something (input, a timer); can be woken by a signal |
| `D` | uninterruptible sleep | waiting for hardware, usually disk; will not react to signals until done |
| `T` | stopped | paused by a signal such as SIGSTOP |
| `Z` | zombie | finished, but the parent has not collected the result |

I describe `D` as "usually disk" from general knowledge; the man page just lists the letters. You will meet `D` again in module 13, where a stuck `D` process is a classic symptom.

---

## 3. Creating processes: fork, exec, wait

How do you start a program in Linux? Not with one call. Linux splits it into two:

1. **`fork`**: the running process makes a copy of itself. Now there are two processes, the **parent** and the **child**, running the same code. The child has its own PID, and its PPID is the parent's PID. `fork(2)` says the child has "its own unique process ID" and starts with a single thread, the one that called `fork`.
2. **`exec`** (the system call is `execve`): the child replaces its program with another. `execve(2)` says it does not return on success, because the old program is gone, and that the PID stays the same. It is the same process, now running a new program.
3. **`wait`**: the parent waits until the child ends, and collects its **exit status** (the number it ended with).

Why two steps? Between `fork` and `exec` the child can change things about itself: redirect its output, drop privileges, enter new namespaces. Then it runs the new program with those settings. This is exactly how a shell does `ls > file`, and it is exactly what minibox does.

**Copy-on-write.** Copying a whole process's memory on every `fork` would be slow. Linux uses **copy-on-write** (`fork(2)`: "Under Linux, fork() is implemented using copy-on-write pages"): parent and child first share the same memory pages, and a page is copied only when one of them writes to it. Module 4 explains pages.

### The path of `ls`

When bash runs `ls /`:

![Diagram: bash calls fork(), the child calls exec() to become ls, exits, and the parent wakes up with SIGCHLD.](images/d3_1.png)

`SIGCHLD` is a **signal** the kernel sends to a parent when a child ends (section 5). You will see all of this in Lab 2.

### `clone`: the general call

`fork` is the simple case. Linux has a more general system call, **`clone`**, where flags say what the child **shares** with the parent and what is new. `clone(2)` describes flags such as:

| Flag | What it does |
|---|---|
| `CLONE_VM` | parent and child share one memory space |
| `CLONE_FS` | share the root directory, current directory and umask |
| `CLONE_FILES` | share the file descriptor table |
| `CLONE_SIGHAND` | share the table of signal handlers |
| `CLONE_THREAD` | the child joins the parent's **thread group** (same PID, shown as TGID) |
| `CLONE_NEWPID` and other `CLONE_NEW*` | give the child a new **namespace** (module 8) |

I read `CLONE_FS`, `CLONE_FILES`, `CLONE_SIGHAND` and `CLONE_THREAD` in the man page text. The `CLONE_VM` description comes from a summary of the page, and from observation in Lab 5. A plain `fork` shares nothing. A thread shares almost everything. A container is a `clone` with `CLONE_NEW*` flags. So processes, threads and containers are variations on one system call.

### Approaches and trade-offs: fork+exec versus a single "spawn"

- **Split (Linux, Unix):** flexible, because the child can prepare itself before `exec`. Cost: a `fork` of a big process has to set up copy-on-write for all of it first, and the child is then thrown away at `exec`. (This is the usual argument. I did not measure it.)
- **A single call that starts a program (Windows `CreateProcess`, and `posix_spawn` on Unix):** simpler for the common case, but you must list every preparation as a parameter. I did not verify any claim about Windows against a primary source, so take it as general background.

---

## 4. When processes end: zombies and orphans

When a process exits, the kernel frees its memory and files, but it keeps a small record: the PID and the exit status. Why? Because the parent may want to ask, "how did my child end?" That record stays until the parent calls `wait`.

A **zombie** is a child that has ended but has not been waited for (`wait(2)`). It uses no CPU or memory, only a slot in the process table. A few zombies are harmless. A program that creates thousands without calling `wait` can run the system out of PIDs. I know the last effect from general knowledge; I did not test it.

An **orphan** is a child whose parent ended first. The kernel hands it to another process, normally **PID 1**, which waits for it when it ends. `wait(2)` says an orphan's parent becomes init, or the nearest **subreaper** (an ancestor process that has asked to adopt orphans). Lab 3 shows both.

That is why PID 1 matters in a container: if your container's PID 1 does not call `wait`, orphaned children become zombies for good (section 8 and module 8).

---

## 5. Signals

A **signal** is a short message the kernel delivers to a process. A signal has a number and a name. What happens when it arrives is decided by the process's **disposition** for that signal:

- **default action**: terminate, terminate and dump core, ignore, stop or continue
- **ignore** it
- **catch** it: run a **signal handler**, a function the program registered

Common signals on x86 (`signal(7)`; the numbers are the same on Lab 4's `kill -l`):

| Signal | No. | Default action | Typical use |
|---|---|---|---|
| `SIGHUP` | 1 | terminate | terminal closed |
| `SIGINT` | 2 | terminate | Ctrl+C |
| `SIGKILL` | 9 | terminate | forced kill |
| `SIGSEGV` | 11 | terminate and dump core | invalid memory access (module 1, Lab 5) |
| `SIGTERM` | 15 | terminate | polite request to stop |
| `SIGCHLD` | 17 | ignore | a child ended |
| `SIGSTOP` | 19 | stop | pause |
| `SIGCONT` | 18 | continue | resume |

(I checked the numbers for `SIGHUP`, `SIGINT`, `SIGKILL`, `SIGSEGV`, `SIGTERM` and `SIGCHLD` against the man page. The numbers 18 and 19 for `SIGCONT` and `SIGSTOP` are the usual x86 ones, but I did not check them here: run `kill -l` to see them on your machine. Default actions for `SIGHUP` and `SIGINT` are the usual ones; I checked the other rows.)

**Two signals cannot be caught, blocked or ignored: `SIGKILL` and `SIGSTOP`.** `signal(7)` says so. That is why `kill -9` always works (except for a process stuck in `D` state, which does not react until its wait ends, which is my understanding, not a quote). It is also why a well-behaved program should handle `SIGTERM`: it is the only chance to clean up.

**Exit codes of killed processes.** In module 1 you saw that a process killed by signal N reports 128+N in the shell. So 137 = 128 + 9 (killed by `SIGKILL`), and 143 = 128 + 15 (`SIGTERM`). `kill -9` leaves 137. You will see 137 constantly in Docker and Kubernetes, because an out-of-memory kill is a `SIGKILL` (module 4).

Signals are a crude form of **IPC** (inter-process communication). Pipes, sockets and shared memory are the other forms.

---

## 6. Threads

A **thread** is a flow of execution inside a process. All threads of a process share its memory, open files and signal handlers, but each has its own stack (its working space for function calls) and its own CPU state. Compare:

- Two **processes** share nothing by default. Safe, but talking to each other needs IPC.
- Two **threads** share everything. Fast to talk to each other (they just read the same memory), but one buggy thread can corrupt the others.

On Linux a thread is made with `clone` using `CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD` and a few more flags. `pthreads(7)` says the modern implementation, **NPTL** (Native POSIX Thread Library), uses `clone(2)` in a one-to-one way: one kernel scheduling entity per thread. Lab 5 shows the actual flags.

The kernel does not really distinguish "process" from "thread". Both are **tasks**. For each task there is a **thread ID** (shown as `LWP` in `ps -L`, and as `Pid` in `/proc/<n>/status`), and all tasks of one process share one **thread group ID** (TGID), which is what userspace calls "the PID". That is why `getpid()` returns the same number in all threads. (`proc_pid_status(5)` defines `Tgid` as the thread group ID, and `pthreads(7)` says all members of a thread group share a PID.)

---

## 7. Scheduling: who gets the CPU?

The **scheduler** is the kernel part that decides which process runs on which CPU next.

Why is it needed? Because processes outnumber CPUs. Many are not even ready to run: they wait for a key press or a disk. The scheduler gives the CPU to those that are **runnable** (state `R`), in turns.

- A **time slice** is the amount of time a process may run before the scheduler may take the CPU away.
- **Preemption** is the scheduler interrupting a running process, using a **timer interrupt** (a signal from the hardware clock; module 6) so the CPU returns to the kernel, which can pick someone else.
- A **context switch** is the act of switching from one process to another: save the registers of the old one, load those of the new one.

A process gives up the CPU in two ways. **Voluntarily**, when it blocks (waits for input or sleeps). **Involuntarily**, when its slice runs out and the scheduler preempts it. The kernel counts both in `/proc/<pid>/status` as `voluntary_ctxt_switches` and `nonvoluntary_ctxt_switches`. A program that mostly waits has many voluntary switches. A program that computes all the time has mostly involuntary ones. Lab 6 shows this.

### Fairness and `nice`

Linux's normal scheduler tries to be **fair**: give each runnable process a fair share of CPU. **Nice** is how you say that one process should get less (or more). The nice value runs from -20 (greatest share) to +19 (smallest). `sched(7)` says each step changes the weight by a factor of about 1.25.

That gives a prediction you can test: nice 19 is 19 steps of 1.25, and 1.25^19 is about 69. So against a nice-0 process, a nice-19 process should get about 1/70 of the CPU, around 1.4%. Lab 6 measures this.

### Scheduling policies

`sched(7)` lists **policies**:

| Policy | For | Notes |
|---|---|---|
| `SCHED_OTHER` (kernel name `SCHED_NORMAL`) | ordinary programs | the default; nice applies |
| `SCHED_BATCH`, `SCHED_IDLE` | background jobs | lower urgency |
| `SCHED_FIFO`, `SCHED_RR` | **real-time**: priority 1 to 99, always beat normal processes | dangerous if misused: a real-time process that never blocks can starve everything normal |
| `SCHED_DEADLINE` | tasks with a deadline | since Linux 3.14 |

I read the "dangerous" risk from the nature of fixed priorities; the man page's exact words may differ.

### CFS and EEVDF

For years the normal scheduler was **CFS**, the Completely Fair Scheduler. The kernel documentation says it models an ideal multi-tasking CPU by tracking each task's **virtual runtime** and always running the one that has had the least. Newer kernels replace it with **EEVDF** (Earliest Eligible Virtual Deadline First). The kernel docs say the kernel began transitioning to EEVDF in version 6.6, and the CFS page says CFS is making room for EEVDF. The docs do not give one version where CFS was fully gone. Your VM runs 6.8, so it is past that start.

**A documentation trap:** the man page `sched(7)` that I fetched still says the default scheduler is CFS and does not mention EEVDF. Man pages and kernel docs can disagree. When they do, the version of the kernel docs that matches your kernel is the better guide. Lab 7 shows kernel settings consistent with EEVDF on this VM; that is supporting evidence, not proof, because I did not look up every setting name.

### Approaches and trade-offs

- **Throughput versus responsiveness.** Long slices waste less time switching but make interactive programs lag. Short slices feel snappy but switch more. Real schedulers balance both. (The general trade-off; I did not measure it.)
- **Fair versus guaranteed.** The normal scheduler is fair on average with no promises. Real-time policies give guarantees, and can starve others. Pick the least strict policy that works.
- **One queue per CPU.** With several CPUs, the scheduler keeps a queue per CPU and moves processes between them to balance. I did not observe this with only 1 CPU on the lab VM.

### Load average

`uptime` and `/proc/loadavg` show three numbers: the **load average** over 1, 5 and 15 minutes. `proc_loadavg(5)` says it is the average number of tasks that are running or waiting to run (state `R`), or waiting for disk (state `D`). A load of 1.0 on a 1-CPU machine means the CPU is just busy. A load of 4.0 on that machine means about 3 tasks wait in line. Lab 1 shows idle values.

---

## 8. Diagrams

### Process states

![Diagram: process states ready, running, sleeping, stopped and zombie, and the events that move a process between them.](images/d3_2.png)

### Time on one CPU

![Diagram: one CPU runs processes A, B and C in turn; each switch is a context switch, forced (preempted) or voluntary (blocked).](images/d3_3.png)

### Process, thread, container: one `clone`

![Diagram: fork() copies the memory, clone() with thread flags shares it, clone() with namespace flags gives the child new namespaces.](images/d3_4.png)

---

## 9. Hands-on labs

All labs ran as the normal user. Clean up with `rm -rf ~/m3` at the end.

### Lab 1: Look at processes

*Safe.*

```bash
ps -eo pid,ppid,stat,comm --forest | head -12
grep -E "^(Name|State|Tgid|Pid|PPid|Threads|VmRSS|voluntary_ctxt_switches|nonvoluntary_ctxt_switches)" /proc/self/status
cat /proc/loadavg
uptime
```

**[RAN]**

```
    PID    PPID STAT COMMAND
      2       0 S    kthreadd
      3       2 S     \_ pool_workqueue_release
      4       2 I<    \_ kworker/R-rcu_g
      5       2 I<    \_ kworker/R-rcu_p
      6       2 I<    \_ kworker/R-slub_
      7       2 I<    \_ kworker/R-netns
      8       2 I     \_ kworker/0:0-cgwb_release
      9       2 I     \_ kworker/0:1-events
     10       2 I<    \_ kworker/0:0H-events_highpri
     11       2 I     \_ kworker/u2:0-events_power_efficient
     12       2 I<    \_ kworker/R-mm_pe
Name:	grep
State:	R (running)
Tgid:	1685
Pid:	1685
PPid:	1674
VmRSS:	    2200 kB
Threads:	1
voluntary_ctxt_switches:	0
nonvoluntary_ctxt_switches:	1
0.01 0.05 0.03 1/119 1689
 17:39:06 up 7 min,  2 users,  load average: 0.01, 0.05, 0.03
```

**How to read it.**

- `--forest` draws the process tree. The first row in this cut is PID 2, `kthreadd` (module 1): its children are kernel threads. PID 1 (systemd) and its tree are further down, which `head` cut off.
- The `STAT` column adds letters to the state. `I` is an **idle** kernel thread. `<` means high priority, `N` means low priority (you will see `N` in Lab 6). `I` and `<` I read from the output, not from the man page.
- `/proc/self` is "the process reading it". Here that is `grep`. It is `R` (running), because it is the one running right now. Its PID (1685) differs from its PPID (1674, the shell). It has used 2200 kB of resident memory (`VmRSS`, the part of its memory that is in RAM now; module 4), has 1 thread, and has been switched out once involuntarily.
- `/proc/loadavg`: the three load averages, then `1/119` (1 task runnable now, 119 exist; `proc_loadavg(5)`), then the PID of the most recently created process.
- The VM is idle: load around 0.01.

### Lab 2: How a shell runs a command

*Safe.*

```bash
strace -f -qq -e trace=clone,clone3,execve,wait4,exit_group bash -c 'ls / >/dev/null; true' 2>&1 | cut -c1-120
```

**[RAN]** (I wrote the trace to a file with `-o`; the lines are the same):

```
1680 execve("/usr/bin/bash", ["bash", "-c", "ls / >/dev/null; true"], 0x7ffc71507eb0 /* 16 vars */) = 0
1680 clone(child_stack=NULL, flags=CLONE_CHILD_CLEARTID|CLONE_CHILD_SETTID|SIGCHLD, child_tidptr=0x771988ceea10) = 1681
1680 wait4(-1,  <unfinished ...>
1681 execve("/usr/bin/ls", ["ls", "/"], 0x5d187889e2c0 /* 16 vars */) = 0
1681 exit_group(0)                     = ?
1680 <... wait4 resumed>[{WIFEXITED(s) && WEXITSTATUS(s) == 0}], 0, NULL) = 1681
1680 --- SIGCHLD {si_signo=SIGCHLD, si_code=CLD_EXITED, si_pid=1681, si_uid=1000, si_status=0, ...
1680 wait4(-1, 0x7fff4f2184d0, WNOHANG, NULL) = -1 ECHILD (No child processes)
1680 exit_group(0)                     = ?
```

**How to read it.** This is the picture from section 3, line by line:

- PID 1680 is bash. It makes a `clone` with no sharing flags (just `SIGCHLD`, the signal to send the parent at the child's end). That is a `fork` in glibc's clothes: the **C library's `fork` is implemented with the `clone` system call**. The result `= 1681` is the child's PID.
- bash calls `wait4`, a wait. The `<unfinished ...>` means it blocks.
- The child, PID 1681, runs `execve("/usr/bin/ls")`: now it is `ls`. Then `exit_group(0)` ends it with status 0.
- bash's `wait4` returns 1681 with `WIFEXITED(s) && WEXITSTATUS(s) == 0`. A `SIGCHLD` signal arrives (with `si_pid=1681`).
- The last `wait4(-1, ..., WNOHANG, ...)` returns `ECHILD`: no children left.

### Lab 3: Zombies and orphans

*Safe. Each runs for seconds.*

```bash
# A zombie: a parent that forks and never waits
python3 - <<'EOF' &
import os, time
pid = os.fork()
if pid == 0:
    os._exit(0)          # the child ends at once
time.sleep(8)            # the parent never calls wait
EOF
sleep 1; ps -o pid,ppid,stat,comm --ppid $!
wait

# An orphan: the parent (this inner bash) ends first
bash -c 'sleep 30 & echo child=$!'
sleep 0.5
ps -o pid,ppid,stat,comm -C sleep
ps -o pid,args -p "$(ps -o ppid= -C sleep | tr -d ' ')"
pkill -x sleep       # clean up (only the sleep we made)
```

**[RAN]**

```
    PID    PPID STAT COMMAND
   2646    2644 Z    python3
child=2649
    PID    PPID STAT COMMAND
   2649       1 S    sleep
    PID COMMAND         COMMAND
      1 systemd         /sbin/init
```

**How to read it.**

- The first listing shows the child of the python parent (PPID 2644): state `Z`, a zombie. The command name is still `python3` because the child was a fork, a copy, with the same name. It has finished, but its parent sleeps and never calls `wait`.
- After the parent ends (`wait` returns after about 8 seconds), the zombie is adopted by PID 1 and collected, and it disappears. I did not print that last step.
- The orphan: `sleep 30` was started by an inner bash that exited at once. The `sleep` now has PPID 1: **systemd adopted it**. The `ps` shows PID 1 is `/sbin/init`, which on Ubuntu is a link to systemd.
- On a desktop session, an orphan may be adopted by a per-user systemd instead of PID 1 (that is a subreaper, `wait(2)`). On this VM it went to PID 1. I did not test a desktop session.
- `pkill -x sleep` kills processes whose name is exactly `sleep`. Here only my own. Do not run it on a machine with other `sleep` jobs you care about.

### Lab 4: Signals

*Safe.*

```bash
cat > ~/sig.sh <<'EOF'
trap "echo got TERM, but I choose to keep running" TERM
trap "echo got USR1" USR1
echo started $$
while :; do sleep 0.2; done
EOF
bash ~/sig.sh & P=$!
sleep 0.6
kill -TERM $P; sleep 0.4
kill -USR1 $P; sleep 0.4
echo "alive after TERM and USR1? $(kill -0 $P 2>/dev/null && echo yes || echo no)"
kill -STOP $P; sleep 0.3; echo "state after STOP: $(ps -o stat= -p $P)"
kill -CONT $P; sleep 0.3; echo "state after CONT: $(ps -o stat= -p $P)"
kill -KILL $P; wait $P 2>/dev/null; echo "exit status after KILL: $?"
kill -l | head -3
rm ~/sig.sh
```

**[RAN]**

```
started 2740
got TERM, but I choose to keep running
got USR1
alive after TERM and USR1? yes
state after STOP: T
state after CONT: S
exit status after KILL: 137
 1) SIGHUP	 2) SIGINT	 3) SIGQUIT	 4) SIGILL	 5) SIGTRAP
 6) SIGABRT	 7) SIGBUS	 8) SIGFPE	 9) SIGKILL	10) SIGUSR1
11) SIGSEGV	12) SIGUSR2	13) SIGPIPE	14) SIGALRM	15) SIGTERM
```

**How to read it.**

- The script **catches** `SIGTERM` with `trap` and prints instead of dying. It catches `SIGUSR1` too (`SIGUSR1` is a signal with no built-in meaning: programs use it as they like). Both signals arrived and the process lived on.
- `kill -0` sends no signal. It only checks that the process exists and that you may signal it.
- `SIGSTOP` moves the process to state `T`, and `SIGCONT` returns it to `S`. The program did not need to cooperate: **`SIGSTOP` and `SIGKILL` are handled by the kernel itself**, as `signal(7)` says they cannot be caught.
- `SIGKILL` ended it, and the shell reported exit status **137**, which is 128 + 9.
- **A first attempt failed, and the reason is useful.** I first used `SIGINT` instead of `SIGUSR1`, and the trap printed nothing. I did not dig into why in the kernel. The bash manual says that signals ignored when the shell starts cannot be trapped, and a background job started from a script has `SIGINT` ignored. I did not confirm this on the VM, so treat the cause as likely, not proven.

### Lab 5: Threads

*Safe.* First the program, `thr.c`:

```c
#include <pthread.h>
#include <stdio.h>
#include <unistd.h>

static void *worker(void *arg)
{
    (void)arg;
    sleep(3);
    return NULL;
}

int main(void)
{
    pthread_t t[3];

    for (int i = 0; i < 3; i++)
        pthread_create(&t[i], NULL, worker, NULL);
    printf("pid=%d\n", getpid());
    fflush(stdout);
    for (int i = 0; i < 3; i++)
        pthread_join(t[i], NULL);
    return 0;
}
```

```bash
mkdir -p ~/m3 && cd ~/m3
# (save the code above as thr.c)
gcc -Wall -Wextra -pthread -o thr thr.c
./thr & T=$!; sleep 1
ps -L -o pid,lwp,nlwp,comm -p $T
ls /proc/$T/task
grep -E "^(Tgid|Pid|Threads)" /proc/$T/status
wait $T
strace -f -qq -e trace=clone3,clone ./thr 2>&1 | grep -m1 clone | cut -c1-200
```

**[RAN]**

```
pid=3157
    PID     LWP NLWP COMMAND
   3157    3157    4 thr
   3157    3159    4 thr
   3157    3160    4 thr
   3157    3161    4 thr
3157
3159
3160
3161
Tgid:	3157
Pid:	3157
Threads:	4
clone3({flags=CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD|CLONE_SYSVSEM|CLONE_SETTLS|CLONE_PARENT_SETTID|CLONE_CHILD_CLEARTID, child_tid=0x77acddbff990, parent_tid=0x77acddbff990, exit_si
```

(The `clone3` line comes from the second run of the program, under `strace`, so only its flags matter, not its addresses.)

**How to read it.**

- The program made 3 threads, so there are 4 tasks: the main one plus three. `NLWP` (number of lightweight processes, the older name for threads) is 4. All four rows show the **same PID** (3157): the thread group ID. `LWP` is each thread's own ID. The main thread's ID equals the PID.
- `/proc/<pid>/task` lists one entry per thread. `Threads: 4` in `status` agrees.
- The `clone3` call shows the flags: `CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD`, the combination from section 6, plus extras for locking and thread-local storage that I did not look up. The kernel's newer version of `clone` is `clone3`; module 9 shows minibox returning an error for it on purpose.
- Compare with Lab 2: the shell's `fork` used **no** sharing flags. Here the thread shares everything. Same system call, different flags.

### Lab 6: Scheduling, nice and context switches

*Safe. Starts 3 background jobs; the lab kills them. The VM has **one** CPU, which makes the effect clear. On a multi-CPU machine, two busy loops would each get their own CPU, and nice would show nothing. Use `taskset -c 0` to put both on CPU 0.*

```bash
nproc
( while :; do :; done ) & A=$!                       # nice 0
( exec nice -n 19 bash -c 'while :; do :; done' ) & B=$!   # nice 19
sleep 10
for p in $A $B; do
  s=($(sed -E 's/^[0-9]+ \(.*\) //' /proc/$p/stat))
  echo "pid=$p nice=$(ps -o ni= -p $p | tr -d ' ') cpu_ticks=$(( ${s[11]} + ${s[12]} ))"
done
ps -o pid,ni,pcpu,stat -p $A,$B
sleep 100 & S=$!
for p in $A $B $S; do echo "$(cat /proc/$p/comm) $p: $(grep ctxt /proc/$p/status | tr '\n\t' '  ')"; done
echo "sleeper: state=$(ps -o stat= -p $S) wchan=$(cat /proc/$S/wchan)"
kill $A $B $S
getconf CLK_TCK
chrt -p $$
```

**[RAN]** (I ran this twice; both runs gave 985 and 14 ticks. The output below is the second run.)

```
1
pid=3175 nice=0 cpu_ticks=985
pid=3176 nice=19 cpu_ticks=14
    PID  NI %CPU STAT
   3175   0 98.4 R
   3176  19  1.3 RN
bash 3175: voluntary_ctxt_switches: 0 nonvoluntary_ctxt_switches: 318 
bash 3176: voluntary_ctxt_switches: 0 nonvoluntary_ctxt_switches: 147 
sleep 3187: voluntary_ctxt_switches: 1 nonvoluntary_ctxt_switches: 0 
sleeper: state=S wchan=hrtimer_nanosleep
100
pid 3149's current scheduling policy: SCHED_OTHER
pid 3149's current scheduling priority: 0
```

**How to read it.**

- `cpu_ticks` adds the process's user time and system time, fields 14 and 15 of `/proc/<pid>/stat`. In the array `s`, they sit at positions 11 and 12, because I cut off the first two fields (the PID and the name). I took those field numbers from the layout of that file, not from the man page.
- One CPU, two endless loops. The nice-0 loop got 98.4% of the CPU, and the nice-19 loop 1.3%. `RN`: running, with low priority (`N`).
- The CPU time actually used: 985 ticks versus 14. `CLK_TCK` is 100, so a tick is 1/100 second: 9.85 seconds versus 0.14 seconds, over about 10 seconds. The ratio is about 70 to 1, that is **1.4%** for the nice process. Section 7 predicted about 1/70 from `sched(7)`'s 1.25 per step. The measurement matches the prediction. I did not look up the kernel's weight table behind it.
- **Context switches:** the two busy loops have almost only **non**voluntary switches (318 and 147; the nice loop got fewer turns). They never wait, so the scheduler had to interrupt them. The sleeper has 1 voluntary switch and 0 involuntary: it hardly ran at all.
- `wchan` shows what a sleeping process is waiting on, here the kernel function `hrtimer_nanosleep`, a timer sleep. It needs no `sudo` here.
- `chrt -p` shows the shell's policy: `SCHED_OTHER`, the default.
- On a multi-CPU machine: add `taskset -c 0` before each loop.

### Lab 7: Which scheduler?

*Needs sudo (read-only). Reads kernel debug files.*

```bash
uname -r
sudo ls /sys/kernel/debug/sched | head -5
sudo grep -o -E "(PLACE_LAG|RUN_TO_PARITY|PLACE_DEADLINE_INITIAL)" /sys/kernel/debug/sched/features
grep -E "CONFIG_(FAIR_GROUP_SCHED|CFS_BANDWIDTH|SCHED_AUTOGROUP|PREEMPT_DYNAMIC)=" /boot/config-$(uname -r)
ls /proc/sys/kernel | grep ^sched
```

**[RAN]**

```
6.8.0-155-generic
base_slice_ns
debug
features
latency_warn_ms
latency_warn_once
PLACE_LAG
PLACE_DEADLINE_INITIAL
RUN_TO_PARITY
CONFIG_PREEMPT_DYNAMIC=y
CONFIG_FAIR_GROUP_SCHED=y
CONFIG_CFS_BANDWIDTH=y
CONFIG_SCHED_AUTOGROUP=y
sched_autogroup_enabled sched_cfs_bandwidth_slice_us sched_deadline_period_max_us sched_deadline_period_min_us sched_energy_aware sched_rr_timeslice_ms sched_rt_period_us sched_rt_runtime_us sched_schedstats sched_util_clamp_max sched_util_clamp_min sched_util_clamp_min_rt_default
```

**How to read it.**

- The kernel is 6.8, after the 6.6 start of the EEVDF transition that the kernel docs describe.
- `/sys/kernel/debug/sched` is **debugfs**, a special filesystem for kernel developers. `base_slice_ns` (a base time slice in nanoseconds) and the feature names `PLACE_LAG` and `RUN_TO_PARITY` are, as far as I know, EEVDF settings. I did not check these names against documentation, so this is supporting evidence only.
- `CFS_BANDWIDTH=y` is the part of the scheduler that enforces CPU limits for groups. This is how `cpu.max` works in a cgroup (module 8) and in minibox's `--cpu` option.
- `FAIR_GROUP_SCHED=y` lets the scheduler share fairly **between groups** of processes, not just between single processes. cgroups use it.
- The `sched_rt_*` files control how much CPU real-time tasks may use, to limit the starvation risk mentioned in section 7. I did not read what the defaults mean.
- On your machine, `debugfs` may not be mounted for normal users, and the files may differ.

### Lab 8: PID namespaces in minibox

*Needs sudo and the minibox project. VM only.*

```bash
cd ~/minibox
# inside: PID 1, and a signal sent to itself
sudo ./build/minibox run ./rootfs /bin/sh -c 'echo inside: pid=$$; kill -TERM $$; echo survived a SIGTERM sent to myself; grep -E "^(Name|NSpid)" /proc/self/status | tr "\n\t" "  "; echo'

# both sides: run a sleeping container, look at it from the host
sudo ./build/minibox run ./rootfs /bin/sleep 6 > /tmp/i2.out 2>&1 &
sleep 2
HP=$(grep -o "pid on the host: [0-9]*" /tmp/i2.out | grep -o "[0-9]*$")
grep -E "^(Name|NSpid|PPid)" /proc/$HP/status | tr "\n\t" "  "; echo
ps -o pid,comm -p "$(ps -o ppid= -p $HP | tr -d ' ')"
readlink /proc/self/ns/pid; sudo readlink /proc/$HP/ns/pid
wait; sudo rm -f /tmp/i2.out
```

**[RAN]** (the lines about cgroup limits and sandbox are filtered out here)

```
[parent] child's pid on the host: 38970
[child] my pid inside the namespace: 1
inside: pid=1
survived a SIGTERM sent to myself
Name: grep NSpid: 2
[parent] summary: peak_processes=3 peak_memory=844KiB cpu_time=11ms throttled=0
host pid of the container process: 38976
Name: sleep PPid: 38975 NSpid: 38976 1
  38975 minibox
pid:[4026531836]
pid:[4026532220]
```

**How to read it.**

- The same process has **two PIDs**: 38970 on the host (printed by the parent) and 1 inside. `NSpid` in `/proc/<pid>/status` lists a process's PID in each namespace, from the outermost to the innermost: `38976 1` from the host's view. From inside, `/proc` shows only the inner view (`NSpid: 2`, because the `grep` command is the second process there).
- The shell is PID 1 inside and sent itself `SIGTERM`, which has default action "terminate". It **survived**. `pid_namespaces(7)` explains why: a namespace's PID 1 only receives signals for which it has installed a handler (with exceptions for `SIGKILL` and `SIGSTOP` from outside). I tested only a signal sent to itself, not one from another process in the namespace.
- This is why `kill_container` in minibox sends `SIGKILL` (section 10).
- From the host, `sleep`'s parent (PPid 38975) is `minibox`. The container's PID 1 is a child of the parent minibox process, an ordinary parent-child relationship.
- The two `pid:[...]` numbers are **namespace identifiers**: different numbers mean different PID namespaces (module 8).
- `peak_processes=3` is minibox's own report (module 8): at most 3 processes ran in the container.

---

## 10. Where this shows up in minibox

Commit `46feebd`.

| Concept | Where | What it shows |
|---|---|---|
| `clone` with namespace flags | `flags` at [line 1344](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1344), `clone(...)` at [1346](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1346) | The flags are `CLONE_NEWPID \| CLONE_NEWUTS \| CLONE_NEWNS \| CLONE_NEWIPC \| CLONE_NEWNET \| SIGCHLD`. The `SIGCHLD` at the end is the same signal as in Lab 2: the parent is notified when the child ends. |
| `exec` | `execvp` in `child_main`, [line 1265](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1265) | After all the setup, the child replaces itself with your command, which becomes PID 1 of the namespace. This is the "prepare between fork and exec" idea from section 3. |
| `wait` | `waitpid(pid, &status, 0)` at [line 1387](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1387) | The parent collects the exit status. With `--trace` it uses `trace_loop` instead. |
| `wait` for any tracee | `waitpid(-1, &st, __WALL)` at [line 864](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L864) | `-1` means "any child"; `__WALL` includes threads. The comment on that line says "any tracee, process or thread". |
| Following forks and threads | `PTRACE_O_TRACEFORK`, `TRACEVFORK`, `TRACECLONE` at [lines 841-843](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L841) | The tracer follows the new children, which is how `--trace` sees `fork`, `vfork` and `clone` (including threads). |
| Signals and PID 1 | `kill_container` at [lines 1225-1230](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1225), the comment above it, and `sigaction` at [1353-1359](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1353) | The comment says PID 1 of a namespace ignores signals it has no handler for, so a polite `SIGINT` or `SIGTERM` would do nothing, but `SIGKILL` cannot be ignored. So when you press Ctrl+C on minibox, its handler sends `SIGKILL` to the container. Lab 8 observed the same rule. |
| Real PIDs vs namespace PIDs | `printf("[parent] child's pid on the host: %d\n", pid)` at [line 1376](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1376) and `[child] my pid inside the namespace` in `child_main` | The same process, two numbers. |

What minibox does **not** do is run a mini-init: your command is PID 1 and nobody reaps orphans that it leaves behind. A real container runtime often adds a small init for that job. I did not verify what Docker does here, so I make no claim about it.

---

## 11. Review questions

**1. Why does Linux create a process in two steps (`fork`, then `exec`)? What can you do between them?**

*Answer:* `fork` makes a copy of the running process, and `exec` replaces the copy's program. Between the two, the child is still your code, so it can change its own setup before the new program starts: redirect files, drop privileges, enter new namespaces. A shell redirect (`ls > file`) and minibox's setup both use this gap.

**2. What is a zombie, how does it arise, and what clears it?**

*Answer:* A zombie is a process that has ended but whose parent has not called `wait` to collect its exit status. The kernel keeps a small record (PID and status) until then. It clears when the parent calls `wait`, or when the parent exits and PID 1 (or a subreaper) adopts and reaps the child. Lab 3.

**3. A container shows exit code 137. What most likely happened?**

*Answer:* The process was killed by signal 9 (`SIGKILL`): exit codes above 128 mean "killed by signal (code - 128)". Common causes are `kill -9`, or the kernel's out-of-memory killer (module 4). To be sure you must look at the logs; the code alone says only that signal 9 arrived.

**4. What is the difference between a thread and a process on Linux?**

*Answer:* Both are created with `clone`. A thread is made with flags that share memory, files, filesystem info and signal handlers (`CLONE_VM`, `CLONE_FILES`, `CLONE_FS`, `CLONE_SIGHAND`, `CLONE_THREAD`), and all threads of a process share one TGID, which `getpid()` returns. A `fork`ed process shares nothing by default and has its own PID and memory. Lab 5 shows both cases.

**5. Two CPU-bound processes run on a one-CPU machine, one at nice 0 and one at nice 19. About how much CPU does each get, and why do both show mostly involuntary context switches?**

*Answer:* About 98.6% and 1.4% (my measurement: 985 versus 14 ticks): each nice step changes the weight by about 1.25, and 1.25^19 is about 69. Both never block, so they never give up the CPU voluntarily. The scheduler has to interrupt them, which counts as involuntary switches.

---

## 12. Practical exercise

**Goal:** write a small program that does what the shell does: fork, exec, wait, and report how the child ended. Then break it on purpose.

**Write** `spawn.c`:

1. `fork()` a child. Check for errors.
2. In the child, `exec` a program: by default `echo "hello from the child"`. If the program gets a second argument, run it as a shell command, so `./spawn n "exit 3"` runs `sh -c "exit 3"`. Use `execlp`. If `exec` fails, print the error and `_exit(127)`.
3. In the parent, print both PIDs, then call `waitpid` and report whether the child **exited** (with what status) or was **killed by a signal** (which one). The macros are `WIFEXITED`, `WEXITSTATUS`, `WIFSIGNALED` and `WTERMSIG` (`wait(2)`).
4. If the first argument starts with `z`, the parent must **not** call `waitpid`. It sleeps for 4 seconds, then exits.

**Then test:**

1. `./spawn` and `strace -f -e trace=clone,execve,wait4 ./spawn`. Find the `clone`, the `execve`, the `wait4` and the `SIGCHLD`.
2. `./spawn z &` and, within 4 seconds, `ps -o pid,ppid,stat,comm --ppid $!`. What state is the child in?
3. `./spawn n "kill -9 \$\$"` and `./spawn n "exit 3"`. What does the parent print?
4. In the `strace` output, why do you see several `execve` calls with errors before the one that works?

<details>
<summary>Solution (try first)</summary>

```c
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    int skip_wait = argc > 1 && argv[1][0] == 'z';

    pid_t pid = fork();
    if (pid == -1) {
        perror("fork");
        return 1;
    }
    if (pid == 0) {
        /* child: replace ourselves with another program */
        if (argc > 2)
            execlp("sh", "sh", "-c", argv[2], (char *)NULL);
        else
            execlp("echo", "echo", "hello from the child", (char *)NULL);
        perror("exec");
        _exit(127);
    }

    printf("parent %d made child %d\n", getpid(), pid);
    fflush(stdout);

    if (skip_wait) {
        sleep(4);              /* never call wait: the child stays a zombie */
        return 0;
    }

    int st;
    if (waitpid(pid, &st, 0) == -1) {
        perror("waitpid");
        return 1;
    }
    if (WIFEXITED(st))
        printf("child exited with status %d\n", WEXITSTATUS(st));
    else if (WIFSIGNALED(st))
        printf("child was killed by signal %d\n", WTERMSIG(st));
    return 0;
}
```

```bash
gcc -Wall -Wextra -o spawn spawn.c
./spawn
strace -f -qq -e trace=clone,clone3,execve,wait4 ./spawn
./spawn z & sleep 1; ps -o pid,ppid,stat,comm --ppid $!; wait
./spawn n "kill -9 \$\$"
./spawn n "exit 3"
```

**[RAN]** (compiled with no warnings):

```
parent 2950 made child 2951
hello from the child
child exited with status 0
```

`strace` (lines cut at 110 characters):

```
execve("./spawn", ["./spawn"], 0x7ffdc5edc3c0 /* 17 vars */) = 0
clone(child_stack=NULL, flags=CLONE_CHILD_CLEARTID|CLONE_CHILD_SETTID|SIGCHLD, child_tidptr=0x72d1a8e7ba10) = 
[pid  2957] execve("/usr/local/sbin/echo", ["echo", "hello from the child"], 0x7ffebfd40ef8 /* 17 vars */) = -
[pid  2957] execve("/usr/local/bin/echo", ["echo", "hello from the child"], 0x7ffebfd40ef8 /* 17 vars */) = -1
[pid  2957] execve("/usr/sbin/echo", ["echo", "hello from the child"], 0x7ffebfd40ef8 /* 17 vars */) = -1 ENOE
[pid  2957] execve("/usr/bin/echo", ["echo", "hello from the child"], 0x7ffebfd40ef8 /* 17 vars */ <unfinished
[pid  2956] wait4(2957,  <unfinished ...>
[pid  2957] <... execve resumed>)       = 0
hello from the child
<... wait4 resumed>[{WIFEXITED(s) && WEXITSTATUS(s) == 0}], 0, NULL) = 2957
--- SIGCHLD {si_signo=SIGCHLD, si_code=CLD_EXITED, si_pid=2957, si_uid=1000, si_status=0, si_utime=0, si_stime
child exited with status 0
```

(`strace` mixes the output of both processes, so the "parent ... made child" line appears between the lines. I trimmed `parent 2956 made child 2957` from this listing.)

The zombie, the killed child and the exit status:

```
parent 2958 made child 2960
hello from the child
    PID    PPID STAT COMMAND
   2960    2958 Z    echo
parent 2962 made child 2963
child was killed by signal 9
parent 2964 made child 2965
child exited with status 3
```

**Answers.**

1. `clone` with `SIGCHLD` is the fork. `execve` runs `echo`. `wait4` blocks until the child ends, and `SIGCHLD` arrives.
2. The child is `Z`: a zombie. It already printed its message and ended. The parent sleeps, so no one collected it. The command name `echo` shows what program the child had become.
3. Killed by signal 9 in the first case; exited with status 3 in the second. The parent can tell a normal exit from a signal death, which is what a shell's `$?` does with its "128 + N" rule.
4. `execlp` searches each folder of `PATH` in turn: the C library calls `execve` with `/usr/local/sbin/echo`, `/usr/local/bin/echo`, `/usr/sbin/echo`, and finally `/usr/bin/echo`. The first ones fail with an error (`ENOENT`, no such file), and the last one works. The kernel's `execve` takes a full path; the search is done by the library.

</details>

---

## 13. Sources and what I checked

**Checked by running** on the VM: every output marked **[RAN]**. The exercise program compiled with `-Wall -Wextra` and no warnings, and every run printed what is shown. Labs 5 and 6 were re-run in the exact form shown. Lab 4's `SIGINT` detour is described in the lab.

**Checked on man7.org** (fetched pages, paraphrased here):

- [fork(2)](https://man7.org/linux/man-pages/man2/fork.2.html): own PID; single thread; copy-on-write.
- [execve(2)](https://man7.org/linux/man-pages/man2/execve.2.html): replaces the program, keeps the PID; does not return on success.
- [clone(2)](https://man7.org/linux/man-pages/man2/clone.2.html): flags for sharing and for namespaces. The fetch cut the text off partway, so the `CLONE_VM` entry comes from a summary, not verbatim text.
- [signal(7)](https://man7.org/linux/man-pages/man7/signal.7.html): `SIGKILL` and `SIGSTOP` cannot be caught, blocked or ignored; default actions; x86 numbers.
- [wait(2)](https://man7.org/linux/man-pages/man2/wait.2.html): zombies; adoption by init or a subreaper.
- [pthreads(7)](https://man7.org/linux/man-pages/man7/pthreads.7.html): NPTL, one-to-one on `clone`; threads of a process share a PID.
- [sched(7)](https://man7.org/linux/man-pages/man7/sched.7.html): policies; nice factor of about 1.25 per step; it still names CFS as the default and does not mention EEVDF.
- [credentials(7)](https://man7.org/linux/man-pages/man7/credentials.7.html): PID, PPID, process groups, sessions. It does not define TGID; `clone(2)` and `proc_pid_status(5)` do.
- [pid_namespaces(7)](https://man7.org/linux/man-pages/man7/pid_namespaces.7.html): PID 1 in a namespace; signal rule; what happens when it ends (the kernel kills the rest of the namespace).
- [proc_pid_status(5)](https://man7.org/linux/man-pages/man5/proc_pid_status.5.html) and [proc_loadavg(5)](https://man7.org/linux/man-pages/man5/proc_loadavg.5.html).

**Checked in kernel documentation:**

- [EEVDF scheduler](https://docs.kernel.org/scheduler/sched-eevdf.html): the successor to CFS; the kernel began the transition in 6.6. It does not state one version for a full replacement.
- [CFS scheduler design](https://docs.kernel.org/scheduler/sched-design-CFS.html): ideal multi-tasking CPU, virtual runtime; says CFS is making room for EEVDF.

**Not verified, so treat as background:**

- The kernel's per-process record and what it holds (I did not open the source).
- `D` state meaning "usually disk", and that a `D` process ignores `SIGKILL` until its wait ends.
- That a zombie flood can exhaust PIDs.
- The claims about the cost of `fork` on a large process, and about Windows `CreateProcess`.
- That the debugfs names (`PLACE_LAG`, `RUN_TO_PARITY`, `base_slice_ns`) are EEVDF settings.
- The kernel weight table behind nice 19 (the measurement matches the man page's 1.25 factor, but I did not read the table).
- Why `SIGINT` could not be trapped in Lab 4's first attempt.
- That orphans on a desktop session go to a per-user systemd.
- What Docker does about PID 1 and orphan reaping.
- Whether the scheduler moves processes between CPUs as described (the VM had one CPU).

*Next: [Module 4: Memory](04-memory.md).*
