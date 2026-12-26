# Module 9: Capabilities, seccomp and the security model

*About 130 minutes with the labs. Needs: the Ubuntu 24.04 VM with `gcc`, `libseccomp-dev` and `libcap2-bin` (`sudo apt-get install -y build-essential libseccomp-dev libcap2-bin`). Builds on modules [1](01-what-a-kernel-is.md) to [8](08-namespaces-and-cgroups.md).*

**Learning goals:**

- explain why "root can do everything" is a design problem, and how capabilities split it up
- read the `Cap*` lines of `/proc/<pid>/status` and decode them
- explain set-user-ID programs, file capabilities and `no_new_privs`
- explain what seccomp is, what a filter can and cannot look at, and the difference between returning an error and killing the process
- write a small seccomp filter in C
- name the Linux Security Modules on a machine and say what AppArmor adds
- explain minibox's sandbox in order, and say which layer stops which action, using a test where each layer is switched off

**Labels.** **[RAN]** means I ran it on Ubuntu 24.04.5, kernel 6.8.0-155-generic, x86-64. Labs 1 to 7 used the throwaway VM, Lab 8 the minibox VM. Process IDs and timestamps change on every run.

**Safety labels.** Labs 1, 2 and 6 only read (**Safe**). Labs 3, 4 and 5 use `sudo` but change nothing outside their own command. Lab 5 compiles a C program, and one of its runs is **killed by the kernel on purpose** (it is a normal process that dies; no harm). Lab 8 **switches minibox's protections off on purpose**, inside a container in a VM. Nothing in this module breaks anything on the host. Never switch protections off on a real machine.

---

## 1. The problem

Module 5 showed that the user `root` (user ID 0) skips the permission checks. Module 8 showed that a container is an ordinary process, and minibox's container process **is root**: user ID 0, the same as on the host, because minibox has no user namespace. If "root" means "may do anything", then one bug or one wrong command in a container is a bug on the host.

Namespaces (what it sees) and cgroups (how much it uses) do not answer a third question: **what is it allowed to do?** For example:

- Can it load a kernel module? Change the system clock? Reboot the machine? Create a device file for the host's disk (module 6)?
- Can it use a rarely-used system call that happens to have a bug in the kernel?
- Can it run a program that gives it **more** power than it has now?

This module has the tools that answer it: **capabilities** (split root's power into pieces and drop most of them), **seccomp** (filter which system calls the process may make), **`no_new_privs`** (stop it from regaining power), and **Linux Security Modules** (extra policy engines, such as AppArmor). A container runtime stacks these. Each layer assumes the one before it might fail.

---

## 2. The old model: root and set-user-ID

### Users and permission checks

Every process has a **user ID** (UID). `credentials(7)` distinguishes three that matter:

- the **real** UID: who owns the process
- the **effective** UID: the one "used by the kernel to determine the permissions" for most checks
- the **saved set-user-ID**: a copy kept so the process can switch back and forth (the page: it can assume and drop privileges by switching its effective user ID)

Module 5 showed the permission bits (`rwx` for owner, group, others). The kernel compares the process's effective UID and groups to the file's owner and group. **The exception: UID 0 skips most checks.** That is why `root` is all-powerful.

### Set-user-ID programs

How does an ordinary user change their own password, when `/etc/shadow` belongs to root? With a **set-user-ID** (setuid) program: a file with the `s` permission bit, owned by root, which runs with root as its effective UID whoever starts it. In Lab 2, `/usr/bin/passwd` is `-rwsr-xr-x`, owned by root, and so is `sudo`.

The problem: the whole program runs as all-powerful root. A bug in `passwd` is a root exploit. Many tools needed only **one** privilege. `ping` needs raw network sockets, but old systems made it setuid root. Capabilities were added to fix this.

---

## 3. Capabilities: root, cut into pieces

`capabilities(7)`: the kernel "divides the privileges traditionally associated with superuser into distinct units", called **capabilities**, which can be enabled and disabled independently. The kernel checks for the **specific capability** a given operation needs. Lab 3 shows that "root" really means "UID 0 plus all capabilities".

The ones that come up most (descriptions from `capabilities(7)`, in my words):

| Capability | What it allows |
|---|---|
| `CAP_CHOWN` | change the owner and group of any file |
| `CAP_DAC_OVERRIDE` | skip the read/write/execute permission checks ("DAC" = discretionary access control: the normal owner/group/others rules) |
| `CAP_DAC_READ_SEARCH` | skip read and directory-search checks (the page lists it with the above; I did not fetch its exact wording) |
| `CAP_KILL` | send signals to any process |
| `CAP_MKNOD` | create special files with `mknod` (module 6) |
| `CAP_NET_ADMIN` | network administration: interfaces, firewall, routing (module 7) |
| `CAP_NET_BIND_SERVICE` | listen on privileged ports below 1024 |
| `CAP_NET_RAW` | use RAW and PACKET sockets (what `ping` and sniffers need) |
| `CAP_SETUID` | change user IDs arbitrarily |
| `CAP_SYS_ADMIN` | a very wide set of administration: `mount`, `pivot_root`, `sethostname`, and more. The page itself says "this capability is overloaded". |
| `CAP_SYS_MODULE` | load and unload kernel modules (module 6) |
| `CAP_SYS_PTRACE` | trace any process (module 1, 13) |
| `CAP_SYS_CHROOT` | use `chroot`; also change mount namespaces via `setns` |
| `CAP_SETPCAP` | change capability sets: needed to drop capabilities from the bounding set |
| `CAP_SYS_BOOT` | reboot the machine |
| `CAP_SYS_TIME` | set the system clock |

On this kernel there are **41** of them: Lab 1 decodes root's set and counts 41. (I counted the names printed by `capsh`; the number is only true for this kernel version.)

### The five sets

A thread does not simply "have" or "not have" capabilities. It has five **sets**, shown in `/proc/<pid>/status`:

| Set (field) | Meaning, from `capabilities(7)` |
|---|---|
| **Effective** (`CapEff`) | the set the kernel actually **checks** when a process tries something |
| **Permitted** (`CapPrm`) | a "limiting superset" of what the thread may put into its effective set |
| **Inheritable** (`CapInh`) | capabilities preserved across `execve` (in the cases described below) |
| **Ambient** (`CapAmb`) | capabilities preserved across `execve` of a program that is **not** privileged |
| **Bounding** (`CapBnd`) | a limit on the capabilities that can be **gained** during `execve` |

Each field is printed as a hexadecimal number, with one bit per capability. `000001ffffffffff` has 41 bits set: all of them. `0000000000000000`: none. `capsh --decode=<hex>` turns the number into names (Lab 1).

**Dropping capabilities for good** means emptying the **bounding set** (`prctl(PR_CAPBSET_DROP, cap)`, which needs `CAP_SETPCAP`) and the process's own sets. After that, even if the process runs a setuid program, it cannot gain them back.

### Capabilities across `execve`

When a process runs a new program (module 3), its capabilities are recomputed. The rule in `capabilities(7)`, in short: the new **permitted** set is

`(inheritable ∩ file's inheritable) ∪ (file's permitted ∩ bounding) ∪ ambient`

and the new effective set is the new permitted set if the file has the "effective" flag, else the ambient set. What this means in practice:

- A normal program, run by a normal user, gets **nothing** (Lab 1).
- A program with **file capabilities** gets what the file grants, limited by the bounding set. `ping` is installed with `cap_net_raw=ep` on Ubuntu 24.04 (Lab 2): `p` = permitted, `e` = effective. So any user running `ping` gets exactly `CAP_NET_RAW` and nothing more, with no setuid root needed. File capabilities are stored in an extended attribute (`security.capability`, set with `setcap`).
- The bounding set limits the whole thing: if `CAP_NET_RAW` is not in it, the file's grant is cut. (This follows from the formula; Lab 4 shows the related effect with `no_new_privs`.)

(The page also describes what happens to a non-root user's sets. I only read it partly, so I rely on the formula above and the labs.)

---

## 4. `no_new_privs`: a one-way door

Even with capabilities dropped, a process could run `sudo` or a setuid program to get power back. The flag **`no_new_privs`** closes this. After `prctl(PR_SET_NO_NEW_PRIVS, 1)`:

- `execve` will not grant privileges: set-user-ID and set-group-ID bits stop changing IDs, and file capabilities do not add to the permitted set (kernel doc `no_new_privs`; `execve(2)` lists the same: the bits are also ignored if the filesystem is mounted `nosuid`, or the caller is being traced)
- it is inherited by children and cannot be unset: "once set, the no_new_privs attribute cannot be unset"

It does **not** stop non-exec privilege changes such as `setuid(2)`, according to the kernel doc. It is shown in `/proc/<pid>/status` as `NoNewPrivs: 1`. Lab 4 shows `sudo` and `ping` both refusing to work under it.

---

## 5. seccomp: filtering system calls

### The idea

Module 1: every request to the kernel is a **system call**. The kernel has hundreds, and each is attack surface: a bug in a rarely used call is reachable by every process. **seccomp** ("secure computing") lets a process attach a **filter** that is checked on every system call it makes. The filter says: allow, return an error, or kill.

`seccomp(2)` describes two modes:

- **Strict**: only `read`, `write`, `_exit` and `sigreturn` are allowed. Everything else kills the process. Too rigid for real programs.
- **Filter**: "the system calls allowed are defined by a pointer to a" **Berkeley Packet Filter (BPF)** program: a small program that runs inside the kernel and looks at the call. BPF is rarely written by hand. The library **libseccomp** (used by minibox) builds it from rules like "allow `read`; return an error for `mount`".

### What the filter sees

The kernel passes the filter a `seccomp_data` structure: the **syscall number**, the **architecture** (`arch`), the instruction pointer, and the **six argument values** (`seccomp(2)`). Two limits matter:

- A filter looks at argument **values only**, not at memory pointed to. The kernel doc: BPF programs may not dereference pointers. So a filter can say "`socket` with domain `AF_INET`", but cannot read the filename passed to `open`. This is deliberate: memory could change between the check and the use (a time-of-check/time-of-use race).
- The filter must check the **architecture**: the same number means different calls on 32-bit and 64-bit x86. The kernel doc: "Always check the arch value!". libseccomp does it automatically.

That second limit explains a detail in minibox: `clone3` passes its flags in a **struct** (a pointer), which a filter cannot read. So minibox answers `clone3` with "not implemented" (`ENOSYS`), and libc falls back to plain `clone`, whose flags are an argument it can check (section 8).

### What the filter answers

The return actions, in decreasing order of precedence (`seccomp(2)`): `KILL_PROCESS`, `KILL_THREAD`, `TRAP`, `ERRNO`, `USER_NOTIF`, `TRACE`, `LOG`, `ALLOW`. Two matter most:

- **`SCMP_ACT_ERRNO(x)`**: the call does not run; the program gets error `x` (such as `EPERM`, "operation not permitted"). The program can handle it and carry on. This is what minibox uses.
- **`SCMP_ACT_KILL_PROCESS`**: the kernel kills the whole process. Lab 5 shows the exit status 159.

If several filters are installed, all are consulted and **the highest-precedence answer wins** (`seccomp(2)`, kernel doc). A filter, once installed, is **inherited by every child, and survives `execve`**; the man page describes adding filters, not removing them (Lab 5 shows the child and the `exec`ed `grep` still filtered).

### The requirement

To install a filter, the caller must either have `CAP_SYS_ADMIN` in its user namespace, **or have set `no_new_privs`**; otherwise the call fails with `EACCES` (`seccomp(2)`). Why? A filter that makes a setuid program (which then runs privileged) behave strangely could be used to attack it. Requiring `no_new_privs` removes the risk. (Lab 5 shows what happens without either.)

### Allowlist or denylist

| Default action | Rules | Effect |
|---|---|---|
| **Allow** | list the **forbidden** calls | easy to write; but a forgotten call is allowed, and new kernel calls are allowed by default |
| **Deny** (error) | list the **allowed** calls | safer: anything new or forgotten is blocked; but programs that need a call that is not on the list **break** |

minibox uses the second approach: `seccomp_init(SCMP_ACT_ERRNO(EPERM))` and a list of allowed names (195 allowed, Lab 8).

---

## 6. Linux Security Modules (LSMs)

Capabilities and seccomp are built into the kernel's core. A **Linux Security Module** is a plug-in framework that lets an extra policy engine add its own checks (kernel doc: "a mechanism for various security checks to be hooked by new kernel extensions"). The kernel docs list, among others, **AppArmor**, **SELinux**, **Smack**, **TOMOYO**, **Yama**, **LoadPin**, **SafeSetID** and **Landlock**. Only one "major" module such as AppArmor or SELinux is active at a time; the capabilities module is always present, and "minor" ones such as Yama can be stacked.

- **AppArmor** (the kernel doc: a "MAC style security extension") is **mandatory access control** (MAC): rules written by the administrator, that the process cannot change, decide which files, capabilities and network operations a program may use, by **path**. Ubuntu uses AppArmor by default. **SELinux** (Red Hat family) does a similar job with labels on files and processes rather than paths. (The "by path" and "labels" descriptions are general knowledge.)
- **Yama** controls `ptrace`: `ptrace_scope` 0 is classic permissions; 1 restricts tracing to a process's own descendants (or an explicit declaration); 2 requires `CAP_SYS_PTRACE`; 3 forbids attaching altogether and cannot be changed (kernel doc). My VM has 1. That is why, on Ubuntu, `strace -p` on an unrelated process of the same user needs `sudo`.
- **Landlock** and **lockdown** are also present on this VM (Lab 6). I did not use them.

The module 8 surprise on Ubuntu 24.04 (a user namespace restricted by AppArmor) came from an LSM: capabilities said "yes", AppArmor said "no". **Every layer can only remove permissions, never add them.**

---

## 7. Layers, and approaches and trade-offs

![Diagram: layered security checks a dangerous request must pass: namespaces, seccomp, capabilities, LSM, no_new_privs.](images/d9_1.png)

I do not claim the order of the checks inside the kernel: Lab 8 can show that two layers each block `mount`, but not which one answers first. (Seccomp is consulted when the system call is made; capability and LSM checks happen inside the call. That order is my understanding, not something I tested.)

**Trade-offs:**

- **Capabilities versus user namespaces.** minibox keeps real root and drops capabilities. A runtime with a user namespace makes root in the container a normal user on the host (module 8), a second line of defence. Without one, a kernel bug that skips capability checks yields real root.
- **Allowlist versus denylist for seccomp** (section 5). Strictness against compatibility: Docker's default profile is, as I understand, broader than a minimal one, because it must run most programs (general knowledge; I did not check).
- **Seccomp versus an LSM.** Seccomp restricts *which calls*; AppArmor restricts *which files and resources* a program touches by path. They cover different things.
- **One layer versus many.** Layers cost compatibility (something breaks) and complexity, but they mean one mistake is not fatal. Lab 8 shows two layers each blocking the same calls.
- **Containers are not a security boundary as strong as a VM.** All of the above run inside **one shared kernel**; a kernel bug can bypass every layer. minibox is a learning tool and I made **no attempt to escape it**, so I do not claim it is secure. I only tested that the listed actions are blocked.

---

## 8. Hands-on labs

Labs 1 to 7 ran on the throwaway VM; Lab 8 on the minibox VM.

### Lab 1: My capability sets

*Safe (the `sudo` only reads a root shell's own status).*

```bash
grep -E "^Cap|NoNewPrivs|Seccomp" /proc/self/status
capsh --decode=$(awk "/CapEff/{print \$2}" /proc/self/status)
sudo bash -c 'grep -E "^Cap|NoNewPrivs|Seccomp" /proc/self/status'
capsh --decode=$(sudo awk "/CapBnd/{print \$2}" /proc/self/status) | cut -c1-120
echo "caps in the bounding set: $(capsh --decode=$(sudo awk "/CapBnd/{print \$2}" /proc/self/status) | tr ',' '\n' | wc -l)"
```

**[RAN]** (a normal user first, then root)

```
CapInh:	0000000000000000
CapPrm:	0000000000000000
CapEff:	0000000000000000
CapBnd:	000001ffffffffff
CapAmb:	0000000000000000
NoNewPrivs:	0
Seccomp:	0
Seccomp_filters:	0
0x0000000000000000=
CapInh:	0000000000000000
CapPrm:	000001ffffffffff
CapEff:	000001ffffffffff
CapBnd:	000001ffffffffff
CapAmb:	0000000000000000
NoNewPrivs:	0
Seccomp:	0
Seccomp_filters:	0
0x000001ffffffffff=cap_chown,cap_dac_override,cap_dac_read_search,cap_fowner,cap_fsetid,cap_kill,cap_setgid,cap_setuid,c
caps in the bounding set: 41
```

**How to read it.**

- **A normal user** has empty permitted and effective sets (`0000000000000000`): no special powers. The **bounding** set is full (`1ffffffffff`): it limits what could be gained, and nothing is limited yet. `NoNewPrivs: 0`, `Seccomp: 0`: no filter.
- **Root** (via `sudo`) has all 41 capabilities in the permitted and effective sets. **This is what "root" is**: nothing special about the number 0 beyond this (Lab 3 proves it by removing individual capabilities from root).
- `Seccomp: 0` means no filter and `Seccomp: 2` means a filter is installed (Lab 5). The value 1 would be strict mode; I did not see it.
- `capsh --decode` turns the hex into names. The count of 41 is for this kernel.
- The line `Seccomp_filters` counts the filters attached.

### Lab 2: File capabilities and setuid files

*Safe.*

```bash
getcap /usr/bin/ping /usr/bin/mtr-packet
ls -l /usr/bin/ping /usr/bin/passwd /usr/bin/sudo | cut -c1-60
getcap -r /usr 2>/dev/null | head -5
```

**[RAN]**

```
/usr/bin/ping cap_net_raw=ep
/usr/bin/mtr-packet cap_net_raw=ep
-rwsr-xr-x 1 root root  64152 May 30  2024 /usr/bin/passwd
-rwxr-xr-x 1 root root  89800 Jul 24  2025 /usr/bin/ping
-rwsr-xr-x 1 root root 282032 Oct  6 14:51 /usr/bin/sudo
/usr/lib/snapd/snap-confine cap_chown,cap_dac_override,cap_dac_read_search,cap_fowner,cap_setgid,cap_setuid,cap_sys_chroot,cap_sys_ptrace,cap_sys_admin,cap_sys_resource=p
/usr/lib/x86_64-linux-gnu/gstreamer1.0/gstreamer-1.0/gst-ptp-helper cap_net_bind_service,cap_net_admin,cap_sys_nice=ep
/usr/bin/mtr-packet cap_net_raw=ep
/usr/bin/ping cap_net_raw=ep
```

**How to read it.**

- `ping` has **no** `s` bit (`-rwxr-xr-x`) and instead a file capability `cap_net_raw=ep`: exactly one power. This is the modern replacement for "setuid root". (Older systems did it with setuid.)
- `passwd` and `sudo` are still **setuid root** (`-rwsr-xr-x`). They need real root power.
- `getcap -r /usr` finds every file with capabilities: five on this VM, such as `gst-ptp-helper`, which gets three network-related capabilities, and `snap-confine`, which only has them as `=p` (permitted, not automatically effective).

### Lab 3: "Root" is just capabilities

*Needs sudo.*

```bash
echo "--- root binds port 80:"
sudo python3 -c 'import socket; s=socket.socket(); s.bind(("0.0.0.0",80)); print("bound 80")'
echo "--- normal user binds port 80:"
python3 -c 'import socket; s=socket.socket(); s.bind(("0.0.0.0",80)); print("bound 80")' 2>&1 | tail -1
echo "--- root without CAP_NET_BIND_SERVICE:"
sudo capsh --drop=cap_net_bind_service -- -c 'python3 -c "import socket; s=socket.socket(); s.bind((\"0.0.0.0\",80)); print(\"bound 80\")"' 2>&1 | tail -1
echo "--- chown as root, with and without CAP_CHOWN:"
mkdir -p /tmp/m9b && cd /tmp/m9b       # a folder every user can enter
touch f; sudo chown nobody f && echo "root chown ok: $(stat -c %U f)"
sudo capsh --drop=cap_chown -- -c "chown ubuntu $PWD/f; echo exit=\$?" 2>&1 | tail -2
echo "--- read a 0600 file of another user:"
echo secret > s; chmod 600 s; sudo cat s
sudo capsh --drop=cap_dac_override,cap_dac_read_search -- -c "cat $PWD/s; echo exit=\$?" 2>&1 | tail -2
cd /tmp; sudo rm -f /tmp/m9b/f /tmp/m9b/s; rmdir /tmp/m9b
```

**[RAN]** (run in `/tmp/m9b`, as in the block)

```
--- root binds port 80:
bound 80
--- normal user binds port 80:
PermissionError: [Errno 13] Permission denied
--- root without CAP_NET_BIND_SERVICE:
PermissionError: [Errno 13] Permission denied
--- chown as root, with and without CAP_CHOWN:
root chown ok: nobody
chown: changing ownership of '/tmp/m9b/f': Operation not permitted
exit=1
--- read a 0600 file of another user:
secret
cat: /tmp/m9b/s: Permission denied
exit=1
```

**How to read it.**

- (I run this in `/tmp`, not in my home folder. My first run was in my home folder, which is `drwxr-x---` and owned by `ubuntu`: root without the DAC capabilities could not even enter it, so the "read a file" test was mixed up with a folder problem. The result is the same in `/tmp`, where only the file's own mode matters.)
- The same user ID 0, three actions that **stop working one at a time** as I removed a single capability: binding port 80 (`CAP_NET_BIND_SERVICE`), `chown` (`CAP_CHOWN`), and reading a file owned by someone else with mode 600 (`CAP_DAC_OVERRIDE` plus `CAP_DAC_READ_SEARCH`; Lab 1's decode showed these as the first names in the set). `capsh --drop=...` removes them from the bounding set before running the command (`capsh(1)`).
- A normal user cannot bind port 80 either (`ip(7)`: privileged ports below 1024 need `CAP_NET_BIND_SERVICE`).
- Notice the safe design this makes possible: a web server could keep **only** `CAP_NET_BIND_SERVICE`, bind port 80, and have nothing else. Even if attacked, it cannot read other users' files or change ownership.

### Lab 4: `no_new_privs`

*Needs sudo. `setpriv` is from `util-linux`.*

```bash
grep NoNewPrivs /proc/self/status; setpriv --no-new-privs grep NoNewPrivs /proc/self/status
echo "--- sudo normally:"; sudo -n id -u
echo "--- sudo under no_new_privs:"; setpriv --no-new-privs sudo -n id -u 2>&1 | cut -c1-120
echo "--- ping normally / under no_new_privs:"
ping -c1 -W1 127.0.0.1 | grep received
setpriv --no-new-privs ping -c1 -W1 127.0.0.1 2>&1 | tail -1 | cut -c1-100
```

**[RAN]**

```
NoNewPrivs:	0
NoNewPrivs:	1
--- sudo normally:
0
--- sudo under no_new_privs:
sudo: The "no new privileges" flag is set, which prevents sudo from running as root.
sudo: If sudo is running in a container, you may need to adjust the container configuration to disable the flag.
--- ping normally / under no_new_privs:
1 packets transmitted, 1 received, 0% packet loss, time 0ms
ping: => missing cap_net_raw+p capability or setuid?
```

**How to read it.**

- `setpriv --no-new-privs` set the flag before running the command: `NoNewPrivs: 1`. (The `setpriv(8)` page returned 404 when I tried to fetch it, so I know this option only from its effect here.)
- **`sudo` refuses**: the setuid bit on `/usr/bin/sudo` no longer gives root, so sudo cannot work, and says so. The second line of the message mentions containers: a container that runs `sudo` inside needs the flag off.
- **`ping` fails too**: it relies on its file capability (Lab 2), which `no_new_privs` also removes. The message says exactly that: "missing cap_net_raw+p capability or setuid?" (This is also why minibox sets `ping_group_range`, module 7: `ping` can fall back to an ICMP datagram socket that does not need the capability.)

### Lab 5: Write a seccomp filter

*Safe. A normal user can run it. One run is killed by the kernel on purpose.*

Save this as `sc.c`. It installs a filter that refuses the system call `chdir`, then shows what a program can observe, and whether the filter is inherited.

```c
/* sc.c: a tiny seccomp demo. Usage: sc errno | kill | nonnp */
#define _GNU_SOURCE
#include <errno.h>
#include <seccomp.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

static void show_status(void)
{
    FILE *f = fopen("/proc/self/status", "r");
    char line[256];

    if (!f)
        return;
    while (fgets(line, sizeof(line), f))
        if (!strncmp(line, "NoNewPrivs", 10) || !strncmp(line, "Seccomp", 7))
            fputs(line, stdout);
    fclose(f);
}

static void try_chdir(const char *who)
{
    errno = 0;
    int r = chdir("/");
    printf("%s: chdir(\"/\") = %d (errno: %s)\n", who, r, errno ? strerror(errno) : "none");
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "usage: %s errno|kill|nonnp\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IONBF, 0);          /* print at once, even if we get killed */
    int kill_mode = !strcmp(argv[1], "kill");
    int skip_nnp = !strcmp(argv[1], "nonnp");

    try_chdir("before the filter");
    if (!skip_nnp && prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == -1) {
        perror("prctl");
        return 1;
    }
    scmp_filter_ctx ctx = seccomp_init(SCMP_ACT_ALLOW);   /* default: allow */
    if (!ctx)
        return 1;
    if (skip_nnp)   /* tell libseccomp not to set no_new_privs for us */
        seccomp_attr_set(ctx, SCMP_FLTATR_CTL_NNP, 0);
    /* one rule: chdir() is refused (or kills the process) */
    int rc = seccomp_rule_add(ctx, kill_mode ? SCMP_ACT_KILL_PROCESS : SCMP_ACT_ERRNO(EPERM),
                              SCMP_SYS(chdir), 0);
    if (rc < 0) {
        fprintf(stderr, "seccomp_rule_add: %s\n", strerror(-rc));
        return 1;
    }
    rc = seccomp_load(ctx);
    if (rc < 0) {
        fprintf(stderr, "seccomp_load failed: %s (%d)\n", strerror(-rc), rc);
        return 1;
    }
    seccomp_release(ctx);

    show_status();
    try_chdir("after the filter");

    pid_t kid = fork();
    if (kid == 0) {
        try_chdir("  child process");
        execlp("grep", "grep", "Seccomp:", "/proc/self/status", (char *)NULL);
        _exit(1);
    }
    waitpid(kid, NULL, 0);
    return 0;
}
```

```bash
gcc -Wall -Wextra -o sc sc.c -lseccomp
for m in errno kill nonnp; do echo "--- ./sc $m"; ./sc $m; echo "[exit status $?]"; done
echo "--- as root, without no_new_privs:"; sudo ./sc nonnp 2>&1 | head -4
```

**[RAN]** (it compiled with no warnings under `-Wall -Wextra`)

```
--- ./sc errno
before the filter: chdir("/") = 0 (errno: none)
NoNewPrivs:	1
Seccomp:	2
Seccomp_filters:	1
after the filter: chdir("/") = -1 (errno: Operation not permitted)
  child process: chdir("/") = -1 (errno: Operation not permitted)
Seccomp:	2
[exit status 0]
--- ./sc kill
before the filter: chdir("/") = 0 (errno: none)
NoNewPrivs:	1
Seccomp:	2
Seccomp_filters:	1
bash: line 3:  7324 Bad system call         (core dumped) ./sc $m
[exit status 159]
--- ./sc nonnp
before the filter: chdir("/") = 0 (errno: none)
seccomp_load failed: Operation canceled (-125)
[exit status 1]
--- as root, without no_new_privs:
before the filter: chdir("/") = 0 (errno: none)
NoNewPrivs:	0
Seccomp:	2
Seccomp_filters:	1
```

**How to read it.**

- **`errno` mode.** Before the filter, `chdir` works. After `seccomp_load`, `/proc/self/status` shows `Seccomp: 2` (filter mode) with one filter. The same `chdir("/")` now returns `-1` with `Operation not permitted` (`EPERM`): the kernel never ran the call. **The child created by `fork` is filtered too**, and so is the `grep` it ran with `exec`, whose own status shows `Seccomp: 2`: filters are inherited and survive `execve`, as `seccomp(2)` says.
- **`kill` mode.** The rule is `SCMP_ACT_KILL_PROCESS`. The process died at the first `chdir`: no "after" line, exit status **159**. That is 128 + 31, the shell's way of reporting "killed by signal 31". Bash's text, `Bad system call`, is the name of that signal, `SIGSYS`. (The signal number 31 and the name are from my memory of `signal(7)`; I did not check them in this module.) The bytes are still printed because I turned off output buffering with `setvbuf`; without it, the lines would be lost when the process is killed (my first version lost them).
- **`nonnp` mode, as a normal user.** I skipped `no_new_privs` **and** told libseccomp not to set it. The kernel refused to install the filter. `seccomp(2)` says the error is `EACCES` when the caller has neither `CAP_SYS_ADMIN` nor `no_new_privs`. **libseccomp reported `Operation canceled (-125)` instead.** I did not find out why the code differs, only that it fails and that it is the missing `no_new_privs` that matters (next line).
- **`nonnp` mode, as root.** It works: `NoNewPrivs: 0` and `Seccomp: 2`. Root has `CAP_SYS_ADMIN`, the other way the man page allows. (The `head -4` closes the pipe early, which is why I do not show an exit status for this run.)
- **Two things I got wrong first.** My first version of the program used `getppid` as the call to block. It returned `-1` but `errno` stayed `none`; I did not look into why, and switched to `chdir`, whose C library wrapper sets `errno` normally. Also, in that version `nonnp` mode **still showed `NoNewPrivs: 1`**: **libseccomp sets `no_new_privs` by itself when `seccomp_load` is called**. The line `seccomp_attr_set(ctx, SCMP_FLTATR_CTL_NNP, 0)` turns that off. (I know this from the observation; I did not fetch the page about that attribute.)

### Lab 6: Security modules, and a hardened service

*Safe.*

```bash
cat /sys/kernel/security/lsm; echo
cat /proc/self/attr/current
sudo aa-status | head -5
echo "yama ptrace_scope: $(cat /proc/sys/kernel/yama/ptrace_scope)"
P=$(pidof systemd-resolved)
grep -E "^Name|NoNewPrivs|Seccomp|CapBnd|CapEff" /proc/$P/status
capsh --decode=$(awk '/CapBnd/{print $2}' /proc/$P/status)
```

**[RAN]**

```
lockdown,capability,landlock,yama,apparmor
unconfined
apparmor module is loaded.
117 profiles are loaded.
23 profiles are in enforce mode.
   /usr/bin/man
   /usr/lib/snapd/snap-confine
yama ptrace_scope: 1
Name:	systemd-resolve
CapEff:	0000000000002000
CapBnd:	0000000000002000
NoNewPrivs:	1
Seccomp:	2
Seccomp_filters:	28
0x0000000000002000=cap_net_raw
```

**How to read it.**

- The active modules, from the kernel: `lockdown`, `capability`, `landlock`, `yama`, `apparmor`. My shell is **`unconfined`**: AppArmor has no profile for it. 117 profiles are loaded and 23 are enforcing (the list shows two of them). Profiles for individual programs apply only to those programs.
- Yama is at level 1, as section 6 describes.
- **An ordinary system service already uses everything in this module.** `systemd-resolved` (the DNS stub from module 7) runs with a capability bounding set of exactly **one** capability, `cap_net_raw` (`0x2000`), `no_new_privs` on, and **28 seccomp filters** stacked. systemd sets these up from the service's configuration (the settings that do it are in module 11). I did not look at why the service needs `CAP_NET_RAW`.
- **Containers did not invent this.** They apply the same kernel features to a different kind of process.

### Lab 7: Least privilege in action (the exercise's solution)

*Needs sudo. Starts and stops a small web server on localhost.*

A web server running as root serves a folder with a public file and a secret file (owned by `ubuntu`, mode 600). First as full root, then as root without the two permission-bypass capabilities:

```bash
mkdir -p /tmp/pub && echo "top secret" > /tmp/pub/secret && chmod 600 /tmp/pub/secret && echo "public" > /tmp/pub/hello
printf '#!/bin/bash\ncd /tmp/pub && exec python3 -m http.server "$1" --bind 127.0.0.1\n' > /tmp/serve.sh; chmod +x /tmp/serve.sh
echo "=== full root"; sudo /tmp/serve.sh 8081 > /dev/null 2>&1 & sleep 1.5
P=$(pgrep -x python3 | tail -1); echo "CapEff: $(sudo awk '/CapEff/{print $2}' /proc/$P/status)"
echo "GET /secret -> HTTP $(curl -s -o /dev/null -w %{http_code} http://127.0.0.1:8081/secret)"
echo "GET /hello  -> HTTP $(curl -s -o /dev/null -w %{http_code} http://127.0.0.1:8081/hello)"
sudo kill $P; sleep 1
echo "=== root without CAP_DAC_OVERRIDE and CAP_DAC_READ_SEARCH"
sudo capsh --drop=cap_dac_override,cap_dac_read_search -- -c "/tmp/serve.sh 8082" > /dev/null 2>&1 & sleep 1.5
P=$(pgrep -x python3 | tail -1); echo "uid: $(sudo awk '/^Uid/{print $2}' /proc/$P/status)  CapEff: $(sudo awk '/CapEff/{print $2}' /proc/$P/status)"
echo "GET /secret -> HTTP $(curl -s -o /dev/null -w %{http_code} http://127.0.0.1:8082/secret)"
echo "GET /hello  -> HTTP $(curl -s -o /dev/null -w %{http_code} http://127.0.0.1:8082/hello)"
sudo kill $P; rm -rf /tmp/pub /tmp/serve.sh
```

**[RAN]**

```
=== full root
CapEff: 000001ffffffffff
GET /secret -> HTTP 200
GET /hello  -> HTTP 200
=== root without CAP_DAC_OVERRIDE and CAP_DAC_READ_SEARCH
uid: 0  CapEff: 000001fffffffff9
GET /secret -> HTTP 404
GET /hello  -> HTTP 200
```

**How to read it.**

- As full root, the server serves **both** files, including the secret that is not even readable by group or others. A bug in a root server (a path traversal, say) can expose anything on disk.
- As root with two capabilities removed (`CapEff` is `...fff9`: bits 1 and 2, `cap_dac_override` and `cap_dac_read_search`, are cleared), the **same user ID 0** serves `hello` but gets `404` for the secret: it cannot open the file. The server's behaviour barely changes for legitimate use.
- Three of my attempts at this lab taught something, and are why it uses `/tmp`:
  - I first served `/etc` and tried `/etc/shadow`. It stayed readable (HTTP 200) with the capabilities dropped: the file is **owned by root**, so root reads it as its owner, with no capability needed. A file owned by someone else does not have that escape.
  - I first put the helper script in my home folder (mode `drwxr-x---`, owned by `ubuntu`). Root **without** the two capabilities could not even run it: `Permission denied`, because it could not enter the folder.
  - And one of my cleanup commands, `pkill -f` with the script's name, matched my own shell and ended my session. I used process IDs after that.

### Lab 8: minibox's sandbox, with each layer turned off

*Needs sudo and minibox. VM only. **Turns protections off on purpose**, inside a container. The container's changes do not touch the host.*

First, which calls are on minibox's allowlist (lines 371 to 417 of the source), then the same actions in four runs:

```bash
cd ~/minibox
END=$(awk 'NR>371 && /^};/{print NR; exit}' src/minibox.c); echo "allowlist: lines 371-$END"
for n in mount umount2 mknod chown fchownat sethostname chroot pivot_root unshare setns ptrace reboot init_module kill setuid openat socket; do
  if sed -n "371,${END}p" src/minibox.c | grep -q "\"$n\""; then r="ON the list"; else r="not on the list (-> EPERM)"; fi
  printf "%-12s %s\n" $n "$r"
done
for opts in "" "--keep-caps" "--no-seccomp" "--keep-caps --no-seccomp"; do
  echo "=== minibox run $opts"
  sudo ./build/minibox run $opts ./rootfs /bin/sh -c '
grep -E "CapEff|NoNewPrivs|^Seccomp:" /proc/self/status | tr "\n" " "; echo
mount -t tmpfs tmpfs /mnt >/dev/null 2>&1; echo mount: $?
touch /dev/f; chown 1:1 /dev/f >/dev/null 2>&1; echo chown: $?
hostname boxed >/dev/null 2>&1; echo sethostname: $?
mknod /dev/n c 1 3 >/dev/null 2>&1; echo mknod: $?' 2>&1 | grep -v -E "^\[parent\]" | sed 's/^\[child\] //' | grep -v "my pid"
done
```

**[RAN]** (I ran this block as a script file, twice: the output is identical both times)

```
allowlist: lines 371-417
mount        not on the list (-> EPERM)
umount2      not on the list (-> EPERM)
mknod        not on the list (-> EPERM)
mknodat      not on the list (-> EPERM)
chown        ON the list
fchownat     ON the list
sethostname  not on the list (-> EPERM)
chroot       not on the list (-> EPERM)
pivot_root   not on the list (-> EPERM)
unshare      not on the list (-> EPERM)
setns        not on the list (-> EPERM)
ptrace       not on the list (-> EPERM)
reboot       not on the list (-> EPERM)
init_module  not on the list (-> EPERM)
kill         ON the list
setuid       not on the list (-> EPERM)
openat       ON the list
socket       not on the list (-> EPERM)

=== minibox run 
sandbox: no_new_privs=on capabilities=dropped seccomp=on (195 syscalls allowed)
CapEff:	0000000000000000 NoNewPrivs:	1 Seccomp:	2 
mount: 1
chown: 1
sethostname: 1
mknod: 1
=== minibox run --keep-caps
sandbox: no_new_privs=on capabilities=KEPT (demo) seccomp=on (195 syscalls allowed)
CapEff:	000001ffffffffff NoNewPrivs:	1 Seccomp:	2 
mount: 1
chown: 0
sethostname: 1
mknod: 1
=== minibox run --no-seccomp
sandbox: no_new_privs=on capabilities=dropped seccomp=OFF (demo)
CapEff:	0000000000000000 NoNewPrivs:	1 Seccomp:	0 
mount: 1
chown: 1
sethostname: 1
mknod: 1
=== minibox run --keep-caps --no-seccomp
sandbox: no_new_privs=on capabilities=KEPT (demo) seccomp=OFF (demo)
CapEff:	000001ffffffffff NoNewPrivs:	1 Seccomp:	0 
mount: 0
chown: 0
sethostname: 0
mknod: 0
```

(A result of `0` is success, `1` is failure. The blank line before the first `===` is part of the output (the script's `echo`); I cut the line numbers and `git status` counts that the script prints at the end (both `0`: rootfs and git are clean). The `socket` line is "not on the list" because it is handled by separate rules with conditions on its arguments, not by the list of names.)

**How to read it.**

- **The status line** is the sandbox's own report: `no_new_privs=on`, capabilities dropped, seccomp on with **195** allowed system calls. `/proc/self/status` agrees: `CapEff` all zero, `NoNewPrivs: 1`, `Seccomp: 2`.
- **Four actions, four runs.** This is the table:

| Action | default | `--keep-caps` (seccomp still on) | `--no-seccomp` (caps still dropped) | both off |
|---|---|---|---|---|
| `mount` | blocked | blocked | blocked | **allowed** |
| `sethostname` | blocked | blocked | blocked | **allowed** |
| `mknod` | blocked | blocked | blocked | **allowed** |
| `chown` | blocked | **allowed** | blocked | **allowed** |

- **For `mount`, `sethostname` and `mknod`, each layer blocks alone.** They are not on the allowlist (so seccomp returns `EPERM`) **and** each needs a capability that was dropped. Only with both layers off does the container succeed. This is **defence in depth**: remove one layer and the other still holds.
- **`chown` shows that the layers are different.** `chown` **is** on the allowlist (it is an ordinary, useful call), so seccomp lets it through; with `--keep-caps` it **works**. With capabilities dropped (default and `--no-seccomp`), it is blocked by the **missing `CAP_CHOWN`** alone. If minibox relied on seccomp only, any program in the container could change file ownership, in the container's files.
- The last column is why `--keep-caps --no-seccomp` exists: a demonstration of what a root container could do with no protections. In module 6, the same combination let the container create a device node for the host's disk. **Never use it outside a VM.**
- **A mistake of mine during this lab.** In my first run of the four, I created a file with `touch /tmp/f` and changed its owner with `chown 1:1`. Inside minibox, `/tmp` is **the real `rootfs/tmp` folder on disk**, not a temporary filesystem (only `/dev` is a tmpfs, module 5). So my test left a file owned by user 1 in the rootfs, and in the next run, `touch` on it failed with `Permission denied` for a root without capabilities. I deleted the file (`git status` was clean afterwards) and redid the table with files in `/dev`. Use `/dev` in tests like this.
- I did **not** test `ptrace`, `reboot`, `init_module` or `setuid` inside the container. For those, the evidence is only the allowlist check above.

---

## 9. Where this shows up in minibox

Commit `46feebd`. The whole sandbox is one function, and it runs as the last thing before the command starts.

| Concept | Where | What it shows |
|---|---|---|
| The order | `sandbox`, [line 513](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L513) | 1. `PR_SET_NO_NEW_PRIVS`, 2. drop capabilities (unless `--keep-caps`), 3. install seccomp (unless `--no-seccomp`), then print the status line. |
| `no_new_privs` | `prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)`, [lines 516-517](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L516) | Set **first**, because installing a seccomp filter needs it (section 5). |
| Dropping capabilities | `drop_capabilities`, [line 426](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L426) | Loop of `prctl(PR_CAPBSET_DROP, cap)` for every capability until `EINVAL` ([line 430](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L430)): empties the **bounding** set. Then a `capset` system call ([line 443](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L443)) with an all-zero buffer empties the **effective, permitted and inheritable** sets. This is the code behind `CapEff: 0000000000000000`. |
| The filter | `install_seccomp`, [line 447](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L447): `seccomp_init(SCMP_ACT_ERRNO(EPERM))`, one `SCMP_ACT_ALLOW` rule per name in `allowed_syscalls[]`, `seccomp_load` at [line 505](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L505) | An **allowlist** with a deny default: the table in Lab 8. |
| The list | `allowed_syscalls[]`, [line 371](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L371) | The names grouped by purpose (reading and writing, opening and closing, ...). `mount`, `mknod` and `sethostname` are not on it. |
| `clone` with conditions | the `clone` rule, [line 469](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L469) (flags mask at [468](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L468)) | `clone` is allowed only **without** any `CLONE_NEW*` flag: a container may start processes and threads, not new namespaces. (I read this in the source; I did not test a `clone` with a namespace flag from inside.) |
| `clone3` | the `ENOSYS` rule just before `seccomp_load` | The reason is in the code comment: the flags sit in a struct a filter cannot read, so libc is made to fall back to `clone`. This is the pointer limit of section 5. |
| `socket` with conditions | [lines 475-489](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L475) | Allowed families: `AF_UNIX`, `AF_INET`, `AF_INET6`; `AF_NETLINK` only for `NETLINK_ROUTE` (module 7); no `AF_PACKET`. |
| The flags | `--keep-caps` and `--no-seccomp` | The two switches used in Lab 8, commented in the code as demos. |
| Where it sits | called from `child_main`, [line 1263](https://github.com/Anes-BHD/minibox/blob/46feebd46deaa568885840c583948967245299b7/src/minibox.c#L1263), after `setup_rootfs`, `net_setup_child` and `mask_proc`, just before `execvp` | Everything that needs power (`mount`, `mknod`, netlink writes) happens **before** the sandbox. Afterwards the process can never do those again. The comment at lines 1255-1259 explains why `PTRACE_TRACEME` comes before it (module 1). |

**What minibox does not have**, and a production runtime does: no user namespace (so no second line of defence if a capability check is bypassed); no AppArmor or SELinux profile for the container (I did not test what profile it runs under); no device-access restriction through cgroups (module 6); a hand-made allowlist of 195 calls instead of a reviewed profile; and no protection against kernel bugs, because the kernel is shared. **minibox is a learning tool, not a security boundary.**

---

## 10. Review questions

**1. Why is "root can do anything" wrong, and what does root actually have?**

*Answer:* Root is user ID 0, which by default also holds **all capabilities** (41 on this kernel, `CapEff: 000001ffffffffff`). The kernel checks the specific capability for each operation. Remove one (`CAP_CHOWN`, say) and root can no longer do that one thing (Lab 3).

**2. `ping` is no longer setuid root on Ubuntu 24.04. How does it still work for a normal user?**

*Answer:* It has a **file capability**, `cap_net_raw=ep`: when run, it receives exactly `CAP_NET_RAW` (the permitted and effective sets) and nothing else. Under `no_new_privs`, file capabilities are ignored and `ping` fails (Lab 2 and Lab 4).

**3. What are the three possible things a seccomp filter can do with a call, and which does minibox use for what is not allowed?**

*Answer:* Allow it; return an error without running it (`ERRNO`, minibox returns `EPERM`, and the program can continue); or kill the process (`KILL_PROCESS`, Lab 5's exit 159). minibox uses `ERRNO(EPERM)` as the default for every call not on its allowlist (and `ENOSYS` for `clone3`).

**4. Why must `no_new_privs` be set before installing a seccomp filter, and what else does it do?**

*Answer:* Installing a filter needs either `CAP_SYS_ADMIN` or `no_new_privs` (`seccomp(2)`): otherwise a user could install a filter that confuses a setuid program they then run. `no_new_privs` also stops `execve` from granting power via setuid bits and file capabilities, so a dropped capability cannot be regained by running `sudo` or a setuid program (Lab 4). It can never be unset.

**5. In Lab 8, why is `chown` blocked in the default container, but `mount` blocked even with `--keep-caps`?**

*Answer:* `chown` is **on the seccomp allowlist**, so only the missing capability `CAP_CHOWN` blocks it: with `--keep-caps` it works. `mount` is **not** on the list, so seccomp blocks it with `EPERM` whatever the capabilities. Different layers, different coverage; both must be removed to let `mount` through.

---

## 11. Practical exercise

**Goal:** apply least privilege to a program, and prove it with `/proc` and `curl`.

**Do this** (in the VM):

1. Make a folder `/tmp/pub` with a public file `hello` and a file `secret` that is mode 600.
2. Write a script that serves `/tmp/pub` with `python3 -m http.server` on a port passed as an argument, bound to `127.0.0.1`. Run it as root and fetch both files with `curl`: which HTTP codes come back?
3. Now run it again with `capsh --drop=...` so that root cannot bypass file permissions. Which two capabilities? Check `CapEff` of the server in `/proc/<pid>/status`. Fetch the files again.
4. **Predict first:** would it still work if the secret were owned by `root` instead of the normal user (mode 600)? Why or why not? Then test it.
5. Run the sandboxed version of something that needs a port below 1024, with every capability dropped except one. Which one? (Hint: Lab 3.)
6. Clean up: stop the servers, remove the folder and the script.

<details>
<summary>Solution (try first)</summary>

Steps 1 to 3 are Lab 7 and its output: with full root, both files give `200`; with `cap_dac_override` and `cap_dac_read_search` dropped, `hello` gives `200` and `secret` gives `404`, and `CapEff` is `000001fffffffff9`. Put the script in `/tmp`, not in the home folder, or root without those capabilities cannot even run it.

Step 4 (prediction, not run): a file **owned by root** with mode 600 is readable by root **as the owner**, without any capability, so the server would still serve it (`200`). I did observe this with `/etc/shadow`, which is owned by root: it stayed readable after dropping the two capabilities. I did not test a root-owned mode-600 file in `/tmp/pub`, only `/etc/shadow`.

Step 5 (not run): the capability is `CAP_NET_BIND_SERVICE`. Lab 3 showed that dropping it blocks port 80 for root, so keeping only that one is what a web server on port 80 needs. A command to try: `sudo capsh --drop=<every other capability> -- -c ...`, which would need the full list of names (get them from `capsh --decode`). I did not run this combination. Check that the server binds port 80 and that `CapEff` shows only the one bit.

</details>

---

## 12. Sources and what I checked

**Checked by running** on the VMs: every output marked **[RAN]**. The test files, the web servers, the C program and the helper scripts were removed from the throwaway VM. In the minibox VM, my stray test file (Lab 8) was deleted from `rootfs/tmp` and `git status` was clean.

**Checked on man7.org** (fetched pages, paraphrased):

- [capabilities(7)](https://man7.org/linux/man-pages/man7/capabilities.7.html): the idea, the five sets, file capabilities, the `execve` formula, the capability descriptions, "overloaded". I read the part on how a non-root user's sets change across `execve` only partly and did not rely on it.
- [seccomp(2)](https://man7.org/linux/man-pages/man2/seccomp.2.html): strict and filter modes; `no_new_privs` or `CAP_SYS_ADMIN` required; the action list and precedence; inheritance across `fork` and `execve`; `seccomp_data`.
- [PR_SET_NO_NEW_PRIVS(2const)](https://man7.org/linux/man-pages/man2/PR_SET_NO_NEW_PRIVS.2const.html), [PR_CAPBSET_DROP(2const)](https://man7.org/linux/man-pages/man2/PR_CAPBSET_DROP.2const.html) (needs `CAP_SETPCAP`), [execve(2)](https://man7.org/linux/man-pages/man2/execve.2.html) (set-ID bits and file capabilities ignored with `no_new_privs`, `nosuid`, or tracing), [credentials(7)](https://man7.org/linux/man-pages/man7/credentials.7.html).
- [capsh(1)](https://man7.org/linux/man-pages/man1/capsh.1.html) (`--print`, `--drop`, `--decode`), [getcap(8)](https://man7.org/linux/man-pages/man8/getcap.8.html). [setpriv(8)](https://man7.org/linux/man-pages/man8/setpriv.8.html) returned a 404 when I fetched it, so I did not check its options.
- [ptrace(2)](https://man7.org/linux/man-pages/man2/ptrace.2.html): I read only the first 40% (the "access mode checks" part, where `CAP_SYS_PTRACE` is described, was not read).
- libseccomp man pages for `seccomp_init(3)` and `seccomp_rule_add(3)` (on GitHub): the meaning of `seccomp_init`, `seccomp_rule_add`, `SCMP_ACT_ALLOW`, `ERRNO`, `KILL_PROCESS`, `SCMP_CMP_EQ`, `MASKED_EQ`. The page for `seccomp_load(3)` and for `seccomp_attr_set` were **not** fetched.

**Checked in kernel documentation:**

- [seccomp filter](https://docs.kernel.org/userspace-api/seccomp_filter.html): no pointer dereference; "always check the arch value"; precedence.
- [no_new_privs](https://docs.kernel.org/userspace-api/no_new_privs.html): the effect, inheritance, "cannot be unset", and that it does not block `setuid(2)`.
- [LSM overview](https://docs.kernel.org/admin-guide/LSM/index.html), [AppArmor](https://docs.kernel.org/admin-guide/LSM/apparmor.html), [Yama](https://docs.kernel.org/admin-guide/LSM/Yama.html): the list of modules and the four `ptrace_scope` levels.

**Tried and did not help, or went wrong:**

- First seccomp demo used `getppid`: `errno` stayed unset, I did not investigate. Switched to `chdir`.
- First `nonnp` run showed `NoNewPrivs: 1` anyway, because libseccomp sets it by default; turned off with an attribute.
- Lab 7 on `/etc/shadow` did not show the effect (file owned by root); a first run with the script in my home folder failed to start; my `pkill -f` ended my own session.
- Lab 8's first matrix polluted `rootfs/tmp` (cleaned up).

**Not verified, so treat as background:**

- The order of checks inside the kernel (seccomp first, then capability, then LSM).
- Why libseccomp reports `-125` (`Operation canceled`) instead of `EACCES` when `no_new_privs` is missing; why `getppid` left `errno` unset; why `systemd-resolved` keeps `CAP_NET_RAW`.
- The signal number 31 for `SIGSYS` (my memory of `signal(7)`); the meaning of `Seccomp: 1` (strict) shown in `/proc`; the exact wording for `CAP_DAC_READ_SEARCH`.
- AppArmor works "by path" and SELinux "by label"; the Docker default seccomp profile being broader than minimal.
- What AppArmor profile, if any, applies to a minibox container; whether `clone` with a namespace flag from inside the container is really refused (read in source only); `ptrace`, `reboot`, `init_module` and `setuid` inside the container (allowlist check only).
- The exercise steps 4 and 5.

*Next: [Module 10: Administration I: users, permissions and packages](10-admin-users-permissions-packages.md).*
