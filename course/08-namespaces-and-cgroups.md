# Module 8: Namespaces and cgroups

*About 140 minutes with the labs. Needs: the Ubuntu 24.04 VM. Builds on modules [1](01-what-a-kernel-is.md) to [7](07-networking.md).*

**Learning goals:**

- explain what a container really is, in one sentence, without saying "lightweight VM"
- name the eight kinds of namespace and say what each one hides
- create namespaces by hand with `unshare`, and enter one with `nsenter`
- explain why PID 1 is special inside a PID namespace
- explain what a cgroup is, and read and write the cgroup v2 files
- limit memory, processes and CPU for a group of processes, and read what happened when the limit was hit
- look at a running minibox container from the outside and list which isolation it uses and which it does not

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64. Labs 1 to 14 used the throwaway VM, Lab 15 the minibox VM. Process IDs, inode numbers inside `[...]` and addresses change on every run.

**Safety labels.** Labs 1 and 8 only read (**Safe**). Labs 2 to 7 use `sudo unshare`: the new namespaces vanish when the command ends, but Lab 4's second half mounts a filesystem so that the **host** sees it, briefly. Labs 9 to 14 **change the system temporarily**: they create folders under `/sys/fs/cgroup`, run a process that gets killed for using too much memory, and run a loop that burns CPU for a few seconds. All are removed at the end of each lab. Run them in a VM, not on a machine that matters.

---

## 1. The problem

One kernel serves many programs (module 1). Without extra rules, every program on the machine:

1. **sees everything**: all processes, all mounts, all network interfaces, the hostname
2. **can use everything**: all the memory, every CPU second, any number of processes

Running many independent workloads on one machine (a web server for one customer, a database for another) runs into both problems. A VM solves it by giving each workload its own kernel (module 1), at the price of memory and boot time. Linux has a lighter answer with two separate tools:

- **Namespaces** change **what a process can see.**
- **Control groups (cgroups)** change **how much a process can use.**

A third question, **what a process is allowed to do**, is for module 9 (capabilities and seccomp). A **container** is just an ordinary process that has been put inside all three, plus its own root filesystem (module 5). There is no "container" object in the kernel. Nothing in the next sections is a trick of Docker. It is all kernel features, and minibox uses them directly.

---

## 2. Namespaces: what a process can see

`namespaces(7)` says a namespace wraps a global system resource in an abstraction, so that it appears to the processes inside as their own isolated private copy. Changes made inside are visible to the others in the same namespace, and invisible outside it.

There are eight kinds. The table is from `namespaces(7)` (the clone flag is the name used when creating one, section "How a namespace is created"):

| Namespace | Flag | What it isolates | Seen in |
|---|---|---|---|
| **Mount** | `CLONE_NEWNS` | the list of mounts | module 5 |
| **PID** | `CLONE_NEWPID` | process IDs | module 3, below |
| **Network** | `CLONE_NEWNET` | interfaces, IP stacks, routing tables, firewall rules, ports | module 7 |
| **UTS** | `CLONE_NEWUTS` | hostname and NIS domain name | below |
| **IPC** | `CLONE_NEWIPC` | System V IPC objects and POSIX message queues | below |
| **User** | `CLONE_NEWUSER` | user and group IDs, and capabilities | below |
| **Cgroup** | `CLONE_NEWCGROUP` | the view of the cgroup tree | below |
| **Time** | `CLONE_NEWTIME` | the boot and monotonic clocks | not used here |

(`UTS` stands for "UNIX Time-sharing System", the old name of the structure that holds the hostname. That expansion is general knowledge; I did not find it in the pages I fetched.)

Every process is in exactly one namespace of each kind. The first process on the machine starts in the **initial** (host) namespaces, and its children inherit them. To see which namespaces a process is in, look at `ls -l /proc/<pid>/ns`, which has one symbolic link per kind, like `uts:[4026531838]`. The number is an identifier. **Two processes are in the same namespace if, and only if, the numbers are equal.** Lab 1 shows it.

### How a namespace is created: three system calls

- **`clone`** with a `CLONE_NEW*` flag makes a **new process** inside new namespaces. This is what minibox does (module 3).
- **`unshare`** moves the **calling** process into new namespaces. The command-line tool `unshare(1)` wraps it: "creates new namespaces ... and then runs the given program".
- **`setns`** moves the calling thread into an **existing** namespace, given a file descriptor of one of the `/proc/<pid>/ns/` links. The tool `nsenter(1)` wraps it ("executes program in the namespace(s) that are specified").

Creating most kinds needs the capability `CAP_SYS_ADMIN` (module 9). The exception is the user namespace: since Linux 3.8, no privilege is needed to create one (`namespaces(7)`, `user_namespaces(7)`).

**Lifetime.** A namespace is torn down automatically when the last process in it terminates. It can be kept alive by an open file descriptor or a bind mount of its `/proc/<pid>/ns/...` link (`namespaces(7)`). That is how `ip netns add` (module 7) keeps a network namespace with no process in it.

### The PID namespace

Inside a new PID namespace, numbering starts again. The first process there gets PID 1 and is the **init** of that namespace (`pid_namespaces(7)`). The same process also has a different PID in the parent namespace: a process has one ID in each layer. Lab 3 shows `NSpid: 1` for a process that is 6,000-something on the host. In minibox, `NSpid: 40085 1`.

Three special rules for PID 1 of a namespace, from `pid_namespaces(7)`:

1. **Signals.** Only signals for which the init process has set up a handler can be sent to it from inside its own namespace. `SIGKILL` and `SIGSTOP` sent from an **ancestor** namespace are forced through. This is why minibox's `kill_container` uses `SIGKILL` (module 3).
2. **Orphans.** Processes orphaned inside the namespace become children of its init, so init has to reap them (module 3: zombies).
3. **If init exits, the kernel kills everything in the namespace** with `SIGKILL`.

Two practical points:

- **`/proc` must be mounted again.** The page says the child should mount a new `procfs` at `/proc`; otherwise `ps` reads the host's `/proc` and shows host processes. `unshare --mount-proc` does that automatically. minibox does it in `setup_rootfs` (module 5).
- **`unshare --pid` needs `--fork`.** The caller itself does not move into the new PID namespace; only its **children** do (`pid_namespaces(7)`: `unshare` with `CLONE_NEWPID` affects "children subsequently created"). Lab 3 shows both cases.

### The mount namespace, and why propagation matters

A mount namespace gives a process its own list of mounts (module 5). A subtlety called **propagation** decides whether a mount made in one namespace also appears in another. `mount_namespaces(7)` describes the types:

- **shared**: shares events with the other members of a **peer group**, so mounts and unmounts spread between them
- **private**: events do not propagate into or out of the mount
- **slave**: receives events from a master, but sends none back

The same page says systemd remounts everything as shared at startup. So a program that creates a mount namespace and then mounts things may **leak those mounts back to the host**, unless it first makes its mounts private. The page recommends changing the propagation to slave or private for code that calls `clone` or `unshare` directly. The `unshare` tool does it by default: "making all mounts private in the new namespace". Lab 4 shows the difference. minibox does it as the first step of `setup_rootfs` (`mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL)`, module 5).

### UTS and IPC

`uts_namespaces(7)`: isolates two identifiers, the hostname and the NIS domain name (set by `sethostname`/`setdomainname`). So a container can have its own hostname without changing the host's (Lab 2). `ipc_namespaces(7)`: isolates System V IPC objects and POSIX message queues (shared-memory and queue objects that programs use to talk to each other). Lab 5 shows it.

### The user namespace

A **user namespace** gives a process its own idea of user and group IDs. The key is the **mapping**, in the file `/proc/<pid>/uid_map`: lines of three numbers (`user_namespaces(7)`): the first ID inside, the first ID it corresponds to outside, and the length of the range. For example `0 1000 1` means "the user 0 (root) inside is user 1000 outside".

Two consequences, both from the man page:

- A process that creates a user namespace starts with a **full set of capabilities inside it**, and has **none in the parent**.
- Any user can create one.

So an ordinary user can be "root" inside a namespace, without being root on the host. That is the basis of **rootless containers** (a container started by a non-root user). The cost is that a lot of kernel code that was only reachable by root becomes reachable to everyone. **Ubuntu 24.04 restricts this**, as Lab 6 shows.

**minibox does not use a user namespace.** Root in a minibox container is the **real** root of the machine (user ID 0, the same as outside), made safe only by dropping its capabilities and filtering its system calls (module 9). I show this in Lab 15 (the `user` namespace is "same" as the host's).

### The cgroup namespace

`cgroup_namespaces(7)`: it virtualizes the view of a process's cgroups, as seen in `/proc/<pid>/cgroup` (and `mountinfo`). The cgroup that the creating process is in becomes the root of the new view. The next section explains cgroups. Lab 13 shows the effect.

---

## 3. Control groups (cgroups): how much a process can use

`cgroups(7)`: "a cgroup is a collection of processes that are bound to a set of limits or parameters", set through a special filesystem. Two versions exist. **cgroups v2** is the unified one: "all available controllers are mounted against a single hierarchy". The older v1 allowed each controller its own hierarchy. This VM, like current distributions, uses v2 (Lab 8: filesystem type `cgroup2`). I only use v2. v1 is not described further because I did not test it.

### The tree of folders

The interface is a filesystem, usually mounted at `/sys/fs/cgroup`. **Folders are cgroups. Files are settings and counters.** 

- **Create** a cgroup: `mkdir` a folder (`cgroups(7)`: "created by creating a directory in the cgroup filesystem").
- **Put a process in it**: write its PID into the file `cgroup.procs`. (`cgroups(7)`: only one PID per write is recommended.)
- **Remove** a cgroup with `rmdir`. It must have no children and no processes, or the result is `Device or resource busy` (Lab 12).

### Controllers

A **controller** is the part of the kernel that controls one kind of resource. The ones that matter here (`cgroup-v2` kernel documentation):

| Controller | Files | Meaning |
|---|---|---|
| **memory** | `memory.max` | **hard limit**. If usage reaches it and cannot be reduced, the OOM killer is invoked in the cgroup (module 4). Default `max` (no limit). |
| | `memory.high` | **throttle**: going over "never invokes the OOM killer"; the cgroup is slowed down and made to reclaim. Default `max`. |
| | `memory.swap.max` | swap limit. `0` means no swapping out for this cgroup. |
| | `memory.current`, `memory.peak` | current and highest usage so far |
| | `memory.events` | counters: `max` (times usage hit the limit), `oom`, `oom_kill` (processes killed) |
| **pids** | `pids.max` | hard limit on the number of processes (default `max`) |
| | `pids.current`, `pids.peak`, `pids.events` | the count, the highest count, and how many times the limit was hit (`max`) |
| **cpu** | `cpu.max` | `"$MAX $PERIOD"`: the group may use up to `$MAX` microseconds of CPU in each `$PERIOD`. Default `max 100000`. |
| | `cpu.weight` | share compared with siblings, 1 to 10000, default 100 |
| | `cpu.stat` | `usage_usec`, and, when limited, `nr_periods`, `nr_throttled`, `throttled_usec` |
| (every cgroup) | `cgroup.procs` | the member processes |
| | `cgroup.controllers` | which controllers are available here |
| | `cgroup.subtree_control` | which controllers are **enabled for the children** (`+memory`, `-memory`) |
| | `cgroup.kill` | write `1`: **kill every process in the cgroup and its descendants** with `SIGKILL` |

(The docs say `memory.swap.max` as "anonymous memory of the cgroup will not be swapped out" at zero. The `cpu.stat` page lists `nr_throttled` and `throttled_usec` without a separate definition; I read them from Lab 11.)

**Two kinds of limit.** `memory.max` and `pids.max` and `cpu.max` are **hard**: crossing them means refusal, killing, or being paused. `cpu.weight` is **soft**: it only matters when processes compete, and a lone process may use any idle CPU. `memory.high` is a **soft** memory limit.

### Enabling controllers, and the "no internal processes" rule

A cgroup can limit its **children** only if the controller is enabled in its `cgroup.subtree_control`. And v2 has a rule (`cgroups(7)`: "processes may reside only in leaf nodes"): a cgroup that has processes of its own cannot pass controllers on to children (Lab 12 shows the refusal). The root cgroup is exempt. That is why minibox builds `minibox/` as an empty parent for the per-container folders (section 7).

### Who else uses cgroups?

**systemd** puts everything in cgroups, which is how it tracks and limits services (module 11). In Lab 8, my login shell is in `/user.slice/user-1000.slice/session-36.scope`. Docker and Kubernetes put each container (Kubernetes: each pod) in a cgroup and set the files shown here. (That last sentence is general knowledge, not tested here.)

---

## 4. Approaches and trade-offs

- **Namespaces and cgroups versus a VM** (module 1). Containers share one kernel: start in milliseconds, use almost no extra memory, but **a kernel bug is shared**. The isolation is weaker than a hypervisor's. A VM is a stronger boundary at higher cost. Many cloud providers run containers **inside** VMs for that reason (general knowledge; not tested).
- **Hard versus soft limits.** A hard memory limit protects neighbours but kills the victim (Lab 9). A soft one (`memory.high`) slows the group down instead. For CPU, `cpu.max` caps a group even if the machine is idle (Lab 11), while `cpu.weight` shares fairly only under contention. Capping wastes idle CPU; sharing allows noisy neighbours when there is no contention.
- **Rootless (user namespaces) versus real root.** A user namespace removes the need for root to run containers, which is a big security gain, but it enlarges the part of the kernel an attacker can reach. Ubuntu 24.04 responds with an AppArmor restriction (Lab 6). minibox chooses real root plus dropped capabilities and a seccomp filter, which is simple but leans entirely on those two later layers (module 9).
- **A cgroup per container versus one for the whole runtime.** Per container allows separate limits and accounting, and makes "kill all of this container" one write (`cgroup.kill`).
- **cgroup v1 versus v2.** v2 has one hierarchy and a single consistent set of rules, and is what new tools expect. v1 is still found on old systems. I did not test v1.

---

## 5. Diagrams

### Namespaces: one process, eight memberships

![Diagram: the eight namespaces of the host and which ones a minibox container gets of its own.](images/d8_1.png)

### The cgroup tree in Lab 9 to 13 (and minibox's)

![Diagram: the cgroup tree under /sys/fs/cgroup with the lab group and the minibox group, one folder per container.](images/d8_2.png)

### What a container is

![Diagram: a container is an ordinary process with namespaces, cgroups, a root filesystem, capabilities and seccomp, all enforced by one shared kernel.](images/d8_3.png)

---

## 6. Hands-on labs

Labs 1 to 14 ran on the throwaway VM (1 CPU, 1 GB, no swap); Lab 15 on the minibox VM.

### Lab 1: Which namespaces am I in?

*Safe.*

```bash
ls -l /proc/self/ns | awk 'NR>1{print $9,$10,$11}'
sudo lsns | head -12
```

**[RAN]**

```
cgroup -> cgroup:[4026531835]
ipc -> ipc:[4026531839]
mnt -> mnt:[4026531841]
net -> net:[4026531840]
pid -> pid:[4026531836]
pid_for_children -> pid:[4026531836]
time -> time:[4026531834]
time_for_children -> time:[4026531834]
user -> user:[4026531837]
uts -> uts:[4026531838]
        NS TYPE   NPROCS   PID USER             COMMAND
4026531834 time      102     1 root             /sbin/init
4026531835 cgroup    102     1 root             /sbin/init
4026531836 pid       102     1 root             /sbin/init
4026531837 user      102     1 root             /sbin/init
4026531838 uts        97     1 root             /sbin/init
4026531839 ipc       102     1 root             /sbin/init
4026531840 net       102     1 root             /sbin/init
4026531841 mnt        94     1 root             /sbin/init
4026532187 mnt         1   353 root             ├─/usr/lib/systemd/systemd-udevd
4026532188 uts         1   353 root             ├─/usr/lib/systemd/systemd-udevd
4026532199 mnt         1   512 systemd-resolve  ├─/usr/lib/systemd/systemd-resolved
```

**How to read it.**

- Ten links: eight namespaces, plus `pid_for_children` and `time_for_children` (the namespace that **new children** will get: for these two kinds, it can differ from the process's own, because a process can never change its own PID namespace; that is why `unshare --pid` needs a fork, Lab 3).
- `lsns` lists namespaces. The first eight lines are the **host's own**: about 100 processes all share them, with PID 1 (`systemd`, shown as `/sbin/init`) as the first member. The numbers `4026531834` to `4026531841` are the host's. Note that they are consecutive, which is how the kernel numbers the initial ones.
- The last lines are **extra namespaces** that systemd created for single services: `systemd-udevd` has its own mount and UTS namespaces, and `systemd-resolved` its own mount namespace. **Namespaces are not only for containers**: systemd uses them to sandbox ordinary services. (I did not check why for these two services.)

### Lab 2: UTS: a private hostname

*Needs sudo. Changes nothing outside the command.*

```bash
echo "host before: $(hostname)"
sudo unshare --uts bash -c 'hostname boxed; echo inside: $(hostname); readlink /proc/self/ns/uts'
echo "host after:  $(hostname)  (host uts ns: $(readlink /proc/self/ns/uts))"
```

**[RAN]**

```
host before: course-lab
inside: boxed
uts:[4026532206]
host after:  course-lab  (host uts ns: uts:[4026531838])
```

**How to read it.** `unshare --uts` runs `bash` in a new UTS namespace (the number `...2206` is not the host's `...1838`). Inside, `hostname boxed` changes the name. Outside, it is untouched. Without the namespace, the same command would rename the machine.

### Lab 3: PID: process 1 in a new world

*Needs sudo.*

```bash
echo "--- without --fork:"
sudo unshare --pid bash -c 'echo bash sees itself as $$'
echo "--- with --fork and a fresh /proc:"
sudo unshare --pid --fork --mount-proc bash -c 'echo my pid: $$; ps -e -o pid,ppid,comm; grep NSpid /proc/self/status'
```

**[RAN]**

```
--- without --fork:
bash sees itself as 6706
--- with --fork and a fresh /proc:
my pid: 1
    PID    PPID COMMAND
      1       0 bash
      2       1 ps
NSpid:	1
```

**How to read it.**

- **Without `--fork`**, `bash` is PID 6706: it is still in the old PID namespace. `unshare` only moved its **future children** into the new one, as `pid_namespaces(7)` says.
- **With `--fork`**, `unshare` forks a child that becomes the first process of the new namespace: **PID 1**, parent 0 (meaning "outside this namespace"). `ps` is PID 2. And **only two processes exist**: the host's hundred are invisible. This works because `--mount-proc` mounted a fresh `/proc` (it also creates a new mount namespace, per `unshare(1)`). Without it, `ps` would read the host's `/proc`.
- `NSpid: 1` shows one ID per level. On the host side, the same process would have another number (minibox's `NSpid: 40085 1` in Lab 15 shows two numbers).

### Lab 4: Mount: private versus leaking

*Needs sudo. The second half makes a mount visible on the host for a moment; it is unmounted afterwards.*

```bash
echo "root propagation on the host: $(findmnt -n -o PROPAGATION /)"
sudo mkdir -p /tmp/leak
echo "--- default unshare --mount:"
sudo unshare --mount bash -c 'mount -t tmpfs tmpfs /tmp/leak; echo -n "inside: "; findmnt -n -o FSTYPE /tmp/leak'
echo "host sees: [$(findmnt -n -o FSTYPE /tmp/leak)]"
echo "--- unshare --mount --propagation unchanged:"
sudo unshare --mount --propagation unchanged bash -c 'mount -t tmpfs tmpfs /tmp/leak; echo -n "inside: "; findmnt -n -o FSTYPE /tmp/leak'
echo "host sees: [$(findmnt -n -o FSTYPE /tmp/leak)]"
sudo umount /tmp/leak; echo "host after umount: [$(findmnt -n -o FSTYPE /tmp/leak)]"
```

**[RAN]**

```
root propagation on the host: shared
--- default unshare --mount:
inside: tmpfs
host sees: []
--- unshare --mount --propagation unchanged:
inside: tmpfs
host sees: [tmpfs]
host after umount: []
```

**How to read it.**

- On the host, `/` is **shared**, as `mount_namespaces(7)` said it would be on systemd systems.
- With the default (`unshare` makes the new namespace's mounts private), the tmpfs mounted inside is **invisible** to the host.
- With `--propagation unchanged` (keep the shared setting), the same command's mount **appeared on the host**. That is the leak the man page warns about. I removed it with `umount`.
- This is why minibox's first `setup_rootfs` step is `MS_REC | MS_PRIVATE` on `/`: without it, the container's mounts (`/proc`, `/dev`, the bind mounts of module 5) could appear on the host.
- The empty folder `/tmp/leak` is left behind (my tooling refused my own `rmdir`; delete it with `sudo rmdir /tmp/leak`). It is empty and harmless.

### Lab 5: Network and IPC

*Needs sudo.*

```bash
sudo unshare --net bash -c 'ip -br link; echo "routes: $(ip route | wc -l)"'
ipcmk -Q > /dev/null; echo "host message queues: $(ipcs -q | grep -c ^0x)"
sudo unshare --ipc bash -c 'echo "inside message queues: $(ipcs -q | grep -c ^0x)"'
ipcrm --all=msg; echo "host queues now: $(ipcs -q | grep -c ^0x)"
```

**[RAN]**

```
lo               DOWN           00:00:00:00:00:00 <LOOPBACK> 
routes: 0
host message queues: 1
inside message queues: 0
host queues now: 0
```

**How to read it.** A new network namespace has **only a loopback interface, and it is down**, with no routes: an empty network (as in module 7, and it matches minibox without `--net`). `ipcmk -Q` created one System V message queue on the host. Inside a new IPC namespace there are **zero**: it is invisible. I removed the queue.

### Lab 6: User namespaces (and a surprise on Ubuntu 24.04)

*Needs no sudo for the first part. Safe.*

```bash
id -u
unshare --user --map-root-user bash -c 'id'            # asks to map me to root inside
unshare --user bash -c 'id; wc -l < /proc/self/uid_map; grep CapEff /proc/self/status'
sudo dmesg | grep -i -E "apparmor.*userns|userns_create" | tail -2 | cut -c1-200
sudo unshare --user --map-root-user bash -c 'id; cat /proc/self/uid_map; grep -E "CapEff|CapBnd" /proc/self/status'
sysctl kernel.apparmor_restrict_unprivileged_userns kernel.unprivileged_userns_clone; cat /proc/sys/user/max_user_namespaces
```

**[RAN]**

```
1000
unshare: write failed /proc/self/uid_map: Operation not permitted
uid=65534(nobody) gid=65534(nogroup) groups=65534(nogroup)
0
CapEff:	0000000000000000
[ 2527.033715] audit: type=1400 audit(1798132430.260:122): apparmor="DENIED" operation="capable" class="cap" profile="unprivileged_userns" pid=6063 comm="unshare" capability=21  capname="sys_admin"
[ 2536.947715] audit: type=1400 audit(1798132440.175:123): apparmor="AUDIT" operation="userns_create" class="namespace" info="Userns create - transitioning profile" profile="unconfined" pid=6121 comm=
uid=0(root) gid=0(root) groups=0(root)
         0          0          1
CapEff:	000001ffffffffff
CapBnd:	000001ffffffffff
kernel.apparmor_restrict_unprivileged_userns = 1
kernel.unprivileged_userns_clone = 1
3500
```

(The last line, `3500`, is the content of `max_user_namespaces`. The lines with `[ ... ]` timestamps come from the kernel's log.)

**How to read it.**

- **The attempt failed for a normal user.** `unshare --user --map-root-user` could create the namespace, but **writing the ID map was refused** (`Operation not permitted`). On many distributions this works. On Ubuntu 24.04, it does not by default.
- **What the log shows.** The kernel log has an AppArmor `DENIED` entry for the program `unshare`, profile `unprivileged_userns`, capability `sys_admin`. A second entry says `userns_create` with "transitioning profile". My reading: when an unconfined program creates a user namespace, AppArmor moves it into a restricted profile named `unprivileged_userns`, and that profile does not allow `CAP_SYS_ADMIN` inside the namespace. That fits the sysctl `kernel.apparmor_restrict_unprivileged_userns = 1`. **I did not prove it** by switching the sysctl to 0 (it is a security setting; I left it alone), and I did not match the log line's timestamp to the exact failing run.
- **A user namespace with no map**: the process becomes `nobody` (65534, the "overflow" ID shown when an ID has no mapping), with **no capabilities** (`CapEff` all zero). Useless on its own.
- **As real root** (`sudo`), `--map-root-user` works: root maps to the host's root (`0 0 1`: inside 0 = outside 0, for a range of 1 ID), with every capability inside the namespace. Note that this proves little: I was root already.
- `max_user_namespaces` is a limit on how many user namespaces can exist (3500 here; I did not look up what it is derived from).
- Consequence for the course: minibox runs as root and does not use a user namespace, so it is unaffected. A tool that uses rootless containers on Ubuntu 24.04 needs an AppArmor profile allowing it. (I know that from the pattern above; I did not test a rootless tool.)

### Lab 7: Enter a namespace that already exists

*Needs sudo.*

```bash
sudo unshare --uts --fork bash -c 'hostname vault; sleep 6' &
sleep 1
P=$(pgrep -n -f "sleep 6")
echo "target pid=$P, its uts namespace: $(sudo readlink /proc/$P/ns/uts)"
echo "enter it: hostname=$(sudo nsenter -t $P --uts hostname)"
echo "outside:  hostname=$(hostname)"
wait
```

**[RAN]**

```
target pid=6733, its uts namespace: uts:[4026532206]
enter it: hostname=vault
outside:  hostname=course-lab
```

**How to read it.** `nsenter -t <pid> --uts` ran `hostname` **inside the target's UTS namespace**, and it printed `vault`, the name that the other process had set. Outside, the name is still `course-lab`. This is `setns`: a process joins an existing namespace. It is how `docker exec` works (general knowledge; I did not test Docker): enter the namespaces of the container's main process. Lab 15 uses it on minibox.

### Lab 8: The cgroup tree

*Safe.*

```bash
findmnt -o TARGET,FSTYPE,OPTIONS /sys/fs/cgroup | cut -c1-110
cat /sys/fs/cgroup/cgroup.controllers
cat /proc/self/cgroup
cat /sys/fs/cgroup/cgroup.subtree_control
ls /sys/fs/cgroup | head -30 | tr '\n' ' '; echo
systemd-cgls --no-pager | head -10
```

**[RAN]**

```
TARGET         FSTYPE  OPTIONS
/sys/fs/cgroup cgroup2 rw,nosuid,nodev,noexec,relatime,nsdelegate,memory_recursiveprot
cpuset cpu io memory hugetlb pids rdma misc
0::/user.slice/user-1000.slice/session-36.scope
cpu memory pids
cgroup.controllers cgroup.max.depth cgroup.max.descendants cgroup.pressure cgroup.procs cgroup.stat cgroup.subtree_control cgroup.threads cpu.pressure cpu.stat cpu.stat.local cpuset.cpus.effective cpuset.cpus.isolated cpuset.mems.effective dev-hugepages.mount dev-mqueue.mount init.scope io.cost.model io.cost.qos io.pressure io.prio.class io.stat memory.numa_stat memory.pressure memory.reclaim memory.stat memory.zswap.writeback misc.capacity misc.current proc-sys-fs-binfmt_misc.mount
CGroup /:
-.slice
├─user.slice
│ └─user-1000.slice
│   ├─user@1000.service …
│   │ └─init.scope
│   │   ├─995 /usr/lib/systemd/systemd --user
```

(`systemd-cgls` output cut to the first lines.)

**How to read it.**

- The filesystem type is `cgroup2`: version 2.
- `cgroup.controllers` of the root says which controllers the kernel offers: `cpuset cpu io memory hugetlb pids rdma misc`. `cgroup.subtree_control` says which of them are **switched on for children**: only `cpu memory pids`, which systemd enabled.
- `/proc/self/cgroup` is `0::/user.slice/...`: the `0::` prefix is how v2 is printed (one hierarchy); the path is my own cgroup. My ssh session is a systemd **scope** (a group of processes started externally), inside `user-1000.slice` (the slice for my user), inside `user.slice`.
- The folders in the root, such as `init.scope` and the `.mount` entries, are systemd's. **Every process on a systemd machine is already in a cgroup.**

### Lab 9: A memory limit

*Needs sudo. **Changes the system temporarily**: creates `/sys/fs/cgroup/lab`. The process that goes over the limit is killed.*

```bash
sudo bash -c '
CG=/sys/fs/cgroup/lab
mkdir $CG; ls $CG | tr "\n" " "; echo
echo "controllers available: $(cat $CG/cgroup.controllers)"; echo "procs: [$(cat $CG/cgroup.procs)]"
echo 100M > $CG/memory.max
echo "memory.max=$(cat $CG/memory.max) swap.max=$(cat $CG/memory.swap.max) high=$(cat $CG/memory.high)"
( echo $BASHPID > $CG/cgroup.procs
  echo "in cgroup: $(cat /proc/self/cgroup)"
  python3 -c "x=b\"a\"*(300*1024*1024); print(\"survived\")"
  echo "exit=$?" )
echo "events: $(tr "\n" " " < $CG/memory.events)"; echo "peak=$(cat $CG/memory.peak) bytes"
dmesg | grep -E "oom-kill.*lab|Memory cgroup out of memory" | tail -2 | cut -c1-170'
```

**[RAN]** (the cgroup stays for Labs 10 to 12; the `sudo bash -c` wrapper is how I ran it, as root)

```
cgroup.controllers cgroup.events cgroup.freeze cgroup.kill cgroup.max.depth cgroup.max.descendants cgroup.pressure cgroup.procs cgroup.stat cgroup.subtree_control cgroup.threads cgroup.type cpu.idle cpu.max cpu.max.burst cpu.pressure cpu.stat cpu.stat.local cpu.uclamp.max cpu.uclamp.min cpu.weight cpu.weight.nice io.pressure memory.current memory.events memory.events.local memory.high memory.low memory.max memory.min memory.numa_stat memory.oom.group memory.peak memory.pressure memory.reclaim memory.stat memory.swap.current memory.swap.events memory.swap.high memory.swap.max memory.swap.peak memory.zswap.current memory.zswap.max memory.zswap.writeback pids.current pids.events pids.max pids.peak
controllers available: cpu memory pids
procs: []
memory.max=104857600 swap.max=max high=max
in cgroup: 0::/lab
bash: line 6:  6212 Killed                  python3 -c "x=b\"a\"*(300*1024*1024); print(\"survived\")"
exit=137
events: low 0 high 0 max 35 oom 1 oom_kill 1 oom_group_kill 0 
peak=104857600 bytes
[ 2563.382706] oom-kill:constraint=CONSTRAINT_MEMCG,nodemask=(null),cpuset=/,mems_allowed=0,oom_memcg=/lab,task_memcg=/lab,task=python3,pid=6212,uid=0
[ 2563.382841] Memory cgroup out of memory: Killed process 6212 (python3) total-vm:325556kB, anon-rss:101888kB, file-rss:6400kB, shmem-rss:0kB, UID:0 pgtables:268kB oom_s
```

**How to read it.**

- **One `mkdir` made a cgroup**, and the kernel filled it with about 50 files. Its `cgroup.controllers` is `cpu memory pids` (what the parent enabled for its children). `cgroup.procs` is empty.
- I set `memory.max` to 100 MiB (104,857,600 bytes). The default for `memory.swap.max` is `max`, but this VM has no swap anyway.
- The test program tries to create a 300 MiB string, and **was killed**: `Killed`, **exit 137** (128 + 9, module 3). The program never printed `survived`.
- `memory.events`: `max 35` (the limit was hit 35 times while the kernel tried to make room), `oom 1`, `oom_kill 1`. `memory.peak` is exactly 104,857,600: the cgroup reached its ceiling and no further.
- The kernel log shows `CONSTRAINT_MEMCG` and `oom_memcg=/lab`: the **cgroup's** OOM killer ran, not the global one of module 4 (which says `CONSTRAINT_NONE`). Killed process: anon-rss 101,888 kB, just under 100 MiB. **Only the program inside the cgroup died.** The rest of the VM was unaffected.
- That is the same mechanism as minibox's `--mem 50M` test in module 4.

### Lab 10: A limit on the number of processes

*Needs sudo. Changes the system temporarily (the `lab` cgroup from Lab 9).*

```bash
CG=/sys/fs/cgroup/lab
echo 5 | sudo tee $CG/pids.max
sudo bash -c '
  CG=/sys/fs/cgroup/lab
  ( echo $BASHPID > $CG/cgroup.procs
    for i in 1 2 3 4 5 6 7 8; do sleep 20 & done
    wait ) 2> /tmp/pids.err &
  sleep 2
  echo "processes in the cgroup: $(wc -l < $CG/cgroup.procs)  pids.current=$(cat $CG/pids.current)  pids.max=$(cat $CG/pids.max)  pids.peak=$(cat $CG/pids.peak)"
  echo "pids.events: $(tr "\n" " " < $CG/pids.events)"
  echo "errors seen by the shell:"; sort /tmp/pids.err | uniq -c | cut -c1-90
  echo 1 > $CG/cgroup.kill; sleep 1; echo "left after cgroup.kill: $(wc -l < $CG/cgroup.procs)"; rm -f /tmp/pids.err'
```

**[RAN]** (as a root script, as in Lab 9; the line `Killed ... ( echo $BASHPID ...` that bash printed when `cgroup.kill` killed the subshell is cut)

```
processes in the cgroup: 5  pids.current=5  pids.max=5  pids.peak=5
pids.events: max 2 
errors seen by the shell:
      2 bash: fork: retry: Resource temporarily unavailable
left after cgroup.kill: 0
```

**How to read it.**

- I asked for 8 background `sleep` processes. The cgroup held only **5 processes**, and `bash` complained `fork: retry: Resource temporarily unavailable`. That text is the error code `EAGAIN` from `fork`: "try again later". The kernel refused to create the sixth process.
- `pids.peak` is 5 (the ceiling), `pids.events` says `max 2`: the limit was hit twice. I did not work out why two and not three (bash retries the failing `fork` itself, so the count need not equal the number of `sleep`s I asked for).
- **The limit counts the shell itself**, not only the `sleep` programs: I did not print the five PIDs, but the subshell had to be one of them (my reading). The shell counts too when picking a limit.
- This is the defence against a **fork bomb** (a program that creates processes without end until the machine freezes). With `pids.max`, the bomb stops at the limit and the rest of the machine continues. I did **not** run a real fork bomb.
- **`cgroup.kill`**: writing `1` killed every process in the cgroup at once, **including the subshell** (bash printed `Killed`). Afterwards `cgroup.procs` was empty. minibox's `cgroup_cleanup` uses it.

### Lab 11: A CPU limit

*Needs sudo. Changes the system temporarily. Burns CPU for about 10 seconds.*

```bash
sudo bash -c '
CG=/sys/fs/cgroup/lab
echo max > $CG/pids.max; echo 100M > $CG/memory.max
echo "20000 100000" > $CG/cpu.max; echo "cpu.max=$(cat $CG/cpu.max)"
( echo $BASHPID > $CG/cgroup.procs; exec bash -c "while :; do :; done" ) &
sleep 1; A=$(awk "/usage_usec/{print \$2}" $CG/cpu.stat); sleep 5; B=$(awk "/usage_usec/{print \$2}" $CG/cpu.stat)
echo "cpu used in 5 s of wall time: $(( (B-A)/1000 )) ms  (a 20% limit allows about 1000 ms)"
grep -E "nr_periods|nr_throttled|throttled_usec" $CG/cpu.stat | tr "\n" " "; echo
echo "--- the same loop with no limit, 1 CPU:"
echo max > $CG/cpu.max; sleep 1; A=$(awk "/usage_usec/{print \$2}" $CG/cpu.stat); sleep 3; B=$(awk "/usage_usec/{print \$2}" $CG/cpu.stat)
echo "cpu used in 3 s: $(( (B-A)/1000 )) ms"
echo 1 > $CG/cgroup.kill; sleep 1; wait 2>/dev/null'
```

**[RAN]** (bash also printed one `Killed` line for the loop when `cgroup.kill` ended it; cut here)

```
cpu.max=20000 100000
cpu used in 5 s of wall time: 999 ms  (a 20% limit allows about 1000 ms)
nr_periods 60 nr_throttled 60 throttled_usec 4720659 
--- the same loop with no limit, 1 CPU:
cpu used in 3 s: 2999 ms
```

**How to read it.**

- `cpu.max` is `20000 100000`: **20,000 microseconds of CPU per 100,000-microsecond period**, so 20% of one CPU.
- An endless loop would use 100% of the VM's one CPU. In 5 seconds of wall time, the cgroup got **999 ms** of CPU: 20%. The loop ran 20 ms of every 100 ms, then was **throttled** (paused) until the next period.
- `cpu.stat`: **60 periods, all 60 throttled**, with a total of 4.7 seconds spent waiting. These counters are cumulative over the cgroup's life, so they include the second I waited before reading. All periods were throttled because the loop never wanted less than its allowance.
- Without the limit (`max`), the loop used **2,999 ms in 3 seconds**: the whole CPU.
- Docker's `--cpus=0.2` is, as far as I know, a `cpu.max` setting too (general knowledge; not tested). minibox's `--cpu 50` writes `50000 100000`, as Lab 15 shows.

### Lab 12: The rules: busy cgroups, and no internal processes

*Needs sudo. Changes the system temporarily (the `lab` cgroup).*

```bash
sudo bash -c '
CG=/sys/fs/cgroup/lab
mkdir $CG
sleep 60 & P=$!; echo $P > $CG/cgroup.procs
echo "rmdir with a process inside:"; rmdir $CG
echo "subtree_control before: [$(cat $CG/cgroup.subtree_control)]"
echo +memory > $CG/cgroup.subtree_control; echo "exit status of the write: $?"
echo "subtree_control after:  [$(cat $CG/cgroup.subtree_control)]"
mkdir $CG/c1; echo "memory files in a child: $(ls $CG/c1 | grep ^memory | tr "\n" " ")"
echo $P > $CG/c1/cgroup.procs; echo "lab procs: [$(cat $CG/cgroup.procs)]  c1 procs: [$(cat $CG/c1/cgroup.procs)]"
echo +memory > $CG/cgroup.subtree_control; echo "exit status of the write: $?"
echo "subtree_control now: [$(cat $CG/cgroup.subtree_control)]"
mkdir $CG/c2; echo "memory files in a new child: $(ls $CG/c2 | grep -c ^memory)"
kill $P; wait $P 2>/dev/null; sleep 1; rmdir $CG/c1 $CG/c2 $CG && echo removed'
```

(This block creates the cgroup itself, so it runs without Labs 9 to 11. If `lab` already exists from them, remove it first or skip the `mkdir`: an empty `rmdir /sys/fs/cgroup/lab` works once its processes are gone.)

**[RAN]**

```
rmdir with a process inside:
rmdir: failed to remove '/sys/fs/cgroup/lab': Device or resource busy
subtree_control before: []
exit status of the write: 1
bash: line 7: echo: write error: Device or resource busy
subtree_control after:  []
memory files in a child: memory.pressure 
lab procs: []  c1 procs: [6744]
exit status of the write: 0
subtree_control now: [memory]
memory files in a new child: 21
removed
```

**How to read it.**

- **`rmdir` on a cgroup with a process in it** fails: `Device or resource busy` (EBUSY). It has to be emptied first (move the processes or use `cgroup.kill`).
- **Enabling a controller for children while the cgroup has a process of its own is refused**: the write returns status 1 with `write error: Device or resource busy`, and `subtree_control` stays empty. That is the **no internal processes** rule from section 3, confirmed. After the process was moved into a child folder (`c1`), the same write **succeeded** (status 0).
- **Without the controller enabled**, a child folder has only **one** `memory.*` file, `memory.pressure`. **With it, 21.** So `cgroup.subtree_control` is what makes the child's `memory.max` appear: a limit cannot be set on what the parent has not delegated. This is the reason minibox writes `+cpu +memory +pids` twice (section 7).
- (An earlier run of mine hid this error message by accident: I had written `2>&1` after the redirection, which sent the error into the cgroup file instead of the screen. The block above has no such mistake.)

### Lab 13: Cgroup namespaces

*Needs sudo.*

```bash
echo "me: $(cat /proc/self/cgroup)"
sudo unshare --cgroup bash -c 'echo "inside a new cgroup ns: $(cat /proc/self/cgroup)"'
sudo mkdir /sys/fs/cgroup/lab2
sudo bash -c '
  ( echo $BASHPID > /sys/fs/cgroup/lab2/cgroup.procs
    unshare --cgroup bash -c "echo \"process in lab2, after unshare --cgroup: \$(cat /proc/self/cgroup)\""
    echo "same process, seen from the host namespace: $(cat /proc/self/cgroup)" )'
sudo rmdir /sys/fs/cgroup/lab2
```

**[RAN]** (the session number is from my login)

```
me: 0::/user.slice/user-1000.slice/session-47.scope
inside a new cgroup ns: 0::/
process in lab2, after unshare --cgroup: 0::/
same process, seen from the host namespace: 0::/lab2
```

**How to read it.** Inside a new cgroup namespace, the process sees its own cgroup as the root: `0::/`. The long path of my login session is hidden. From the host namespace, the same process shows `0::/lab2`. So a container could not learn the host's cgroup layout from `/proc/self/cgroup`. minibox does **not** use this namespace (Lab 15: `cgroup same`).

### Lab 14: Build a mini container by hand

*This is the exercise's solution, run once. Needs sudo. Changes the system temporarily.*

```bash
cat > /tmp/ex.sh <<'EOF'
#!/bin/bash
hostname boxed
echo "pid=$$ hostname=$(hostname)"
cat /proc/self/cgroup
python3 -c "x = b\"a\" * (300 * 1024 * 1024)"
echo "python exit=$?"
EOF
chmod +x /tmp/ex.sh
sudo bash -c '
CG=/sys/fs/cgroup/ex; mkdir $CG; echo 100M > $CG/memory.max; echo 10 > $CG/pids.max
bash -c "echo \$\$ > $CG/cgroup.procs; exec unshare --pid --fork --mount-proc --uts /tmp/ex.sh"
echo "host hostname: $(hostname)"; echo "events: $(tr "\n" " " < $CG/memory.events)"; echo "left in cgroup: $(wc -l < $CG/cgroup.procs)"
rmdir $CG && echo removed'
rm -f /tmp/ex.sh
```

**[RAN]**

```
pid=1 hostname=boxed
0::/ex
/tmp/ex.sh: line 5:     5 Killed                  python3 -c "x = b\"a\" * (300 * 1024 * 1024)"
python exit=137
host hostname: course-lab
events: low 0 high 0 max 35 oom 1 oom_kill 1 oom_group_kill 0 
left in cgroup: 0
removed
```

**How to read it.** About ten lines do what a container runtime does: a new PID and UTS and mount namespace (`pid=1`, hostname `boxed`, a fresh `/proc`), a cgroup with memory and process limits (`0::/ex`), and the program killed when it goes over (exit 137, `oom_kill 1`). The host is untouched (`course-lab`). What is **missing** compared with minibox: a root filesystem of its own (module 5), network (module 7), dropped capabilities and a system-call filter (module 9). The "container" here can still see and change the host's files. (My first attempt to run this with all the code inline failed from shell quoting; Python reported a `SyntaxError`, so I moved the program into a script file.)

### Lab 15: A minibox container, seen from the outside

*Needs sudo and minibox. VM only.*

```bash
cd ~/minibox
sudo ./build/minibox run --mem 50M --pids 20 --cpu 50 ./rootfs /bin/sleep 9 > /tmp/c.out 2>&1 &
sleep 3
HP=$(grep -o "pid on the host: [0-9]*" /tmp/c.out | grep -o "[0-9]*$"); echo "container pid on the host: $HP"
for n in cgroup ipc mnt net pid time user uts; do
  a=$(readlink /proc/self/ns/$n); b=$(sudo readlink /proc/$HP/ns/$n)
  [ "$a" = "$b" ] && r=same || r=DIFFERENT; printf "%-7s %s\n" $n $r
done
sudo grep NSpid /proc/$HP/status; sudo cat /proc/$HP/cgroup
CG=/sys/fs/cgroup/minibox/$HP
for f in cgroup.controllers memory.max memory.swap.max pids.max cpu.max; do printf "%-22s %s\n" $f "$(sudo cat $CG/$f)"; done
echo "parent subtree_control: $(sudo cat /sys/fs/cgroup/minibox/cgroup.subtree_control)"
echo "procs in the container cgroup: $(sudo cat $CG/cgroup.procs | tr '\n' ' ')"
sudo nsenter -t $HP -m -p ps | head -4
sudo lsns -p $HP | cut -c1-80
wait
echo "after exit: cgroup folder still there? $(ls /sys/fs/cgroup/minibox | grep -c "^$HP$")"
```

**[RAN]** (the command block above is the one I ran, with the labels `===` that I printed between steps removed to save space)

```
container pid on the host: 40085
cgroup  same
ipc     DIFFERENT
mnt     DIFFERENT
net     DIFFERENT
pid     DIFFERENT
time    same
user    same
uts     DIFFERENT
NSpid:	40085	1
0::/minibox/40085
cgroup.controllers     cpu memory pids
memory.max             52428800
memory.swap.max        0
pids.max               20
cpu.max                50000 100000
parent subtree_control: cpu memory pids
procs in the container cgroup: 40085 
PID   USER     TIME  COMMAND
    1 root      0:00 /bin/sleep 9
    2 root      0:00 ps
        NS TYPE   NPROCS   PID USER COMMAND
4026531834 time      109     1 root /usr/lib/systemd/systemd --system --deserial
4026531835 cgroup    109     1 root /usr/lib/systemd/systemd --system --deserial
4026531837 user      109     1 root /usr/lib/systemd/systemd --system --deserial
4026532209 mnt         1 40085 root /bin/sleep 9
4026532213 uts         1 40085 root /bin/sleep 9
4026532219 ipc         1 40085 root /bin/sleep 9
4026532220 pid         1 40085 root /bin/sleep 9
4026532221 net         1 40085 root /bin/sleep 9
after exit: cgroup folder still there? 0
```

**How to read it.**

- **Five namespaces differ, three are shared with the host.** `pid`, `mnt`, `net`, `uts` and `ipc` are the container's own. `cgroup`, `time` and `user` are the host's. That matches the five `CLONE_NEW*` flags in the source. **A minibox container has no user namespace**, so root inside is the machine's real root.
- `NSpid: 40085 1`: the process is **40085 on the host** and **PID 1 inside**.
- `/proc/<pid>/cgroup` says `0::/minibox/40085`: the container's cgroup is a folder named after the host PID, under `minibox`.
- The files hold exactly what the command line asked for. `--mem 50M` is `52,428,800` bytes (50 × 1024 × 1024). `memory.swap.max` is `0` (minibox always sets it). `--pids 20` is `20`. **`--cpu 50` is `50000 100000`**: 50% of a CPU, 50,000 microseconds per 100,000.
- The parent `minibox` folder has `cpu memory pids` in its `subtree_control` (the "enable for children" step), and the container's cgroup holds exactly one process: `40085`.
- **`nsenter -t 40085 -m -p ps`** (enter the container's mount and PID namespaces) shows what the container sees: `sleep` is PID 1 and `ps` is PID 2. Only two processes exist from inside, though the host has over a hundred.
- `lsns -p` lists the namespaces of that process: `mnt`, `uts`, `ipc`, `pid` and `net` as separate entries, while `time`, `cgroup` and `user` appear with the host's `systemd` as the first member.
- **After exit, the cgroup folder is gone**: minibox cleaned it up (`cgroup_cleanup`).

---

## 7. Where this shows up in minibox

Commit `46feebd`. This module is mostly minibox's `main` and `cgroup_setup`.

| Concept | Where | What it shows |
|---|---|---|
| Five new namespaces | `flags = CLONE_NEWPID \| CLONE_NEWUTS \| CLONE_NEWNS \| CLONE_NEWIPC \| CLONE_NEWNET \| SIGCHLD` at [line 1344](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1344), passed to `clone` | Exactly the five that differ in Lab 15. No `CLONE_NEWUSER`, `NEWCGROUP`, `NEWTIME`. |
| No new namespaces from inside | the `clone` rule in `install_seccomp`, with the mask including `CLONE_NEWUSER`, `CLONE_NEWPID`, `CLONE_NEWNET`, [line 468](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L468) | The container may `clone` (threads, processes) but not with a namespace flag. Module 9. |
| PID 1 behaviour | the comment and `kill_container` ([line 1225](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1225)) | `SIGKILL` from the parent, since PID 1 of a namespace ignores signals without handlers (Section 2). |
| Private mounts | `mount(NULL, "/", ...MS_REC \| MS_PRIVATE ...)` in `setup_rootfs`, [line 164](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L164) | Lab 4's leak, prevented. |
| The cgroup parent | `cgroup_setup`, [line 252](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L252): writes `+cpu +memory +pids` to the root's `cgroup.subtree_control` ([257](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L257)), makes `minibox/`, then does the same inside it ([262](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L262)) | "Controllers are switched on level by level, from the top down" (the code's own comment). This is Lab 12's rule in code. |
| The per-container cgroup | `mkdir` of `/sys/fs/cgroup/minibox/<pid>`, then the limits | The folder in Lab 15. |
| The limits | `memory.max` ([270](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L270)), `memory.swap.max` set to `0` ([272](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L272)), `pids.max` ([274](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L274)), `cpu.max` as `"<ms*1000> 100000"` ([281](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L281)) | The values in Lab 15. |
| Joining the cgroup last | `cg_write(cg, "cgroup.procs", pid)` ([line 287](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L287)), commented "last step: move the child into the cgroup" | The process joins only after the limits are set, so it is never running unlimited. (The comment says it; I did not trace the timing.) |
| The report | `report`, [lines 327-348](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L327) | Reads `pids.peak`, `memory.peak`, `cpu.stat`, `memory.events` after the run: the files of Lab 9 to 11. |
| Cleanup | `cgroup_cleanup`, [line 350](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L350): `cgroup.kill` = 1, then `rmdir` retried up to 50 times | Lab 10's `cgroup.kill`, and Lab 12's rule that the folder must be empty. The comment says `cgroup.kill` needs kernel 5.14 or later; I did not verify that number. |

What minibox does **not** do, and a real runtime does: no user namespace (so no rootless mode), no cgroup namespace (the container could read its own cgroup path in `/proc/self/cgroup`: I did not test this), no `memory.high`, no `cpu.weight`, no I/O limits, and no limit on the container's view of the machine's CPU count or memory (the container still sees the host's `/proc/meminfo`, which I did not re-test here).

---

## 8. Review questions

**1. In one sentence, what is a container?**

*Answer:* An ordinary Linux process (or group of processes) that runs inside its own namespaces (what it sees), a cgroup (how much it may use), and its own root filesystem, usually also with reduced capabilities and a system-call filter. The kernel has no "container" object.

**2. What is the difference between a namespace and a cgroup? Give one example of each from the labs.**

*Answer:* Namespaces limit what a process **sees** (Lab 2: a private hostname; Lab 3: its own PID 1). Cgroups limit what it **uses** (Lab 9: killed at 100 MiB; Lab 11: 20% CPU). They are independent: Lab 14 used both, Lab 3 only the first, Lab 9 only the second.

**3. Why is `--fork` needed with `unshare --pid`, and why does `ps` inside need `--mount-proc`?**

*Answer:* A process cannot move itself into a new PID namespace. Only its **children** go there. `--fork` makes the program a child, so it becomes PID 1 in the new namespace (Lab 3). `ps` reads `/proc`, which shows the processes of the namespace it was **mounted** in. A fresh mount of `/proc` is needed to see the new numbering. Otherwise it still shows the host's.

**4. A container's process asks for 1 GB with a 100 MB memory limit. What happens, how can it be told, and which file counts it?**

*Answer:* The kernel's cgroup OOM killer kills the process (exit 137, i.e. 128 + 9). The kernel log says `CONSTRAINT_MEMCG`. `memory.events` has `oom_kill 1`, and `memory.peak` equals the limit (Lab 9). Other processes outside the cgroup are unaffected.

**5. `+memory` is written into a cgroup's `cgroup.subtree_control` and the result is `Device or resource busy`. Why, and what fixes it?**

*Answer:* The cgroup has processes of its own, and cgroups v2 forbids a cgroup from both holding processes and delegating controllers to children (the "no internal processes" rule). Move the processes into a child cgroup, and then enable the controller (Lab 12). The root cgroup is exempt.

---

## 9. Practical exercise

**Goal:** make a small isolated and limited program by hand, then inspect it from the outside like Lab 15.

**Do this** (in the VM):

1. Create a cgroup `ex` with `memory.max` of 100M and `pids.max` of 10.
2. Write a script that sets the hostname to `boxed`, prints `$$`, `hostname` and `/proc/self/cgroup`, then tries to allocate 300 MiB with Python, and prints the exit status.
3. Run it so that it is in the cgroup **and** in new PID, UTS and mount namespaces (hint: move a shell into the cgroup first, then `exec unshare --pid --fork --mount-proc --uts` the script).
4. Afterwards, read `memory.events`. What is `oom_kill`?
5. **Predict, then check**: what would `hostname` print on the host? What would happen without `--fork`?
6. Remove the cgroup.

<details>
<summary>Solution (try first)</summary>

This is Lab 14, which I ran. Its output: `pid=1 hostname=boxed`, `0::/ex`, `python exit=137`, host hostname unchanged, `oom_kill 1`, `left in cgroup: 0`, `removed`.

For step 5: the host's hostname is unchanged (UTS namespace). Without `--fork`, `unshare` would `exec` the script itself, which stays in the **old** PID namespace; per `pid_namespaces(7)` only children go in the new one. So `$$` would be an ordinary large number, as in Lab 3's first case (I did not run this exact combination in the exercise, but Lab 3 ran the same step with `bash`). It would also not hold the PID 1 role.

</details>

---

## 10. Sources and what I checked

**Checked by running** on the VMs: every output marked **[RAN]**. After Labs 9 to 14, the cgroups `lab`, `lab2` and `ex` were removed (`ls /sys/fs/cgroup | grep -c "^lab"` printed `0`); the `unshare` namespaces ended with their processes; the queue was deleted; the tmpfs was unmounted. **Left behind:** one empty folder `/tmp/leak` in the throwaway VM (Lab 4), which goes away with that VM.

**Checked on man7.org** (fetched pages, paraphrased):

- [namespaces(7)](https://man7.org/linux/man-pages/man7/namespaces.7.html): the definition, the table of eight kinds with their flags, `CAP_SYS_ADMIN` and the user-namespace exception, the `/proc/<pid>/ns` links, automatic teardown when the last process leaves.
- [pid_namespaces(7)](https://man7.org/linux/man-pages/man7/pid_namespaces.7.html): PID 1 as init, the signal rule, orphans, what happens when init exits, mounting a new `/proc`. The page does not name `NSpid`; I read it from `/proc/<pid>/status`.
- [user_namespaces(7)](https://man7.org/linux/man-pages/man7/user_namespaces.7.html): the map format, capabilities inside and outside, unprivileged creation (since Linux 3.8).
- [mount_namespaces(7)](https://man7.org/linux/man-pages/man7/mount_namespaces.7.html): the propagation types, systemd making mounts shared, the advice to use private or slave. It does not mention minibox.
- [uts_namespaces(7)](https://man7.org/linux/man-pages/man7/uts_namespaces.7.html), [ipc_namespaces(7)](https://man7.org/linux/man-pages/man7/ipc_namespaces.7.html), [cgroup_namespaces(7)](https://man7.org/linux/man-pages/man7/cgroup_namespaces.7.html).
- [cgroups(7)](https://man7.org/linux/man-pages/man7/cgroups.7.html): the definition, v1 versus v2, "processes may reside only in leaf nodes", creating a cgroup with a directory, `cgroup.procs`, the list of v2 controllers, deletion. (The page's examples use v1 paths for `mkdir`. The text was read verbatim only to about 60%.)
- [unshare(1)](https://man7.org/linux/man-pages/man1/unshare.1.html), [nsenter(1)](https://man7.org/linux/man-pages/man1/nsenter.1.html), [lsns(8)](https://man7.org/linux/man-pages/man8/lsns.8.html), [setns(2)](https://man7.org/linux/man-pages/man2/setns.2.html), [clone(2)](https://man7.org/linux/man-pages/man2/clone.2.html). The `clone(2)` page does not say that the child becomes PID 1 in the new namespace; `pid_namespaces(7)` does.

**Checked in kernel documentation:**

- [Control Group v2](https://docs.kernel.org/admin-guide/cgroup-v2.html) (read in full): `cgroup.procs`, `cgroup.controllers`, `cgroup.subtree_control`, `cgroup.kill`, `memory.max`, `memory.high`, `memory.swap.max`, `memory.events`, `memory.peak`, `pids.max`, `pids.peak`, `pids.events`, `cpu.max` (`$MAX $PERIOD`), `cpu.weight`, `cpu.stat`.

**Tried and did not help / blocked:**

- `unshare --user --map-root-user` as a normal user failed on this Ubuntu 24.04 VM (Lab 6). I used the failure as the lesson, not a workaround.
- My first inline version of Lab 14 failed on shell quoting (Python `SyntaxError`); it ran correctly from a script file.
- My tooling refused a `sudo rmdir /tmp/leak` inside a larger script. I did not work around it. The empty folder stays until the VM is deleted.

**Not verified, so treat as background:**

- That the user-namespace failure is caused by the AppArmor restriction. The log lines and the sysctl point to it; I did not toggle the sysctl.
- Why systemd gave `systemd-udevd` and `systemd-resolved` their own namespaces (Lab 1).
- That the limit on `pids.max` counts the shell itself (inferred from the count of 5); why `pids.events` shows `max 2`.
- The name of the single `memory.*` file in a child without the controller (Lab 12), and the full list of the 21.
- `UTS` expansion; Docker, Kubernetes and `docker exec` implementations; cloud providers running containers inside VMs; cgroups v1 behaviour.
- minibox's timing of the cgroup join; the kernel version for `cgroup.kill` (comment in the source says 5.14+); that the container could read its own cgroup path.
- What `max_user_namespaces` is derived from.

*Next: [Module 9: Capabilities, seccomp and the security model](09-capabilities-seccomp-security.md).*
