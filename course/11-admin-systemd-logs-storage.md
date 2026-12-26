# Module 11: Administration II: systemd, logs and storage

*About 150 minutes with the labs. Needs: the Ubuntu 24.04 VM (a throwaway one: these labs write unit files, edit `/etc/fstab`, create loop devices and an LVM volume group). Builds on modules [2](02-linux-architecture.md) (boot), [5](05-filesystems.md) (filesystems) and [8](08-namespaces-and-cgroups.md) (cgroups).*

**Learning goals:**

- say what `systemd` is, read a unit file, and write a small service
- tell `start` from `enable`, and explain why `daemon-reload` is needed
- explain `Restart=`, and why a service can end up `failed` after several restarts
- limit a service's memory, CPU and process count, and see that these limits are cgroup files from module 8
- sandbox a service with a few lines, and measure the effect
- read logs with `journalctl`, and say where they are stored
- make a disk usable: filesystem, mount, `fstab`, grow it, and do the same with LVM
- compare how `systemd` and minibox set the same cgroup limits

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64, in the throwaway VM (1 CPU, 1 GB), with systemd 255.4. Times, PIDs and UIDs are specific to the day I ran it (24 December 2026, the VM's clock shows CET).

**Safety labels.** Labs 1, 2 and 7 only read (**Safe**). Labs 3 to 6 and 8 to 9 **change the system**: they write files in `/etc/systemd/system`, start and kill services, mount things and **edit `/etc/fstab`**. **A wrong line in `/etc/fstab` can stop a machine from booting** (it ends in an emergency shell); Lab 8 uses `nofail` and checks the file before any reboot. Lab 8 and 9 also **create loop devices** (files that act like disks), so no real disk is touched. Do all of this in a VM.

---

## 1. The problem

A server is a set of long-running programs: a web server, a database, `sshd`. Someone has to answer these questions:

1. **Who starts them, in what order, and who restarts them when they crash?**
2. **How can one runaway program be stopped from eating all the memory or CPU?**
3. **Where do their messages go, and how is the one that explains the outage found?**
4. **Where does the data live, and what happens when the disk is full?**

Linux answers the first two with **systemd**, the third with the **journal**, and the fourth with **filesystems and volumes**. All three are tools built on kernel features from earlier modules: processes (module 3), cgroups (module 8), mounts (module 5) and block devices (module 6).

---

## 2. systemd

### What it is

Module 2 introduced PID 1: the first process the kernel starts, whose job is to bring up everything else. On Ubuntu, PID 1 is **systemd**. `systemd(1)` calls it "a system and service manager". Lab 1 shows it: PID 1, parent 0, command `systemd`.

systemd manages **units**. A **unit** is one thing systemd knows how to manage, described by a small text file. The types listed in `systemd(1)` are: `service`, `socket`, `target`, `device`, `mount`, `automount`, `timer`, `swap`, `path`, `slice` and `scope`. On my VM (Lab 1): 169 services, 117 devices, 56 targets, 23 sockets, 21 mounts, 17 timers, and a few others. So systemd manages more than daemons: it also knows about mounts, devices and timers.

### A unit file

A **service unit** (a file ending in `.service`) says how to run one program. Lab 2 prints the real `ssh.service`:

```
[Unit]                       # what it is, and how it relates to other units
Description=OpenBSD Secure Shell server
After=network.target auditd.service

[Service]                    # how to run it
ExecStart=/usr/sbin/sshd -D $SSHD_OPTS
Restart=on-failure
Type=notify

[Install]                    # what "enable" does
WantedBy=multi-user.target
```

The parts that matter:

- **`ExecStart=`**: the command to run.
- **`Type=`**: how systemd knows the service is "up". `simple` (the default when `ExecStart=` is set): up as soon as the process is forked. `forking`: up when the launched process exits, because it forked a daemon (the page says its use "is discouraged"). `oneshot`: the process runs and exits, and the unit is done afterwards. `notify`: the program tells systemd when it is ready, by sending a `READY=1` message (`systemd.service(5)`). `sshd` uses `notify`.
- **`After=`** is **ordering only**: "start me after X", without requiring X. **`Wants=`** says "also start X, but I can run if X fails". **`Requires=`** is stricter: if X fails to start, I do not start (`systemd.unit(5)`). Ordering and requirement are two separate ideas.
- **`Restart=`**: what systemd does when the process ends. The values are `no` (default), `on-success`, `on-failure`, `on-abnormal`, `on-watchdog`, `on-abort` and `always`. `on-failure` restarts after a non-zero exit, a death by signal, or a timeout. A service stopped by hand with `systemctl stop` is not restarted. **`RestartSec=`** is the wait before a restart (default 100 ms).
- **`WantedBy=`** (in `[Install]`) is what `systemctl enable` uses (below).

**Where unit files live** (`systemd.unit(5)`): `/etc/systemd/system` for the administrator's own, `/usr/lib/systemd/system` for those installed by packages, with `/run/systemd/system` and `/usr/local/lib/systemd/system` also searched. "Unit files found in directories listed earlier override files with the same name": files in `/etc` win.

**Drop-ins.** To change a packaged unit without editing it, add a folder `NAME.service.d/` containing `*.conf` files; they are merged on top of the original. `systemctl edit NAME` creates one. Labs 4 and 5 use drop-ins.

### The commands, and the difference people confuse

| Command | Does |
|---|---|
| `systemctl start X` / `stop X` / `restart X` | run it now / stop it now / both |
| `systemctl enable X` | create the symlinks listed in `[Install]`, so X is started **at boot**. It does **not** start it now |
| `systemctl disable X` | remove those symlinks. Does not stop a running unit |
| `systemctl status X` | state, the last log lines, and the cgroup tree of the unit |
| `systemctl is-active X`, `is-enabled X` | one-word answers, good for scripts |
| `systemctl daemon-reload` | re-read the unit files from disk |
| `systemctl mask X` | link the unit to `/dev/null`, so it cannot be started at all (stronger than `disable`) |
| `systemctl reset-failed X` | clear the "failed" mark |
| `systemctl cat X` | print the files that make up the unit, drop-ins included |

`systemctl(1)`: "Enabling and starting units is orthogonal": they are independent. `enable --now` does both. **Starting** is about now; **enabling** is about the next boot. Lab 3 shows the four combinations.

**`daemon-reload`:** systemd keeps units in memory. If a file changes, systemd keeps using its old copy until told to reload, and it warns when it notices (Lab 3 prints `Warning: The unit file ... changed on disk. Run 'systemctl daemon-reload'`).

### Targets

A **target** is a unit that groups other units and marks a synchronisation point; "Target units are used to group units and to set synchronization points" (`systemd.target(5)`). It replaces the older idea of "runlevels". At boot, systemd activates **`default.target`**; on this VM it is a link to `graphical.target` (Lab 2), which pulls in `multi-user.target` (a console-only target for servers). `systemctl list-dependencies multi-user.target` lists what that target wants.

### Socket activation

Lab 1 shows something odd: `ssh.service` is **`disabled`** and still `active (running)`, with the line `TriggeredBy: ● ssh.socket`. A **socket unit** (`ssh.socket`) makes systemd itself listen on port 22; the first connection triggers starting `ssh.service`. This is how Ubuntu 24.04 starts `sshd`. (My reading, from what Lab 1 and Lab 2 print; I did not read the unit file of `ssh.socket` or test a connection with the service stopped.) The point: a service can be started by something other than `enable`.

### Resource control: cgroups, again

Module 8 wrote to `memory.max`, `pids.max` and `cpu.max` by hand. **systemd does that automatically:** every service gets its own cgroup (`/system.slice/NAME.service`), and these settings fill the files (`systemd.resource-control(5)`: "Internally, this relies on the Linux Control Groups"):

| Setting | Does | The cgroup file |
|---|---|---|
| `MemoryMax=` | a hard limit; "the absolute limit on memory usage". Above it, the OOM killer acts inside the unit | `memory.max` |
| `MemoryHigh=` | a throttle: processes are slowed above it, not killed. "The main mechanism to control memory usage of a unit" | `memory.high` |
| `CPUQuota=20%` | at most 20% of one CPU; above 100% allows several CPUs | `cpu.max` |
| `TasksMax=` | the most tasks (processes and threads) | `pids.max` |

**Hard versus soft** is the same distinction as module 8: `MemoryMax` kills, `MemoryHigh` slows. The kill, in Lab 4, is the same OOM kill as in modules 4 and 8.

### Sandboxing: a few lines of defence

Module 9 listed what a process can do: capabilities, system calls, files it can see. systemd can set most of them **from the unit file**. The options below are from the `systemd.exec(5)` page of this VM (I read the descriptions locally):

| Option | Effect |
|---|---|
| `NoNewPrivileges=yes` | the service and its children "can never gain new privileges through execve()": module 9's `no_new_privs` |
| `ProtectSystem=strict` | the whole filesystem is read-only, except `/dev`, `/proc` and `/sys`. (`yes` covers `/usr` and the boot folders; `full` adds `/etc`.) Use `ReadWritePaths=` to allow chosen folders |
| `ProtectHome=yes` | `/home`, `/root` and `/run/user` are inaccessible and empty |
| `PrivateTmp=yes` | the service gets its own private `/tmp` and `/var/tmp` |
| `PrivateDevices=yes` | a new `/dev` with only pseudo-devices (`null`, `zero`, `random`...), no disks |
| `CapabilityBoundingSet=` | which capabilities stay in the bounding set (empty: none): module 9 |
| `SystemCallFilter=@system-service` | a seccomp allowlist (a named group of system calls). With `SystemCallErrorNumber=EPERM` a forbidden call returns an error instead of killing the process |
| `DynamicUser=yes` | a temporary user and group, created when the unit starts and released when it stops |

Lab 5 stacks these on a service and measures the result with `systemd-analyze security`, which gives each service an **exposure score from 0 to 10**: "High exposure levels indicate very little applied sandboxing" (`systemd-analyze(1)`). The page says the score is an estimate; a high score does not by itself mean the service is vulnerable.

### Timers

A **timer unit** runs another unit on a schedule. A file `X.timer` activates `X.service` (the same name, unless `Unit=` says otherwise). `OnCalendar=` is a wall-clock schedule (`Mon..Fri 09:30`); `OnBootSec=` and `OnUnitActiveSec=` are relative ("10 s after the last run"); `Persistent=yes` makes a missed `OnCalendar=` run happen at the next opportunity (`systemd.timer(5)`). Compared to `cron`, a timer's job is a normal service: it has a cgroup, logs in the journal and can have limits. `AccuracySec=` (default one minute) lets systemd shift a run slightly to batch wake-ups.

### A gotcha I hit: `%` in unit files

In Lab 6 my first version of the timer's service said `ExecStart=/bin/bash -c 'echo "tick at $(date +%T)"'`, and the log said **`tick at /tmp`**. systemd replaces `%`-sequences, called **specifiers**, in unit files before running anything: `%T` means "directory for temporary files" (the table in `systemd.unit(5)` on this VM). To pass a literal `%` to the program, write **`%%`**. The lab below uses `%%T` and prints the time.

### Approaches and trade-offs

- **systemd versus init scripts and cron.** A shell script in `/etc/init.d` starts a program but does not supervise it; systemd tracks the process and its children in a cgroup, restarts, orders by dependency, limits and logs. The price: a large system with its own vocabulary, and one program (PID 1) that everything depends on. (The comparison with older init systems is general knowledge; I did not run one.)
- **Restart policy.** `Restart=always` hides crashes; `on-failure` is the usual choice. A crash loop is stopped by the **start limit**: in Lab 3, after three quick failures systemd logs `Start request repeated too quickly` and leaves the unit `failed`. That protects the machine from a service that fails instantly forever; the cost is that a real fix needs `reset-failed`.
- **Limits.** A hard `MemoryMax` protects the machine and can kill a healthy service during a peak; a soft `MemoryHigh` slows it instead. The choice depends on what the service can afford to lose.
- **Sandboxing.** Each option removes a way to do harm and a way to work: a service that must write to `/etc` breaks under `ProtectSystem=strict`. The practical method is to add options one at a time and test.
- **Services versus containers.** A sandboxed systemd service uses the same kernel features as a container (mount namespace, seccomp, cgroups) but shares the host's files and packages. A container ships its own userland (modules 1 and 8).

---

## 3. Logs

### The journal

Programs have always written messages: to a file, to the terminal, to `syslog`. **`systemd-journald`** is the service that collects them in one place, called the **journal**. It gathers kernel messages, `syslog` calls, the program's **standard output and error** (`systemd-journald.service(8)`), and stores each entry **with fields**: the message, a **priority** (a number from 0 "emergency" to 7 "debug", the traditional syslog scale), the program name, the PID, the unit, and more. Lab 7 shows one entry as fields. Because it is structured, a query can ask for "errors from this unit since an hour ago" instead of using `grep`.

The journal is a **binary** format: it is read with `journalctl`, not with `cat`.

| Command | Does |
|---|---|
| `journalctl -u UNIT` | only this unit (`ssh`, `nginx`...) |
| `journalctl -b` / `-b -1` | this boot / the previous boot |
| `journalctl -p err` | priority `err` and more severe |
| `journalctl --since '-2min'`, `--until` | by time |
| `journalctl -f` | follow: print new entries as they arrive |
| `journalctl -k` | kernel messages only |
| `journalctl -o json` / `-o cat` | change the output format |
| `journalctl --disk-usage` | how much space the journal uses |
| `journalctl --vacuum-size=200M` | delete the oldest archived files until it is below that size |

### Where it is stored

`Storage=` in `/etc/systemd/journald.conf` decides (`journald.conf(5)`, read on the VM): `volatile` keeps it in memory under `/run/log/journal`, which **disappears at reboot**; `persistent` writes under `/var/log/journal`; **`auto`**, the default, behaves like `persistent` **if the folder `/var/log/journal` exists**, otherwise like `volatile`. Ubuntu creates the folder, so logs survive reboots. `SystemMaxUse=` caps the space (the page says the default is 10% of the filesystem, with a cap of 4 GB; I did not check that on the VM). Lab 7 shows both folders and 24 MB in use.

### The old files

Ubuntu also runs **`rsyslog`**, which writes the classic text files: `/var/log/syslog` (almost everything), `/var/log/auth.log` (logins, `sudo`), `/var/log/kern.log`. They are owned by `syslog:adm` with mode `rw-r-----`, so members of the `adm` group (such as `ubuntu`) can read them. **`logrotate`** keeps them from growing forever: it renames old files and compresses them (the configuration in Lab 7 says `rotate 4`, `weekly`, `compress`: keep four rotations, once a week, compressed). Both exist on purpose: scripts and tools that read `/var/log/syslog` keep working, and the journal gives structure.

### Approaches and trade-offs

- **Binary journal versus text files.** The journal is searchable by field and cannot be edited by a stray `sed`, but needs `journalctl`. Text files work with every tool, but finding things takes `grep` and guesswork. Ubuntu keeps both.
- **Volatile versus persistent.** Volatile logs vanish at the reboot, which is exactly when they are wanted after a crash. Persistent logs use disk; cap them with `SystemMaxUse=`.
- **Central logging.** On more than a few machines, logs are shipped to a central place, because a machine that has failed cannot say why. I did not set one up; this is general practice.

---

## 4. Storage

### The layers

A disk, to the kernel, is a **block device** (module 6): a numbered row of fixed-size blocks, with no idea of files. Storing files takes a stack of layers:

![Diagram: storage layers from files and folders down to the filesystem, an optional LVM volume, a partition and the disk.](images/d11_1.png)

A **partition** is a slice of a disk with its own device name (`sda1`). The **partition table** at the start of the disk lists the slices. My VM's disk `sda` is 6 GB with four partitions (Lab 8): `sda1` (5 GB, ext4, mounted on `/`), `sda14` (4 MB, no filesystem; I did not look into what it holds), `sda15` (106 MB, vfat, mounted on `/boot/efi`) and `sda16` (913 MB, ext4, mounted on `/boot`). The `vfat` one is the part the computer's firmware reads at boot (my reading of "EFI"; I did not inspect it).

### Making a disk usable

1. **`mkfs`** writes an empty filesystem on a device. `mkfs` is "simply a front-end" that runs `mkfs.ext4` for `-t ext4` (`mkfs(8)`).
2. **`mount`** attaches it to a folder (module 5).
3. **`/etc/fstab`** lists what to mount at boot. Each line has six fields (`fstab(5)`): the **device** (best written as `UUID=...` or `LABEL=...`, because device names such as `sdb` can change between boots; the page calls this the recommended method), the **mount point**, the **filesystem type**, the **options**, a **dump** flag (0), and the **fsck order** (1 for the root, 2 for the others, 0 for none). The option **`nofail`** means "do not report errors for this device if it does not exist": a missing disk then does not stop the boot.
4. A **UUID** is a unique ID written in the filesystem when it was created; `blkid` prints it.

**Seeing space.** `df` reports space on **filesystems** ("report file system space usage"); `du` adds up **files** ("estimate file space usage"). When `df` and `du` disagree, a deleted file that a process still holds open is the usual cause (module 5, Lab on deleted files). `df -i` shows **inodes**, the other way to run out (module 5).

**The reserved blocks.** ext4 by default keeps some blocks back for root, so that a full disk does not lock out the administrator. In Lab 8, the 200 MB filesystem has 51200 blocks of which 2560 are reserved: exactly 5%. That is why `Avail` is smaller than `Size` minus `Used`.

### Growing

A filesystem does not grow by itself when its device does. Lab 8 enlarges the file, and `df` still says 172 MB. The filesystem has to be told: **`resize2fs`** can grow a mounted ext4 ("it can be used to expand the size of the mounted file system"); shrinking needs it unmounted (`resize2fs(8)`).

### LVM: volumes that can be resized

**LVM** (Logical Volume Manager) adds a flexible layer between disks and filesystems. Its three concepts (`lvm(8)`):

- a **physical volume (PV)** is a disk or partition given to LVM;
- a **volume group (VG)** is "a collection of one or more physical devices": a pool of space;
- a **logical volume (LV)** is a virtual block device, carved out of the pool. A filesystem goes on it.

![Diagram: LVM: physical volumes feed a volume group, which is sliced into logical volumes that carry filesystems.](images/d11_2.png)

What this buys: a volume can **grow** while it is mounted (`lvextend -r` grows the volume and then the filesystem: `-r` "resize the fs using the fs-specific resize command"), **add a disk** to the pool when it is full (`vgextend`), and take a **snapshot**, a frozen view of the volume that uses space only for what changes afterwards (the copy-on-write idea of module 4). Lab 9 does all three.

### Approaches and trade-offs

- **Plain partitions versus LVM.** Plain partitions are simple and have no extra layer to understand or break. LVM costs a layer and some vocabulary, and in return volumes resize without repartitioning. On cloud machines, many images use plain partitions and grow them with a tool; I did not look at that.
- **Filesystem choice.** ext4 is the default on Ubuntu and what I used. Others (xfs, btrfs) have different strengths; for example, I believe XFS can grow but not shrink. (Not verified; I did not use them.)
- **UUID versus device name.** A UUID follows the filesystem; `/dev/sdb1` follows the order in which the kernel found the disks.
- **`nofail` versus failing the boot.** `nofail` lets the machine start without an optional data disk, and then the service that needs the disk runs on an empty folder. For a required disk, leave it off.
- **Backups are not on this list.** A snapshot lives on the same disks as the original, so it protects against a mistake, not against a dead disk.

---

## 5. Diagrams

### A service's life

![Diagram: the life of a systemd service: unit file, daemon-reload, start, exit or stop, restart rules and the start limit.](images/d11_3.png)

### Where messages go

![Diagram: where log messages go: sources feed journald, which writes the journal and forwards to rsyslog; logrotate rotates the text logs.](images/d11_4.png)

(The arrow from journald to rsyslog is my reading: Lab 7 shows that messages sent through `logger` appear both in the journal and in `/var/log/syslog`; I did not trace how they get there.)

---

## 6. Hands-on labs

All labs ran on the throwaway VM as the user `ubuntu` (who has `sudo` without a password). Each lab removes what it created. Because the journal keeps the history of earlier runs, the labs that read it first note the time (`T=$(date ...)`) and use `--since`.

### Lab 1: PID 1 and the units

*Safe.*

```bash
ps -o pid,ppid,user,comm -p 1
systemctl --version | head -1
systemctl get-default
systemctl list-units --all --no-legend --plain | awk '{n=split($1,a,"."); t[a[n]]++} END{for(k in t) print "  "k, t[k]}' | sort
echo "failed units: $(systemctl --failed --no-legend | wc -l)"
systemctl status ssh --no-pager | head -12 | cut -c1-110
```

**[RAN]**

```
    PID    PPID USER     COMMAND
      1       0 root     systemd
systemd 255 (255.4-1ubuntu8.19)
graphical.target
  automount 2
  device 117
  mount 21
  path 6
  scope 3
  service 169
  slice 8
  socket 23
  target 56
  timer 17
failed units: 0
● ssh.service - OpenBSD Secure Shell server
     Loaded: loaded (/usr/lib/systemd/system/ssh.service; disabled; preset: enabled)
     Active: active (running) since Thu 2026-12-24 17:31:56 CET; 1h 11min ago
TriggeredBy: ● ssh.socket
       Docs: man:sshd(8)
             man:sshd_config(5)
   Main PID: 983 (sshd)
      Tasks: 1 (limit: 1050)
     Memory: 6.5M (peak: 8.0M)
        CPU: 2.119s
     CGroup: /system.slice/ssh.service
             └─983 "sshd: /usr/sbin/sshd -D [listener] 0 of 10-100 startups"
```

**How to read it.**

- **PID 1 is `systemd`**, a child of nothing (parent 0, the kernel).
- 169 services, 117 devices, 56 targets and so on: systemd's world is bigger than "daemons". `failed units: 0` is the first number to check on a sick machine (`systemctl --failed`).
- **The `ssh` status page in one place:** `Loaded:` where the file is, **`disabled`** (not enabled at boot) and `preset: enabled` (the distribution's default wish); `Active: active (running)` since boot; **`TriggeredBy: ssh.socket`**; the main PID; `Tasks: 1 (limit: 1050)` (a default limit on tasks; I did not look up how that number is computed); memory and CPU use read from the cgroup; and the **cgroup tree**: one process.
- `ssh` is `disabled` and running. Enabled and running are different questions (above).

### Lab 2: Read a unit, its cgroup and the targets

*Safe.*

```bash
systemctl cat ssh --no-pager | head -30
systemctl show ssh -p MainPID -p ControlGroup -p ActiveState -p SubState -p FragmentPath -p UnitFileState
cat /sys/fs/cgroup/system.slice/ssh.service/cgroup.procs
systemctl list-dependencies multi-user.target --no-pager | head -8 | cut -c1-80
systemctl list-units --type=socket --no-legend --plain | grep ssh | cut -c1-100
ls -l /usr/lib/systemd/system/default.target | awk '{print $9,$10,$11}'
systemd-analyze 2>&1 | head -1
systemd-analyze blame 2>&1 | head -3
```

**[RAN]**

```
# /usr/lib/systemd/system/ssh.service
[Unit]
Description=OpenBSD Secure Shell server
Documentation=man:sshd(8) man:sshd_config(5)
After=network.target auditd.service
ConditionPathExists=!/etc/ssh/sshd_not_to_be_run

[Service]
EnvironmentFile=-/etc/default/ssh
ExecStartPre=/usr/sbin/sshd -t
ExecStart=/usr/sbin/sshd -D $SSHD_OPTS
ExecReload=/usr/sbin/sshd -t
ExecReload=/bin/kill -HUP $MAINPID
KillMode=process
Restart=on-failure
RestartPreventExitStatus=255
Type=notify
RuntimeDirectory=sshd
RuntimeDirectoryMode=0755

[Install]
WantedBy=multi-user.target
Alias=sshd.service
MainPID=983
ControlGroup=/system.slice/ssh.service
ActiveState=active
SubState=running
FragmentPath=/usr/lib/systemd/system/ssh.service
UnitFileState=disabled
983
multi-user.target
● ├─apport.service
● ├─console-setup.service
● ├─cron.service
● ├─dbus.service
○ ├─dmesg.service
○ ├─e2scrub_reap.service
○ ├─grub-common.service
ssh.socket                      loaded active running   OpenBSD Secure Shell server socket
/usr/lib/systemd/system/default.target -> graphical.target
Startup finished in 1.736s (kernel) + 57.447s (userspace) = 59.183s 
44.980s cloud-final.service
 5.218s fwupd-refresh.service
 3.117s systemd-networkd-wait-online.service
```

**How to read it.**

- The first line of `systemctl cat` is the file's **path**: a package-owned unit under `/usr/lib/systemd/system`. The pieces from the table in section 2 are all here. Beyond those: `ExecStartPre=/usr/sbin/sshd -t` **tests the configuration before every start** (a broken `sshd_config` makes the start fail instead of locking the administrator out); `KillMode=process` makes systemd stop only the main process, so existing ssh sessions survive a restart (my reading of the name; I did not test it); `RestartPreventExitStatus=255` skips the restart for that exit code.
- `systemctl show` prints **properties** in `NAME=value` form, good for scripts. `ControlGroup=/system.slice/ssh.service`, and **the file `cgroup.procs` in that folder lists PID 983**: the unit's cgroup is a real cgroup directory, the one from module 8.
- The `●` and `○` before the units in the dependency list: filled means active, hollow means inactive (my reading; I did not look it up). `ssh.socket` is a socket unit, `loaded active running`.
- `default.target` is a link to `graphical.target`.
- **Boot time:** 1.7 s for the kernel and 57 s in user space. `blame` shows why: **`cloud-final.service` took 45 s**. It belongs to `cloud-init`, the first-boot setup of cloud images (my reading of the name; I did not investigate what it was doing for 45 s on this VM). `blame` lists units by how long they took to start; "took long" is not the same as "delayed the boot", since units start in parallel.

### Lab 3: Write a service; restart, enable, reload, fail

*Needs sudo. **Changes the system**: creates `hello-loop.service`, `flaky.service` and a script, removes the second one at the end (the first is used by Labs 4 and 5 and removed at the end of Lab 5).*

```bash
sudo tee /usr/local/bin/hello-loop.sh >/dev/null <<'XEOF'
#!/bin/bash
echo "hello-loop started, pid $$"
i=0
while true; do i=$((i+1)); echo "tick $i"; sleep 2; done
XEOF
sudo chmod 755 /usr/local/bin/hello-loop.sh
sudo tee /etc/systemd/system/hello-loop.service >/dev/null <<'XEOF'
[Unit]
Description=Hello loop (course demo)

[Service]
ExecStart=/usr/local/bin/hello-loop.sh
Restart=on-failure
RestartSec=1

[Install]
WantedBy=multi-user.target
XEOF
sudo systemctl daemon-reload
T=$(date '+%F %T')
sudo systemctl start hello-loop; sleep 5
echo "active=$(systemctl is-active hello-loop) enabled=$(systemctl is-enabled hello-loop)"
journalctl -u hello-loop --since "$T" --no-pager -o cat | head -5
echo "--- kill -9: Restart=on-failure brings it back"
P1=$(systemctl show hello-loop -p MainPID --value); sudo kill -9 $P1; sleep 3
P2=$(systemctl show hello-loop -p MainPID --value); echo "old pid $P1, new pid $P2, NRestarts=$(systemctl show hello-loop -p NRestarts --value)"
journalctl -u hello-loop --no-pager | grep -E "Main process exited|Failed with result|Scheduled restart|Started" | tail -4 | cut -c1-140
echo "--- stop it ourselves: not restarted"
sudo systemctl stop hello-loop; sleep 2; echo "after stop: $(systemctl is-active hello-loop)"
echo "--- enable is not start"
sudo systemctl enable hello-loop 2>&1 | cut -c1-120; echo "enabled=$(systemctl is-enabled hello-loop) active=$(systemctl is-active hello-loop)"
ls -l /etc/systemd/system/multi-user.target.wants/hello-loop.service | awk '{print $9,$10,$11}'
sudo systemctl disable hello-loop 2>&1 | cut -c1-100
echo "--- edit a loaded unit without reloading"
sudo systemctl start hello-loop
echo "RestartUSec now: $(systemctl show hello-loop -p RestartUSec --value)"
sudo sed -i 's/^RestartSec=1/RestartSec=5/' /etc/systemd/system/hello-loop.service
systemctl status hello-loop --no-pager 2>&1 | grep -i "changed on disk" | cut -c1-130
echo "RestartUSec before reload: $(systemctl show hello-loop -p RestartUSec --value)"
sudo systemctl daemon-reload; echo "RestartUSec after reload:  $(systemctl show hello-loop -p RestartUSec --value)"
sudo systemctl stop hello-loop
echo "--- a service that keeps failing"
sudo tee /etc/systemd/system/flaky.service >/dev/null <<'XEOF'
[Service]
ExecStart=/bin/bash -c 'echo trying; exit 3'
Restart=on-failure
RestartSec=1
StartLimitIntervalSec=10
StartLimitBurst=3
XEOF
sudo systemctl daemon-reload; sudo systemctl start flaky; sleep 6
echo "active=$(systemctl is-active flaky)"; systemctl show flaky -p Result -p NRestarts -p ExecMainStatus | tr '\n' ' '; echo
journalctl -u flaky --no-pager | grep -E "Failed with|Start request repeated|Scheduled restart" | tail -4 | cut -c1-140
sudo systemctl reset-failed flaky; sudo rm -f /etc/systemd/system/flaky.service; sudo systemctl daemon-reload
```

**[RAN]**

```
active=active enabled=disabled
Started hello-loop.service - Hello loop (course demo).
hello-loop started, pid 16233
tick 1
tick 2
tick 3
--- kill -9: Restart=on-failure brings it back
old pid 16233, new pid 16249, NRestarts=1
Dec 24 18:45:06 course-lab systemd[1]: hello-loop.service: Main process exited, code=killed, status=9/KILL
Dec 24 18:45:06 course-lab systemd[1]: hello-loop.service: Failed with result 'signal'.
Dec 24 18:45:07 course-lab systemd[1]: hello-loop.service: Scheduled restart job, restart counter is at 1.
Dec 24 18:45:07 course-lab systemd[1]: Started hello-loop.service - Hello loop (course demo).
--- stop it ourselves: not restarted
after stop: inactive
--- enable is not start
Created symlink /etc/systemd/system/multi-user.target.wants/hello-loop.service → /etc/systemd/system/hello-loop.servic
enabled=enabled active=inactive
/etc/systemd/system/multi-user.target.wants/hello-loop.service -> /etc/systemd/system/hello-loop.service
Removed "/etc/systemd/system/multi-user.target.wants/hello-loop.service".
--- edit a loaded unit without reloading
RestartUSec now: 1s
Warning: The unit file, source configuration file or drop-ins of hello-loop.service changed on disk. Run 'systemctl daemon-reload'
RestartUSec before reload: 1s
RestartUSec after reload:  5s
--- a service that keeps failing
active=failed
Result=exit-code NRestarts=3 ExecMainStatus=3 
Dec 24 18:45:16 course-lab systemd[1]: flaky.service: Failed with result 'exit-code'.
Dec 24 18:45:17 course-lab systemd[1]: flaky.service: Scheduled restart job, restart counter is at 3.
Dec 24 18:45:17 course-lab systemd[1]: flaky.service: Start request repeated too quickly.
Dec 24 18:45:17 course-lab systemd[1]: flaky.service: Failed with result 'exit-code'.
```

**How to read it.**

- **Start:** the service is `active`, `enabled=disabled` (we never enabled it). Its `echo` lines are in the journal, with no logging code in our script: **systemd connects the service's standard output to journald**. The first line, `Started ...`, is systemd's own.
- **Crash:** `kill -9` makes the process die with `status=9/KILL`; systemd logs `Failed with result 'signal'`, waits `RestartSec` (1 s) and starts a **new process** (new PID; `NRestarts=1`). That is `Restart=on-failure`.
- **Stop:** when we stop it ourselves, it stays `inactive`, no restart.
- **Enable:** `enable` created **a symlink** in `multi-user.target.wants/`, pointing at the unit file; the unit is `enabled` but still `inactive`. At the next boot `multi-user.target` "wants" it, so it will start. `disable` removes the link. This is all `enable` does, and it is why `[Install]` has `WantedBy=`.
- **Reload:** after editing the file, `systemctl status` warns that the unit **changed on disk** and the running manager still reports `RestartUSec 1s`. Only after `daemon-reload` does it show `5s`. (The new value applies to later restarts; I did not test that.) In my first try I read the property of a unit that was not loaded in memory, and it showed the new value at once: an inactive unit is loaded fresh from disk when it is queried, so the warning shows up only for **loaded** units.
- **Crash loop:** `flaky` exits with status 3 at once. With `StartLimitBurst=3` within `StartLimitIntervalSec=10` systemd gives up after the third restart: `Start request repeated too quickly`, and the unit becomes **`failed`**. `reset-failed` clears the mark. (The names `StartLimit...` are from the unit I wrote; I did not look them up in `systemd.unit(5)`.)

### Lab 4: Resource limits (memory, CPU, tasks)

*Needs sudo. **Changes the system**: a drop-in file, two transient units.*

```bash
sudo mkdir -p /etc/systemd/system/hello-loop.service.d
sudo tee /etc/systemd/system/hello-loop.service.d/limits.conf >/dev/null <<'XEOF'
[Service]
MemoryMax=50M
TasksMax=20
CPUQuota=20%
XEOF
sudo systemctl daemon-reload; sudo systemctl start hello-loop; sleep 2
CG=/sys/fs/cgroup/system.slice/hello-loop.service
echo "memory.max=$(cat $CG/memory.max) pids.max=$(cat $CG/pids.max) cpu.max=$(cat $CG/cpu.max)"
echo "--- CPU: a busy loop limited to 20%"
sudo systemd-run --quiet --unit=burn --property=CPUQuota=20% --collect /bin/bash -c 'while :; do :; done'
sleep 6; CGB=/sys/fs/cgroup/system.slice/burn.service
a=$(awk '/usage_usec/{print $2}' $CGB/cpu.stat); sleep 5; b=$(awk '/usage_usec/{print $2}' $CGB/cpu.stat)
echo "cpu.max=$(cat $CGB/cpu.max); CPU used in 5 s: $(( (b-a)/1000 )) ms (a free loop would use about 5000)"
echo "nr_throttled: $(awk '/nr_throttled/{print $2}' $CGB/cpu.stat)"
sudo systemctl stop burn
echo "--- memory: a program that wants 200 MB inside a 50 MB limit"
sudo systemd-run --quiet --unit=hog --property=MemoryMax=50M --property=MemorySwapMax=0 /usr/bin/python3 -c 'b=bytearray(); [b.extend(bytes(1024*1024)) for _ in range(200)]'
sleep 3
journalctl -u hog --no-pager -o cat | tail -4 | cut -c1-140
echo "unit state: $(systemctl is-active hog) result=$(systemctl show hog -p Result --value)"
sudo systemctl reset-failed hog; sudo systemctl stop hello-loop
```

**[RAN]**

```
memory.max=52428800 pids.max=20 cpu.max=20000 100000
--- CPU: a busy loop limited to 20%
cpu.max=20000 100000; CPU used in 5 s: 999 ms (a free loop would use about 5000)
nr_throttled: 110
--- memory: a program that wants 200 MB inside a 50 MB limit
Started hog.service - /usr/bin/python3 -c "b=bytearray(); [b.extend(bytes(1024*1024)) for _ in range(200)]".
hog.service: A process of this unit has been killed by the OOM killer.
hog.service: Main process exited, code=killed, status=9/KILL
hog.service: Failed with result 'oom-kill'.
unit state: failed result=oom-kill
```

**How to read it.**

- **The unit file's words became cgroup files:** `MemoryMax=50M` is `memory.max=52428800` (50 × 1024 × 1024 bytes), `TasksMax=20` is `pids.max=20`, `CPUQuota=20%` is `cpu.max=20000 100000`: 20 000 microseconds of CPU in every 100 000-microsecond period. **These are the same files, in the same format, that module 8 wrote by hand.**
- **CPU:** a loop that would use about 5000 ms of CPU in 5 seconds used **999 ms**: 20%. `nr_throttled: 110` counts the periods in which the group ran out of its share and was paused.
- **Memory:** a program that tries to grow to 200 MB inside a 50 MB limit is killed. The journal says so in words: `A process of this unit has been killed by the OOM killer`, status `9/KILL`, result `oom-kill`. This is the cgroup OOM kill from modules 4 and 8, reported by systemd. `MemorySwapMax=0` keeps the unit out of swap so the kill is immediate (the VM has no swap anyway).
- `systemd-run` creates a **transient unit** (no file, gone after use) from the command line: a quick way to test a property. `--collect` unloads the unit even if it failed; I left it off for `hog` so that I could read its state.

### Lab 5: A sandbox, and its exposure score

*Needs sudo. **Changes the system**: a drop-in, transient units; removes `hello-loop` at the end.*

```bash
echo "--- exposure score before"
systemd-analyze security hello-loop --no-pager 2>&1 | tail -1
sudo tee /etc/systemd/system/hello-loop.service.d/harden.conf >/dev/null <<'XEOF'
[Service]
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes
PrivateDevices=yes
ProtectKernelTunables=yes
ProtectControlGroups=yes
RestrictAddressFamilies=AF_UNIX
CapabilityBoundingSet=
SystemCallFilter=@system-service
SystemCallErrorNumber=EPERM
DynamicUser=yes
XEOF
sudo systemctl daemon-reload
echo "--- exposure score after"
systemd-analyze security hello-loop --no-pager 2>&1 | tail -1
sudo systemctl start hello-loop; sleep 2
P=$(systemctl show hello-loop -p MainPID --value)
echo "user=$(ps -o user= -p $P) uid=$(awk '/^Uid/{print $2}' /proc/$P/status) NoNewPrivs=$(awk '/NoNewPrivs/{print $2}' /proc/$P/status) Seccomp=$(awk '/^Seccomp:/{print $2}' /proc/$P/status) CapBnd=$(awk '/CapBnd/{print $2}' /proc/$P/status)"
echo "still running: $(systemctl is-active hello-loop)"
sudo systemctl stop hello-loop
sudo rm -rf /etc/systemd/system/hello-loop.service.d; sudo systemctl daemon-reload
echo "--- does the sandbox really restrict? (a transient unit with the same options)"
sudo mkdir -p /root/secret-demo; echo hi | sudo tee /root/secret-demo/f >/dev/null; echo marker > /tmp/host-marker
echo "no sandbox:"
sudo systemd-run --quiet --wait --pipe --collect /bin/bash -c 'touch /etc/x-test && echo "write /etc: ok" && rm /etc/x-test; ls /root/secret-demo; ls /tmp/host-marker; echo "entries in /dev: $(ls /dev | wc -l)"' 2>&1 | cut -c1-100
echo "sandboxed:"
sudo systemd-run --quiet --wait --pipe --collect -p ProtectSystem=strict -p ProtectHome=yes -p PrivateTmp=yes -p PrivateDevices=yes /bin/bash -c 'touch /etc/x-test 2>&1 | head -1; ls /root/secret-demo 2>&1 | head -1; ls /tmp/host-marker 2>&1 | head -1; echo "entries in /dev: $(ls /dev | wc -l)"' 2>&1 | cut -c1-110
sudo systemd-run --quiet --unit=sbx --collect -p PrivateTmp=yes -p ProtectSystem=strict /bin/sleep 30
SP=$(systemctl show sbx -p MainPID --value)
echo "mount namespace, PID 1: $(sudo readlink /proc/1/ns/mnt)   sandboxed unit: $(sudo readlink /proc/$SP/ns/mnt)"
sudo systemctl stop sbx; sudo rm -rf /root/secret-demo /tmp/host-marker
sudo rm -f /etc/systemd/system/hello-loop.service /usr/local/bin/hello-loop.sh; sudo systemctl daemon-reload
```

**[RAN]**

```
--- exposure score before
→ Overall exposure level for hello-loop.service: 9.6 UNSAFE :-{
--- exposure score after
→ Overall exposure level for hello-loop.service: 2.9 OK :-)
user=hello-loop uid=63965 NoNewPrivs=1 Seccomp=2 CapBnd=0000000000000000
still running: active
--- does the sandbox really restrict? (a transient unit with the same options)
no sandbox:
write /etc: ok
f
/tmp/host-marker
entries in /dev: 197
sandboxed:
touch: cannot touch '/etc/x-test': Read-only file system
ls: cannot access '/root/secret-demo': No such file or directory
ls: cannot access '/tmp/host-marker': No such file or directory
entries in /dev: 18
mount namespace, PID 1: mnt:[4026531841]   sandboxed unit: mnt:[4026532206]
```

**How to read it.**

- **Score:** the plain unit scores **9.6, UNSAFE**; with twelve lines of sandbox settings it scores **2.9, OK**, and the service **still runs**. (I did not read the whole table of `systemd-analyze security`; I used only the final line.)
- **What the service looks like from inside:** its user is **`hello-loop`**, a dynamic user with UID **63965**, not root; `NoNewPrivs=1` (module 9); `Seccomp=2` (filter mode, module 9) and `CapBnd=0000000000000000`: **no capability at all**. Those are the same `/proc/PID/status` lines read in module 9, for a program that was never touched by hand-written setup code.
- **The sandbox restricts for real:** without it, a root service writes to `/etc`, reads `/root/secret-demo`, sees the host's `/tmp/host-marker` and 197 entries in `/dev`. With the options: `/etc` is **`Read-only file system`**, `/root` is empty (`No such file or directory`), `/tmp` is **a private one without the marker**, and `/dev` has **18 entries** instead of 197.
- **How it is done:** the sandboxed unit's **mount namespace** (`mnt:[4026532206]`) **differs from PID 1's** (`mnt:[4026531841]`). systemd builds the private view with the namespace tools from module 8. A sandbox is not a new idea; it is the same kernel features, switched on by a one-line option.

### Lab 6: A timer, and the `%` mistake

*Needs sudo. **Changes the system**: a service and timer, removed at the end.*

```bash
sudo tee /etc/systemd/system/tick.service >/dev/null <<'XEOF'
[Unit]
Description=Tick (course demo)
[Service]
Type=oneshot
ExecStart=/bin/bash -c 'echo "tick at $(date +%%T)"'
XEOF
sudo tee /etc/systemd/system/tick.timer >/dev/null <<'XEOF'
[Unit]
Description=Run tick every 10 s (course demo)
[Timer]
OnActiveSec=1
OnUnitActiveSec=10
AccuracySec=1
[Install]
WantedBy=timers.target
XEOF
sudo systemctl daemon-reload; T=$(date '+%F %T'); sudo systemctl start tick.timer; sleep 28
systemctl list-timers tick.timer --no-pager | head -2 | cut -c1-140
echo "ticks in about 28 s: $(journalctl -u tick.service --since "$T" --no-pager -o cat | grep -c 'tick at')"
journalctl -u tick.service --since "$T" --no-pager -o cat | head -4
echo "service state between runs: $(systemctl is-active tick.service)"
sudo systemctl stop tick.timer; sudo rm -f /etc/systemd/system/tick.service /etc/systemd/system/tick.timer; sudo systemctl daemon-reload
echo "timers that ship with Ubuntu: $(systemctl list-timers --all --no-pager --no-legend | awk '{print $(NF-1)}' | head -8 | tr '\n' ' ')"
systemd-analyze calendar "Mon..Fri 09:30" 2>&1 | grep -E "Normalized|Next elapse" | cut -c1-90
systemd-analyze calendar daily 2>&1 | grep Normalized
```

**[RAN]**

```
NEXT                        LEFT LAST                        PASSED UNIT       ACTIVATES
Thu 2026-12-24 18:54:00 CET   5s Thu 2026-12-24 18:53:50 CET 4s ago tick.timer tick.service
ticks in about 28 s: 3
Starting tick.service - Tick (course demo)...
tick at 18:53:28
tick.service: Deactivated successfully.
Finished tick.service - Tick (course demo).
service state between runs: inactive
timers that ship with Ubuntu: sysstat-collect.timer fwupd-refresh.timer dpkg-db-backup.timer logrotate.timer sysstat-summary.timer man-db.timer apt-daily-upgrade.timer apt-daily.timer 
Normalized form: Mon..Fri *-*-* 09:30:00
    Next elapse: Fri 2026-12-25 09:30:00 CET
Normalized form: *-*-* 00:00:00
```

**How to read it.**

- The timer fires about every **10 seconds**; in 28 seconds it fired **3 times** (the `tick at` line shows the first tick, 5 s after I started the timer's clock, `OnActiveSec=1` plus the accuracy window). I did not work out the exact ticks; `AccuracySec=1` lets each run shift by up to a second. The `tick.service` state between runs is **`inactive`**: a `oneshot` unit is done when its process exits, so nothing runs between ticks.
- `list-timers` shows `NEXT`, `LEFT`, `LAST`, `PASSED`, the timer, and the unit it activates (`tick.service`). In an earlier run of this lab, I sampled the table 28 **milliseconds** after a run and the `NEXT` and `LEFT` columns showed `-`; I believe systemd had not yet worked out the next time (not verified). Waiting 28 seconds instead of 24 avoided it here.
- **The `%` mistake:** my first version had `date +%T`, and the log said `tick at /tmp` (section 2). The version above uses `%%T` and prints the time.
- `systemd-analyze calendar` is a **calculator for schedules**: `Mon..Fri 09:30` means `Mon..Fri *-*-* 09:30:00`; the next run is Friday 25 December 09:30 (today, 24 December, was a Thursday); `daily` means every day at midnight.
- Ubuntu already ships timers: `logrotate.timer`, `man-db.timer`, `apt-daily-upgrade.timer` (the automatic updates from module 10) and more. Which ones come first in the list depends on when the list is read.

### Lab 7: The journal

*Needs sudo for one command. Writes a few log lines.*

```bash
ls -d /var/log/journal /run/log/journal; journalctl --disk-usage
grep -v -E '^(#|$)' /etc/systemd/journald.conf
echo "boots in the journal: $(journalctl --list-boots --no-pager | tail -n +2 | wc -l)"
T=$(date '+%F %T')
logger -t course-demo -p user.info "info message"
logger -t course-demo -p user.warning "warning message"
logger -t course-demo -p user.err "error message"
echo hello-from-stdout | systemd-cat -t course-cat -p notice
sleep 1
journalctl -t course-demo --since "$T" --no-pager | cut -c1-100
echo "--- priority err and worse:"; journalctl -t course-demo --since "$T" -p err --no-pager -o cat
echo "--- the same entry as fields"
journalctl -t course-demo --since "$T" -p err -n 1 --no-pager -o json | python3 -c 'import sys,json; d=json.loads(sys.stdin.readline()); [print("  %s=%s" % (k,d[k])) for k in ("MESSAGE","PRIORITY","SYSLOG_IDENTIFIER","_PID","_UID","_COMM","_SYSTEMD_UNIT","_TRANSPORT") if k in d]'
echo "--- by unit and by time"
echo "ssh.service entries this boot: $(journalctl -u ssh -b --no-pager -q | wc -l)"
echo "entries in the last 2 minutes: $(journalctl --since '-2min' --no-pager -q | wc -l)"
journalctl -k -b --no-pager -q | head -2 | cut -c1-110
echo "--- classic files"
echo "rsyslog: $(systemctl is-active rsyslog)"; ls -l /var/log/syslog | awk '{print $1,$3,$4,$9}'
echo "our messages in /var/log/syslog: $(sudo grep -c 'course-demo' /var/log/syslog)"
sed -n 1,8p /etc/logrotate.d/rsyslog
```

**[RAN]**

```
/run/log/journal
/var/log/journal
Archived and active journals take up 24.0M in the file system.
[Journal]
boots in the journal: 1
Dec 24 18:46:43 course-lab course-demo[17591]: info message
Dec 24 18:46:43 course-lab course-demo[17592]: warning message
Dec 24 18:46:43 course-lab course-demo[17593]: error message
--- priority err and worse:
error message
--- the same entry as fields
  MESSAGE=error message
  PRIORITY=3
  SYSLOG_IDENTIFIER=course-demo
  _PID=17593
  _UID=1000
  _COMM=logger
  _SYSTEMD_UNIT=session-130.scope
  _TRANSPORT=syslog
--- by unit and by time
ssh.service entries this boot: 316
entries in the last 2 minutes: 731
Dec 24 17:31:45 ubuntu kernel: Linux version 6.8.0-155-generic (buildd@lcy02-amd64-014) (x86_64-linux-gnu-gcc-
Dec 24 17:31:45 ubuntu kernel: Command line: BOOT_IMAGE=/vmlinuz-6.8.0-155-generic root=LABEL=cloudimg-rootfs 
--- classic files
rsyslog: active
-rw-r----- syslog adm /var/log/syslog
our messages in /var/log/syslog: 9
/var/log/syslog
/var/log/mail.log
/var/log/kern.log
/var/log/auth.log
/var/log/user.log
/var/log/cron.log
{
	rotate 4
```

(The last count is `9` because `grep` counts every run of my labs so far, not just this one: three lines per run.)

**How to read it.**

- **Both folders exist:** `/run/log/journal` (memory) and `/var/log/journal` (disk). With `Storage=auto` the second one's existence means **persistent** storage. `journald.conf` here contains **only `[Journal]`**: everything is at its default. 24 MB in use. One boot recorded (the VM has not rebooted since it was created).
- **`logger`** wrote three lines at three priorities. `-p err` filters to **the error line only**: `err` and anything more severe.
- **The fields:** `PRIORITY=3` is `err` (the traditional scale: 0 emergency, 1 alert, 2 critical, 3 error, 4 warning, 5 notice, 6 info, 7 debug: general knowledge, matching what I saw for 3). The journal added fields **that the program never supplied**: `_PID`, `_UID`, `_COMM` (the command name, `logger`), and `_SYSTEMD_UNIT=session-130.scope`: the login session my ssh connection runs in. Fields starting with `_` look as if journald fills them in itself (my reading of the naming, and of the fact that `logger` did not supply them; I did not check the man page).
- **Kernel messages** are in the journal too (`-k`): the boot's first lines.
- **The classic files:** `rsyslog` is active, `/var/log/syslog` is `syslog:adm`, `rw-r-----`, and **contains our `logger` lines** too. `logrotate` is configured for the listed files (`rotate 4`, `weekly`, ... in the file).
- I did not read `-b -1` (the previous boot) because the VM has only one boot.

### Lab 8: Disks, filesystems, `fstab`, growing

*Needs sudo. **Changes the system**: a loop device, a mount, **two temporary lines in `/etc/fstab`**. Everything is undone at the end. Uses a file as a disk, so no real disk is touched.*

```bash
lsblk -o NAME,SIZE,TYPE,FSTYPE,MOUNTPOINTS | head -9
df -hT / /boot | cut -c1-80
df -i / | cut -c1-80
grep -v -E '^(#|$)' /etc/fstab | cut -c1-110
findmnt -no SOURCE,FSTYPE,OPTIONS /
sudo blkid | head -3 | cut -c1-120
echo "--- a new 'disk': a 200 MB file used as a block device"
mkdir -p /tmp/s11 && cd /tmp/s11
truncate -s 200M disk1.img; ls -ls disk1.img | awk '{print "allocated KB="$1, "apparent bytes="$6}'
LOOP=$(sudo losetup --find --show disk1.img); echo "loop device: $LOOP"
sudo mkfs.ext4 -q -L labdata $LOOP; echo "mkfs exit=$?"
sudo blkid $LOOP | cut -c1-130
UUID=$(sudo blkid -s UUID -o value $LOOP)
sudo mkdir -p /mnt/labdata; sudo mount $LOOP /mnt/labdata
df -hT /mnt/labdata | cut -c1-80; df -i /mnt/labdata | cut -c1-70
sudo tune2fs -l $LOOP | grep -E "^(Block count|Reserved block count|Inode count)"
sudo dd if=/dev/zero of=/mnt/labdata/big bs=1M count=50 status=none; sync
echo "after writing 50 MB:"; df -h /mnt/labdata | tail -1 | cut -c1-70; ls -ls disk1.img | awk '{print "image allocated KB="$1}'
echo "--- fstab: by UUID, with nofail"
echo "UUID=$UUID /mnt/labdata ext4 defaults,nofail 0 2" | sudo tee -a /etc/fstab >/dev/null
sudo umount /mnt/labdata; echo "mounted after umount? $(findmnt -n /mnt/labdata >/dev/null && echo yes || echo no)"
sudo mount -a; echo "mounted after mount -a? $(findmnt -n /mnt/labdata >/dev/null && echo yes || echo no)"
echo "--- a bad fstab line, checked before reboot"
echo "UUID=00000000-dead-beef-0000-000000000000 /mnt/ghost ext4 defaults 0 2" | sudo tee -a /etc/fstab >/dev/null
sudo findmnt --verify 2>&1 | grep -E "\[E\]|\[W\]" | cut -c1-120
sudo sed -i '/00000000-dead-beef/d' /etc/fstab
echo "--- grow the disk, then the filesystem, while mounted"
sudo umount /mnt/labdata; sudo losetup -d $LOOP
truncate -s 400M disk1.img
LOOP=$(sudo losetup --find --show disk1.img); sudo mount $LOOP /mnt/labdata
echo "image is 400M, filesystem says: $(df -h /mnt/labdata | tail -1 | awk '{print $2}')"
sudo resize2fs $LOOP 2>&1 | grep "now"
echo "after resize2fs: $(df -h /mnt/labdata | tail -1 | awk '{print $2}'); big still there: $(ls -s /mnt/labdata/big | awk '{print $1}') KB"
echo "--- find what ate the space"
sudo mkdir -p /mnt/labdata/logs /mnt/labdata/cache /mnt/labdata/app; sudo dd if=/dev/zero of=/mnt/labdata/logs/huge.log bs=1M count=120 status=none
sudo dd if=/dev/zero of=/mnt/labdata/cache/c1 bs=1M count=20 status=none; echo x | sudo tee /mnt/labdata/app/a >/dev/null
df -h /mnt/labdata | tail -1 | awk '{print "Used",$3,"of",$2,"("$5")"}'
sudo du -x -h --max-depth=1 /mnt/labdata | sort -h | tail -4
sudo umount /mnt/labdata; sudo losetup -d $LOOP; sudo sed -i "\|$UUID|d" /etc/fstab; sudo rmdir /mnt/labdata; cd /; rm -rf /tmp/s11
echo "cleanup: loop devices=$(losetup -a | wc -l) fstab lines with labdata=$(grep -c labdata /etc/fstab)"
```

**[RAN]**

```
NAME     SIZE TYPE FSTYPE  MOUNTPOINTS
fd0        4K disk         
sda        6G disk         
├─sda1     5G part ext4    /
├─sda14    4M part         
├─sda15  106M part vfat    /boot/efi
└─sda16  913M part ext4    /boot
sr0       54K rom  iso9660 
Filesystem     Type  Size  Used Avail Use% Mounted on
/dev/sda1      ext4  4.8G  2.2G  2.6G  46% /
/dev/sda16     ext4  881M   64M  756M   8% /boot
Filesystem     Inodes IUsed  IFree IUse% Mounted on
/dev/sda1      655360 88067 567293   14% /
LABEL=cloudimg-rootfs	/	 ext4	discard,commit=30,errors=remount-ro	0 1
LABEL=BOOT	/boot	ext4	defaults	0 2
LABEL=UEFI	/boot/efi	vfat	umask=0077	0 1
/dev/sda1 ext4   rw,relatime,discard,errors=remount-ro,commit=30
/dev/sr0: BLOCK_SIZE="2048" LABEL="cidata" TYPE="iso9660"
/dev/sda16: LABEL="BOOT" UUID="57ca1e72-7b1f-4185-ac6f-14411cb96695" BLOCK_SIZE="4096" TYPE="ext4" PARTUUID="9e2570c4-f1
/dev/sda15: LABEL_FATBOOT="UEFI" LABEL="UEFI" UUID="5FA9-57B3" BLOCK_SIZE="512" TYPE="vfat" PARTUUID="040fb66c-d035-4bb4
--- a new 'disk': a 200 MB file used as a block device
allocated KB=0 apparent bytes=209715200
loop device: /dev/loop0
mkfs exit=0
/dev/loop0: LABEL="labdata" UUID="eaa5b52e-a156-411c-9304-1cb595250ee5" BLOCK_SIZE="4096" TYPE="ext4"
Filesystem     Type  Size  Used Avail Use% Mounted on
/dev/loop0     ext4  172M   24K  158M   1% /mnt/labdata
Filesystem     Inodes IUsed IFree IUse% Mounted on
/dev/loop0      51200    11 51189    1% /mnt/labdata
Inode count:              51200
Block count:              51200
Reserved block count:     2560
after writing 50 MB:
/dev/loop0      172M   51M  108M  32% /mnt/labdata
image allocated KB=67804
--- fstab: by UUID, with nofail
mounted after umount? no
mounted after mount -a? yes
--- a bad fstab line, checked before reboot
   [E] unreachable on boot required target: No such file or directory
   [E] unreachable on boot required source: UUID=00000000-dead-beef-0000-000000000000
   [W] your fstab has been modified, but systemd still uses the old version;
--- grow the disk, then the filesystem, while mounted
image is 400M, filesystem says: 172M
The filesystem on /dev/loop0 is now 102400 (4k) blocks long.
after resize2fs: 359M; big still there: 51200 KB
--- find what ate the space
Used 191M of 359M (56%)
16K	/mnt/labdata/lost+found
21M	/mnt/labdata/cache
121M	/mnt/labdata/logs
191M	/mnt/labdata
cleanup: loop devices=0 fstab lines with labdata=0
```

**How to read it.**

- **The disk:** `sda` 6 GB with four partitions, as in section 4; `sr0` is the small CD-like device that holds the first-boot settings for `cloud-init` (label `cidata`; my reading). `fd0` is an empty virtual floppy. **The root is mounted by `LABEL=cloudimg-rootfs`** in `/etc/fstab` with `discard,commit=30,errors=remount-ro`: `errors=remount-ro` makes the kernel mount the filesystem read-only if it detects an error, instead of carrying on and damaging data (from the option's name; I did not test it).
- **Root has 14% of its inodes used** and 46% of its space.
- **A file as a disk:** `truncate -s 200M` makes a **sparse file**: 200 MB apparent size, **0 KB allocated**. `losetup` presents it as `/dev/loop0`, a block device (module 6). `mkfs.ext4` formats it, and `blkid` prints a **UUID** and the label. After we wrote 50 MB, the image has **67 804 KB** allocated: only the used blocks cost real space (50 MB of data plus the filesystem's own structures; I did not break down the rest).
- **Capacity:** the filesystem reports **172 MB** of a 200 MB device (the rest is the filesystem's own structures such as the inode tables and journal; I did not measure each). **2560 reserved of 51200 blocks: 5%.**
- **`fstab`:** after `umount`, the mount is gone; **`mount -a`** mounts everything in `fstab`, which is what boot does. If it works here, boot will mount it too.
- **`findmnt --verify`** reads `fstab` **before** a reboot and flags problems: here the UUID that does not exist and the missing mount point (`[E]`). The `[W]` says systemd still uses the **old** version of `fstab` until `daemon-reload`: `systemd` turns `fstab` lines into `.mount` units, and caches them, like any unit. (The wording of the warning, cut at 120 characters in my output, continues with `use 'systemctl daemon-reload' to reload`.)
- **Growing:** after the image becomes 400 MB, the filesystem **still says 172 MB** until `resize2fs` runs. It then reports **359M**, **with the data intact**, and while the filesystem was mounted.
- **Finding the space hog:** `du -x -h --max-depth=1 | sort -h` lists the folders by size: `logs` (121 MB) is the culprit. `-x` stays on one filesystem. This is the first command to run when a disk fills.

### Lab 9: LVM: pool, grow, snapshot

*Needs sudo. **Changes the system**: installs `lvm2` if it is missing (it was installed on the VM at this point by my first attempt; a fresh Ubuntu server image may need it), creates two loop devices and a volume group, removes everything at the end.*

```bash
command -v lvcreate >/dev/null || sudo DEBIAN_FRONTEND=noninteractive apt-get install -y -qq lvm2 >/dev/null 2>&1
mkdir -p /tmp/s11g && cd /tmp/s11g
truncate -s 300M pv1.img; truncate -s 300M pv2.img
L1=$(sudo losetup --find --show pv1.img); L2=$(sudo losetup --find --show pv2.img); echo "loops: $L1 $L2"
sudo pvcreate -q $L1 $L2 2>&1 | tail -2
sudo vgcreate -q labvg $L1 2>&1 | tail -1
sudo vgs --units m --noheadings -o vg_name,pv_count,lv_count,vg_size,vg_free | sed 's/^ *//'
sudo lvcreate -q -L 100M -n data labvg 2>&1 | tail -1
sudo lvs --units m --noheadings -o lv_name,vg_name,lv_size,lv_path | sed 's/^ *//'
ls -l /dev/labvg/data | awk '{print $9,$10,$11}'
sudo mkfs.ext4 -q /dev/labvg/data; sudo mkdir -p /mnt/lv; sudo mount /dev/labvg/data /mnt/lv
echo "size now: $(df -h /mnt/lv | tail -1 | awk '{print $2}')"
echo "--- grow into free space, online"
sudo lvextend -q -r -L +100M /dev/labvg/data 2>&1 | grep "now"
echo "size after: $(df -h /mnt/lv | tail -1 | awk '{print $2}')"
echo "--- the group is nearly full: try to grow by 250M"
sudo vgs --units m --noheadings -o vg_free | sed 's/^ *//' | xargs echo "VG free:"
sudo lvextend -q -r -L +250M /dev/labvg/data 2>&1 | tail -1 | cut -c1-110
echo "--- add the second disk to the group, then grow"
sudo vgextend -q labvg $L2 2>&1 | tail -1
sudo vgs --units m --noheadings -o pv_count,vg_size,vg_free | sed 's/^ *//' | xargs echo "pvs, size, free:"
sudo lvextend -q -r -L +250M /dev/labvg/data 2>&1 | grep "now"
echo "size after: $(df -h /mnt/lv | tail -1 | awk '{print $2}')"
echo "--- a snapshot"
echo original | sudo tee /mnt/lv/file.txt >/dev/null
sudo lvcreate -q -s -L 50M -n snap labvg/data 2>&1 | tail -1
echo changed | sudo tee /mnt/lv/file.txt >/dev/null
sudo mkdir -p /mnt/snap; sudo mount -o ro /dev/labvg/snap /mnt/snap
echo "live: $(cat /mnt/lv/file.txt)   snapshot: $(cat /mnt/snap/file.txt)"
sudo lvs --noheadings -o lv_name,origin,lv_size | sed 's/^ *//'
sudo umount /mnt/snap
sudo lvremove -q -f labvg/snap 2>&1 | tail -1
sudo umount /mnt/lv; sudo lvremove -q -f labvg/data 2>&1 | tail -1; sudo vgremove -q -f labvg 2>&1 | tail -1; sudo pvremove -q $L1 $L2 2>&1 | tail -2
sudo losetup -d $L1 $L2; sudo rmdir /mnt/lv /mnt/snap; cd /; rm -rf /tmp/s11g
echo "cleanup: loops=$(losetup -a | wc -l) volume groups=$(sudo vgs --noheadings 2>/dev/null | wc -l)"
```

**[RAN]**

```
loops: /dev/loop0 /dev/loop1
  Physical volume "/dev/loop0" successfully created.
  Physical volume "/dev/loop1" successfully created.
  Volume group "labvg" successfully created
labvg   1   0 296.00m 296.00m
  Logical volume "data" created.
data labvg 100.00m /dev/labvg/data
/dev/labvg/data -> ../dm-0
size now: 90M
--- grow into free space, online
The filesystem on /dev/mapper/labvg-data is now 51200 (4k) blocks long.
size after: 184M
--- the group is nearly full: try to grow by 250M
VG free: 96.00m
  Insufficient free space: 63 extents needed, but only 24 available
--- add the second disk to the group, then grow
  Volume group "labvg" successfully extended
pvs, size, free: 2 592.00m 392.00m
The filesystem on /dev/mapper/labvg-data is now 115712 (4k) blocks long.
size after: 423M
--- a snapshot
  Logical volume "snap" created.
live: changed   snapshot: original
data        452.00m
snap data    52.00m
  Logical volume "snap" successfully removed.
  Logical volume "data" successfully removed.
  Volume group "labvg" successfully removed
  Labels on physical volume "/dev/loop0" successfully wiped.
  Labels on physical volume "/dev/loop1" successfully wiped.
cleanup: loops=0 volume groups=0
```

**How to read it.**

- **Layers:** two 300 MB files became two PVs; one PV became the VG `labvg` of **296 MB** (the group's space is counted in **extents**, the chunks LVM hands out. The numbers imply 4 MB each: the failed command asked for 250 MB and says `63 extents needed`, and an earlier run said `Rounding size ... to 252.00 MiB`, which is 63 × 4; the 24 free extents are the 96 MB of free space. I did not look up the setting). A 100 MB **LV** `data` appears as `/dev/labvg/data`, a link to `/dev/dm-0`: the kernel's **device mapper** (module 6) presents each LV as a block device.
- **Size 90M for a 100M volume:** the filesystem's own overhead.
- **Grow online:** `lvextend -r -L +100M` grew the volume and the filesystem **while it was mounted**: 90M became 184M.
- **When the pool is full:** asking for 250M more fails with `Insufficient free space: 63 extents needed, but only 24 available`. Nothing breaks. The fix is to **give the group another disk**: `vgextend` makes the group 592 MB with 392 MB free, and the same `lvextend` now works: **423M**.
- **Snapshot:** after `lvcreate -s`, the live volume says `changed`, the snapshot still shows `original`: a frozen view. The snapshot's size is **52 MB**: that is the space it may use to store changed blocks, not a copy of 452 MB. (If changes exceed it, the snapshot becomes invalid; general knowledge, I did not test that.)

### Lab 10: The same limits, two ways: systemd and minibox

*Needs sudo, in the minibox VM (it only runs a container for a few seconds, as in module 8) and in the throwaway VM.*

```bash
# in the minibox VM (it ran as /tmp/mb.sh)
cd ~/minibox
sudo ./build/minibox run --mem 64M --pids 20 --cpu 50 rootfs /bin/sleep 12 >/tmp/mbout.txt 2>&1 &
sleep 3
ls /sys/fs/cgroup | grep -E '^(minibox|system.slice|user.slice|init.scope)$' | tr '\n' ' '; echo
D=$(ls -d /sys/fs/cgroup/minibox/*/ | head -1); echo "minibox cgroup: ${D#/sys/fs/cgroup}"
echo "memory.max=$(cat $D/memory.max) pids.max=$(cat $D/pids.max) cpu.max=$(cat $D/cpu.max)"
systemd-cgls --no-pager /minibox 2>&1 | head -6 | cut -c1-90
wait; head -3 /tmp/mbout.txt | cut -c1-110; rm -f /tmp/mbout.txt
```

```bash
# in the throwaway VM
sudo systemd-run --quiet --unit=cmp --property=MemoryMax=64M --property=TasksMax=20 --property=CPUQuota=50% --property=MemorySwapMax=0 --collect /bin/sleep 20
G=/sys/fs/cgroup/system.slice/cmp.service
echo "memory.max=$(cat $G/memory.max) memory.swap.max=$(cat $G/memory.swap.max) pids.max=$(cat $G/pids.max) cpu.max=$(cat $G/cpu.max)"
sudo systemctl stop cmp
```

**[RAN]**

```
init.scope minibox system.slice user.slice 
minibox cgroup: /minibox/41744/
memory.max=67108864 pids.max=20 cpu.max=50000 100000
CGroup /minibox:
└─41744
  └─41744 /bin/sleep 12
[parent] child's pid on the host: 41744
[parent] cgroup: /sys/fs/cgroup/minibox/41744
[child] my pid inside the namespace: 1
```

```
memory.max=67108864 memory.swap.max=0 pids.max=20 cpu.max=50000 100000
```

Afterwards, on the minibox VM: `git status` clean, `rootfs/tmp` empty, no container cgroups left. (My first attempt wrote `./minibox` instead of `./build/minibox`: it failed, and the output showed an empty cgroup folder. The binary is in `build/`.)

**How to read it.**

- **`/sys/fs/cgroup` has four folders at the top: `init.scope`, `system.slice`, `user.slice` (systemd's) and `minibox`**: minibox's own folder is a **sibling of systemd's slices**, created directly under the cgroup root by `cgroup_setup` (below). systemd's tool `systemd-cgls` can draw it: the container's process appears under `/minibox/41538`.
- **The limits are identical:** `--mem 64M --pids 20 --cpu 50` gave `67108864`, `20` and `50000 100000`; systemd's `MemoryMax=64M TasksMax=20 CPUQuota=50%` gave the same three numbers. minibox's `--mem 64M` and systemd's `MemoryMax=64M` write the same value into the same file.
- **systemd adds `memory.swap.max=0` only because I asked** (`MemorySwapMax=0`); minibox writes it always (below).
- The two tools have **the same job and the same kernel interface**; systemd adds a name, a restart policy, logs and ordering around it.

---

## 7. Where this shows up in minibox

Commit `46feebd`. minibox is, for these purposes, a tiny hand-made service manager for one program: it creates a cgroup, sets limits, starts a sandboxed process and cleans up.

| systemd feature | minibox | Where |
|---|---|---|
| The cgroup of a unit: `/system.slice/X.service` | the cgroup of a container: `/sys/fs/cgroup/minibox/<host pid>` | `CGROUP_ROOT` and `CGROUP_PARENT`: [`src/minibox.c` L34-35](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L34) |
| `MemoryMax=` | `memory.max` | [`cgroup_setup`, L270](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L270) |
| `MemorySwapMax=0` | `memory.swap.max` always `0` | [L272](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L272) |
| `TasksMax=` | `pids.max` | [L274](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L274) |
| `CPUQuota=` | `cpu.max` as `"<ms*1000> 100000"` | [L281](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L281) |
| The unit's processes are in its cgroup | the child is added to `cgroup.procs` as the last step | [L287](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L287) |
| `Restart`, `KillMode`, stop and clean up | `cgroup_cleanup` removes the cgroup folder, retrying until it is empty | [L350](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L350) |
| `NoNewPrivileges=yes` | `PR_SET_NO_NEW_PRIVS`, the first step of `sandbox` | [L516-517](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L516) |
| `CapabilityBoundingSet=` | `drop_capabilities` | [L426](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L426) |
| `SystemCallFilter=` | `install_seccomp` (an allowlist of 195 calls) | [L447](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L447) |
| `PrivateDevices=yes` | `setup_rootfs` mounts a small tmpfs on `/dev` with only a few device nodes | [L187-199](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L187) |
| `ProtectSystem`, a private view of the files | `pivot_root` into the Alpine rootfs | [L175](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L175) |
| Logs: the journal collects the service's output | minibox prints `[parent]` and `[child]` lines to its own terminal; it has no log of its own | `report`, [L327-348](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L327) |

What minibox **does not** have, and systemd does: restart on failure, a start limit, dependencies and ordering, timers, a log, a status command. That list is what separates a runtime from a service manager. It is also why a real deployment runs containers **under** systemd (or an orchestrator, in Kubernetes terms): the container runtime sets up the isolation, and something else supervises it. (My reading of how real deployments are arranged; I did not examine a container runtime.)

**The CI job** (`.github/workflows/ci.yml`, [lines 12-37](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/.github/workflows/ci.yml#L12)) has two jobs, `build` and `test`, on `ubuntu-24.04`. It installs `libseccomp-dev` with `apt-get` (module 10), builds, downloads the root filesystem with `tests/fetch-rootfs.sh`, and runs `tests/run.sh` with `sudo`. The tests create cgroups under `/sys/fs/cgroup` exactly as Lab 10 shows; since CI is green, the runner must have a usable cgroup v2 tree (I did not inspect the runner itself).

---

## 8. Review questions

**1. A new unit file is written and `systemctl start myapp` runs it. After a reboot it is not running. What was forgotten? And what runs after editing a unit file that is already loaded?**

*Answer:* `systemctl enable myapp` (or `enable --now`): `start` runs it now; `enable` creates the symlink that makes the boot start it (Lab 3). After editing a loaded unit, run `systemctl daemon-reload`, or systemd keeps using its old copy (Lab 3).

**2. A service with `Restart=on-failure` crashes at once, every time. What does systemd do in the end, and how does it get running again once fixed?**

*Answer:* It restarts it a few times; past the start limit, it stops trying and marks the unit `failed` ("Start request repeated too quickly", Lab 3). After the cause is fixed, run `systemctl reset-failed` and start it. A service stopped by hand with `systemctl stop` is never restarted.

**3. `MemoryMax=50M` and `MemoryHigh=50M` are not the same. What does each do, and where do the settings end up?**

*Answer:* `MemoryMax` is a hard limit: the unit's processes are killed by the OOM killer when they exceed it (Lab 4). `MemoryHigh` is a soft throttle: the processes are slowed, not killed. Both are written into the unit's cgroup (`memory.max`, `memory.high`), the same files as module 8.

**4. After a crash and a reboot, how are the errors from *before* the reboot shown? Which command, and when is it impossible?**

*Answer:* `journalctl -b -1 -p err` (previous boot, errors and worse). It is impossible if the journal is volatile (`Storage=volatile`, or `auto` with no `/var/log/journal` folder), because logs in `/run/log/journal` disappear at reboot. (I did not run `-b -1`: the VM had one boot.)

**5. The logical volume `data` is full, and `lvextend` says "Insufficient free space". What are the steps to add space without unmounting?**

*Answer:* Add a disk to the pool (`pvcreate` on it, then `vgextend VG DISK`), then `lvextend -r -L +SIZE VG/data`. `-r` grows the filesystem too (Lab 9).

---

## 9. Practical exercise

**Goal:** run a script as a managed service that can write to **one** folder on its own disk, nowhere else, with limits.

**Do this** (in the VM):

1. Make a 100 MB loop-backed ext4 filesystem and mount it on `/srv/exdata` through `/etc/fstab`, by UUID, with `nofail`. Check with `mount -a`.
2. Write a script that appends a line with the time to `/srv/exdata/out.txt` every second, and also tries `touch /etc/writer-test` each time.
3. Write `writer.service` that runs it, with `ProtectSystem=strict`, `ReadWritePaths=/srv/exdata`, `PrivateTmp`, `NoNewPrivileges`, `MemoryMax=30M`, `TasksMax=10`, `Restart=on-failure`, and make it wait for the mount.
4. **Predict first:** what will the journal say about `/etc/writer-test`, and will `out.txt` grow?
5. Check the cgroup limits and the exposure score. Clean up.

<details>
<summary>Solution (try first)</summary>

```bash
mkdir -p /tmp/ex11 && cd /tmp/ex11
truncate -s 100M exdisk.img; LOOP=$(sudo losetup --find --show exdisk.img)
sudo mkfs.ext4 -q -L exdata $LOOP; UUID=$(sudo blkid -s UUID -o value $LOOP)
sudo mkdir -p /srv/exdata
echo "UUID=$UUID /srv/exdata ext4 defaults,nofail 0 2" | sudo tee -a /etc/fstab >/dev/null
sudo systemctl daemon-reload; sudo mount -a; findmnt -no SOURCE,FSTYPE /srv/exdata
sudo tee /usr/local/bin/writer.sh >/dev/null <<'XEOF'
#!/bin/bash
while true; do
  echo "$(date +%T) ok" >> /srv/exdata/out.txt
  touch /etc/writer-test 2>&1 | head -1
  sleep 1
done
XEOF
sudo chmod 755 /usr/local/bin/writer.sh
sudo tee /etc/systemd/system/writer.service >/dev/null <<'XEOF'
[Unit]
Description=Writer (exercise)
RequiresMountsFor=/srv/exdata

[Service]
ExecStart=/usr/local/bin/writer.sh
Restart=on-failure
ProtectSystem=strict
ReadWritePaths=/srv/exdata
PrivateTmp=yes
NoNewPrivileges=yes
MemoryMax=30M
TasksMax=10

[Install]
WantedBy=multi-user.target
XEOF
sudo systemctl daemon-reload; T=$(date '+%F %T'); sudo systemctl start writer; sleep 4
echo "active=$(systemctl is-active writer)  lines in out.txt: $(wc -l < /srv/exdata/out.txt)"
journalctl -u writer --since "$T" --no-pager -o cat | sort | uniq -c | cut -c1-110
ls /etc/writer-test 2>&1 | cut -c1-60
G=/sys/fs/cgroup/system.slice/writer.service; echo "memory.max=$(cat $G/memory.max) pids.max=$(cat $G/pids.max)"
systemd-analyze security writer --no-pager 2>&1 | tail -1
# clean up
sudo systemctl stop writer; sudo rm -f /etc/systemd/system/writer.service /usr/local/bin/writer.sh; sudo systemctl daemon-reload
sudo umount /srv/exdata; sudo losetup -d $LOOP; sudo sed -i "\|$UUID|d" /etc/fstab; sudo rmdir /srv/exdata; cd /; rm -rf /tmp/ex11
```

**[RAN]** on the VM. Output:

```
/dev/loop0 ext4
active=active  lines in out.txt: 4
      1 Started writer.service - Writer (exercise).
      4 touch: cannot touch '/etc/writer-test': Read-only file system
ls: cannot access '/etc/writer-test': No such file or directory
memory.max=31457280 pids.max=10
→ Overall exposure level for writer.service: 8.9 EXPOSED :-(
```

The `RequiresMountsFor=` line (the local `systemd.unit(5)` says it "adds dependencies of type Requires= and After= for all mount units required to access the specified path") makes systemd mount `/srv/exdata` first. Step 4: the service **writes `out.txt`** (4 lines in 4 seconds) **and `/etc` is read-only**: every attempt to touch a file there fails with `Read-only file system`, and the journal captures the error (the script's own output, collected by journald), while the service keeps running. After cleanup nothing was left: no loop device, no `fstab` line, no unit.

**Score: 8.9 EXPOSED.** Five options are not enough for a good score: the lab's 12-line sandbox in Lab 5 reached 2.9, and this one did not use `ProtectHome`, `PrivateDevices`, `CapabilityBoundingSet`, `SystemCallFilter` or `DynamicUser`. The number was my own measurement of a unit I did not tune further; `ReadWritePaths` itself I only checked on this one unit.

</details>

---

## 10. Sources and what I checked

**Checked by running** on the throwaway VM and on the minibox VM: every output marked **[RAN]**. I removed all units, drop-ins, scripts, loop devices, mounts, `fstab` lines and the LVM objects; the cleanup lines in Labs 8 and 9 and the exercise printed zero leftovers. On the minibox VM, `git status` was clean and `rootfs/tmp` empty afterwards. I cannot remove from the journal the log entries my labs created; they stay in the VM's journal until it is deleted.

**Checked in man pages** (fetched or read on the VM, paraphrased):

- [systemd(1)](https://man7.org/linux/man-pages/man1/systemd.1.html) (the unit types), [systemd.unit(5)](https://man7.org/linux/man-pages/man5/systemd.unit.5.html) (search paths and precedence, `Wants`/`Requires`/`After`, drop-ins; the specifier table, read on the VM), [systemd.service(5)](https://man7.org/linux/man-pages/man5/systemd.service.5.html) (`Type=`, `Restart=`, `RestartSec=`), [systemd.target(5)](https://man7.org/linux/man-pages/man5/systemd.target.5.html), [systemd.timer(5)](https://man7.org/linux/man-pages/man5/systemd.timer.5.html), [systemctl(1)](https://man7.org/linux/man-pages/man1/systemctl.1.html), [systemd.resource-control(5)](https://man7.org/linux/man-pages/man5/systemd.resource-control.5.html), [systemd-analyze(1)](https://man7.org/linux/man-pages/man1/systemd-analyze.1.html).
- [systemd.exec(5)](https://man7.org/linux/man-pages/man5/systemd.exec.5.html): the fetch tool read only parts of this long page and summarised the rest, so I **read the descriptions of `NoNewPrivileges`, `ProtectSystem`, `ProtectHome`, `PrivateTmp`, `PrivateDevices`, `DynamicUser`, `CapabilityBoundingSet`, `ReadWritePaths` and `SystemCallFilter` in the VM's own copy of the man page** (systemd 255).
- [journalctl(1)](https://man7.org/linux/man-pages/man1/journalctl.1.html), [systemd-journald.service(8)](https://man7.org/linux/man-pages/man8/systemd-journald.service.8.html), [journald.conf(5)](https://man7.org/linux/man-pages/man5/journald.conf.5.html).
- [fstab(5)](https://man7.org/linux/man-pages/man5/fstab.5.html), [losetup(8)](https://man7.org/linux/man-pages/man8/losetup.8.html), [lvm(8)](https://man7.org/linux/man-pages/man8/lvm.8.html), [lvextend(8)](https://man7.org/linux/man-pages/man8/lvextend.8.html), [resize2fs(8)](https://man7.org/linux/man-pages/man8/resize2fs.8.html), [mkfs(8)](https://man7.org/linux/man-pages/man8/mkfs.8.html), [blkid(8)](https://man7.org/linux/man-pages/man8/blkid.8.html), [df(1)](https://man7.org/linux/man-pages/man1/df.1.html), [du(1)](https://man7.org/linux/man-pages/man1/du.1.html).

**A correction from checking.** The page-reading helper reported that the `Storage=` default of `journald.conf` is `persistent`. The man page on the VM says **`auto`** in the default namespace (and `persistent` only in other journal namespaces). I used the VM's page, and I trust it over the helper's summary. The helper's report was partly built from model summaries of long pages; I used it only where it quoted text, and checked the rest locally.

**Tried and did not help / mistakes of mine:**

- `%T` in a unit file expanded to `/tmp` (section 2, Lab 6).
- My first log queries returned lines from earlier runs, because the journal keeps history; I added a `--since` timestamp to each lab.
- In Lab 3 my first test of "edit without reload" read a unit that was not loaded in memory, so it showed no warning. The block now starts the unit first.
- `./minibox` instead of `./build/minibox` in Lab 10 (a failed first run).
- Lab 1 and Lab 6 outputs are from verbatim re-runs of the blocks shown, except that the clock and PIDs differ between runs.

**Not verified, so treat as background:**

- That `ssh.socket` starts `sshd` on the first connection (I read `TriggeredBy` and the unit state, but did not stop the service and connect).
- What `KillMode=process` and `errors=remount-ro` do beyond their names; the meaning of `●` and `○` in `list-dependencies`; why `cloud-final.service` took 45 s.
- The LVM extent size as a documented default (I derived 4 MB from the numbers), that `MemoryHigh` slows rather than kills (from the man page text via the helper; I did not run it), the 10%-of-disk default of `SystemMaxUse=`, and the syslog level names.
- That a snapshot becomes invalid if it fills; that XFS cannot shrink; that old init systems did not supervise services; how real container deployments are arranged.
- That `systemd` hands `/var/log/syslog` to `rsyslog` the way my diagram suggests.
- The `StartLimit*` option names were taken from my own unit file and from the output; I did not read their man page entry.
- RAID, `mdadm`, network filesystems, `ZFS`, and automatic mounting with `.mount` and `.automount` units were not covered.

*Next: [Module 12: Administration III: SSH and the firewall](12-admin-ssh-firewall.md).*
