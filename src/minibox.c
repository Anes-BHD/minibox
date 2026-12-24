#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <linux/if_link.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/veth.h>
#include <net/if.h>
#include <sched.h>
#include <seccomp.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <linux/ptrace.h>   /* after <sys/ptrace.h>: it adds struct ptrace_syscall_info */
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/uio.h>
#include <sys/wait.h>

#define STACK_SIZE    (1024 * 1024)
#define CGROUP_ROOT   "/sys/fs/cgroup"
#define CGROUP_PARENT CGROUP_ROOT "/minibox"
#define NET_BRIDGE    "minibox0"   /* the virtual switch on the host (phase 6) */
#define NET_PREFIX    24           /* 10.200.0.0/24; the host (bridge) is 10.200.0.1 */

struct limits {
    const char *mem;   /* e.g. "64M" */
    const char *pids;  /* e.g. "20" */
    const char *cpu;   /* percent of one CPU, e.g. "50" */
};

struct child_args {
    const char *rootfs;
    char **argv;
    int sync_r;        /* child waits on this end of the pipe */
    int sync_w;        /* parent's end, the child must close its copy */
    int keep_caps;     /* demo switch: do NOT drop capabilities */
    int no_seccomp;    /* demo switch: do NOT install the syscall filter */
    int trace;         /* let the parent watch every syscall (--trace) */
    int net;           /* give the container a network card (--net) */
    unsigned ip_last;  /* the container is 10.200.0.<ip_last> */
};

static volatile sig_atomic_t g_child_pid;

/* _exit, not exit: in the child we must not flush buffers copied from the parent */
__attribute__((noreturn)) static void die(const char *what)
{
    perror(what);
    _exit(1);
}

__attribute__((noreturn)) static void usage(const char *prog)
{
    fprintf(stderr,
            "usage: %s run [--mem 64M] [--pids 20] [--cpu 50] [--keep-caps] [--no-seccomp]\n"
            "              [--trace] [--net] <rootfs> <command> [args...]\n"
            "--keep-caps and --no-seccomp switch a protection OFF. They exist only to\n"
            "demonstrate what each layer does.\n",
            prog);
    exit(2);
}

/* ---------- option checks ---------- */

/* 1 to 9 digits, at least one of them not zero */
static int is_positive(const char *s, size_t n)
{
    int nonzero = 0;

    if (n == 0 || n > 9)
        return 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return 0;
        if (s[i] != '0')
            nonzero = 1;
    }
    return nonzero;
}

static int is_number(const char *s)
{
    return is_positive(s, strlen(s));
}

static int is_size(const char *s)
{
    size_t n = strlen(s);

    if (n > 0 && strchr("KMG", s[n - 1]))
        n--;
    return is_positive(s, n);
}

static long cpu_max_percent(void)
{
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return (n > 0 ? n : 1) * 100;
}

/* ---------- small helpers ---------- */

static int make_path(char *out, size_t size, const char *dir, const char *file)
{
    int n = snprintf(out, size, "%s/%s", dir, file);

    if (n < 0 || (size_t)n >= size) {
        errno = ENAMETOOLONG;
        return -1;
    }
    return 0;
}

static int write_file(const char *path, const char *value)
{
    int fd = open(path, O_WRONLY);
    size_t len = strlen(value), done = 0;

    if (fd == -1)
        return -1;

    while (done < len) {
        ssize_t n = write(fd, value + done, len - done);
        if (n == -1) {
            if (errno == EINTR)
                continue;
            int saved = errno;
            close(fd);
            errno = saved;
            return -1;
        }
        done += (size_t)n;
    }
    close(fd);
    return 0;
}

/* ---------- root filesystem (phase 2) ---------- */

/* glibc has no wrapper for pivot_root, so we call the syscall directly */
static int sys_pivot_root(const char *new_root, const char *put_old)
{
    return syscall(SYS_pivot_root, new_root, put_old);
}

static void setup_rootfs(const char *rootfs)
{
    char old[PATH_MAX];

    if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) == -1)
        die("mount / private");

    if (mount(rootfs, rootfs, NULL, MS_BIND | MS_REC, NULL) == -1)
        die("bind mount rootfs");

    if (make_path(old, sizeof(old), rootfs, ".pivot_old") == -1)
        die("rootfs path");
    if (mkdir(old, 0700) == -1 && errno != EEXIST)
        die("mkdir .pivot_old");

    if (sys_pivot_root(rootfs, old) == -1)
        die("pivot_root");
    if (chdir("/") == -1)
        die("chdir /");

    if (umount2("/.pivot_old", MNT_DETACH) == -1)
        die("umount old root");
    rmdir("/.pivot_old");

    if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL) == -1)
        die("mount /proc");

    if (mount("tmpfs", "/dev", "tmpfs", MS_NOSUID, "mode=755") == -1)
        die("mount /dev");

    static const struct { const char *path; unsigned int maj, min; } devs[] = {
        { "/dev/null",    1, 3 },
        { "/dev/zero",    1, 5 },
        { "/dev/urandom", 1, 9 },
    };
    for (size_t i = 0; i < sizeof(devs) / sizeof(devs[0]); i++) {
        if (mknod(devs[i].path, S_IFCHR | 0666, makedev(devs[i].maj, devs[i].min)) == -1)
            die("mknod");
        chmod(devs[i].path, 0666);
    }
}

/*
 * /proc is not only a window, it is also a control panel of the HOST kernel.
 * Root inside the container owns those files, so even with no capabilities
 * it may write them (permission bits alone allow it). Two protections:
 *  - read-only bind mounts: files you can look at but not change
 *  - /dev/null on top: files you cannot even read
 * Must run after anything that still needs to write there, and before sandbox().
 */
static void mask_proc(void)
{
    static const char *const read_only[] = {
        "/proc/sys", "/proc/sysrq-trigger", "/proc/irq", "/proc/bus", "/proc/fs",
    };
    static const char *const hidden[] = {
        "/proc/kcore", "/proc/keys", "/proc/timer_list", "/proc/sched_debug",
    };

    for (size_t i = 0; i < sizeof(read_only) / sizeof(read_only[0]); i++) {
        if (access(read_only[i], F_OK) == -1)
            continue;  /* this kernel does not have it */
        if (mount(read_only[i], read_only[i], NULL, MS_BIND, NULL) == -1)
            die("bind mount in /proc");
        if (mount(NULL, read_only[i], NULL,
                  MS_BIND | MS_REMOUNT | MS_RDONLY | MS_NOSUID | MS_NODEV | MS_NOEXEC,
                  NULL) == -1)
            die("remount read-only in /proc");
    }
    for (size_t i = 0; i < sizeof(hidden) / sizeof(hidden[0]); i++) {
        if (access(hidden[i], F_OK) == -1)
            continue;
        if (mount("/dev/null", hidden[i], NULL, MS_BIND, NULL) == -1)
            die("hide a file in /proc");
    }
}

/* ---------- cgroups v2 (phase 3) ---------- */

static int cg_write(const char *cg, const char *file, const char *value, int required)
{
    char path[PATH_MAX];

    if (make_path(path, sizeof(path), cg, file) == -1 || write_file(path, value) == -1) {
        if (required)
            fprintf(stderr, "cgroup: cannot write '%s' to %s/%s: %s\n",
                    value, cg, file, strerror(errno));
        return -1;
    }
    return 0;
}

static int cgroup_setup(const char *cg, const struct limits *lim, pid_t pid)
{
    char value[64];

    /* controllers are switched on level by level, from the top down */
    write_file(CGROUP_ROOT "/cgroup.subtree_control", "+cpu +memory +pids");
    if (mkdir(CGROUP_PARENT, 0755) == -1 && errno != EEXIST) {
        fprintf(stderr, "cgroup: mkdir %s: %s\n", CGROUP_PARENT, strerror(errno));
        return -1;
    }
    write_file(CGROUP_PARENT "/cgroup.subtree_control", "+cpu +memory +pids");

    if (mkdir(cg, 0755) == -1) {
        fprintf(stderr, "cgroup: mkdir %s: %s\n", cg, strerror(errno));
        return -1;
    }

    if (lim->mem) {
        if (cg_write(cg, "memory.max", lim->mem, 1) == -1)
            return -1;
        cg_write(cg, "memory.swap.max", "0", 0);  /* no borrowing from the disk */
    }
    if (lim->pids && cg_write(cg, "pids.max", lim->pids, 1) == -1)
        return -1;
    if (lim->cpu) {
        /* "quota period": run at most quota microseconds per 100000 */
        int n = snprintf(value, sizeof(value), "%ld 100000", atol(lim->cpu) * 1000);
        if (n < 0 || (size_t)n >= sizeof(value))
            return -1;
        if (cg_write(cg, "cpu.max", value, 1) == -1)
            return -1;
    }

    /* last step: move the child into the cgroup */
    snprintf(value, sizeof(value), "%d", pid);
    return cg_write(cg, "cgroup.procs", value, 1);
}

/* value of a cgroup file: the first number, or the number after "key " */
static long read_stat(const char *cg, const char *file, const char *key)
{
    char path[PATH_MAX], buf[2048];
    const char *p = buf;

    if (make_path(path, sizeof(path), cg, file) == -1)
        return -1;
    int fd = open(path, O_RDONLY);
    if (fd == -1)
        return -1;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = '\0';

    if (key) {
        size_t klen = strlen(key);
        const char *line = buf;

        p = NULL;
        while (line && *line) {
            if (strncmp(line, key, klen) == 0 && line[klen] == ' ') {
                p = line + klen + 1;
                break;
            }
            line = strchr(line, '\n');
            if (line)
                line++;
        }
        if (!p)
            return -1;
    }
    return atol(p);
}

static void report(const char *cg)
{
    long pids = read_stat(cg, "pids.peak", NULL);
    long mem  = read_stat(cg, "memory.peak", NULL);
    long cpu  = read_stat(cg, "cpu.stat", "usage_usec");
    long thr  = read_stat(cg, "cpu.stat", "nr_throttled");
    long oom  = read_stat(cg, "memory.events", "oom_kill");

    printf("[parent] summary:");
    if (pids >= 0)
        printf(" peak_processes=%ld", pids);
    if (mem >= 0)
        printf(" peak_memory=%ldKiB", mem / 1024);
    if (cpu >= 0)
        printf(" cpu_time=%ldms", cpu / 1000);
    if (thr >= 0)
        printf(" throttled=%ld", thr);
    printf("\n");
    if (oom > 0)
        printf("[parent] the kernel OOM-killed %ld process(es) in this container\n", oom);
    fflush(stdout);
}

static void cgroup_cleanup(const char *cg)
{
    cg_write(cg, "cgroup.kill", "1", 0);  /* kill anything left inside (kernel 5.14+) */

    /* a cgroup folder can only be removed when it is empty */
    for (int i = 0; i < 50; i++) {
        if (rmdir(cg) == 0 || errno == ENOENT)
            return;
        usleep(10000);
    }
    fprintf(stderr, "warning: could not remove %s: %s\n", cg, strerror(errno));
}

/* ---------- sandbox (phase 4) ---------- */

/*
 * The syscalls the container may use. Everything else answers EPERM.
 * Sockets are allowed since phase 6: the container has its own network
 * namespace, so it can only talk through the card minibox gave it.
 * Names that do not exist on this CPU type are skipped (see install_seccomp).
 */
static const char *const allowed_syscalls[] = {
    /* reading and writing */
    "read", "write", "readv", "writev", "pread64", "pwrite64", "preadv", "pwritev",
    "preadv2", "pwritev2", "lseek", "sendfile", "copy_file_range", "splice", "tee",
    /* opening, closing, duplicating */
    "open", "openat", "openat2", "creat", "close", "close_range",
    "dup", "dup2", "dup3", "pipe", "pipe2", "fcntl", "flock", "ioctl",
    /* sizes, syncing */
    "fsync", "fdatasync", "ftruncate", "truncate", "fallocate", "fadvise64",
    /* looking at files and directories */
    "stat", "fstat", "lstat", "newfstatat", "statx", "access", "faccessat", "faccessat2",
    "readlink", "readlinkat", "getdents", "getdents64", "getcwd", "chdir", "fchdir",
    "statfs", "fstatfs",
    /* creating and changing files and directories */
    "mkdir", "mkdirat", "rmdir", "rename", "renameat", "renameat2", "link", "linkat",
    "unlink", "unlinkat", "symlink", "symlinkat", "chmod", "fchmod", "fchmodat",
    "chown", "fchown", "lchown", "fchownat", "umask",
    "utime", "utimes", "utimensat", "futimesat",
    /* waiting for things */
    "select", "pselect6", "poll", "ppoll", "epoll_create", "epoll_create1", "epoll_ctl",
    "epoll_wait", "epoll_pwait", "epoll_pwait2", "eventfd", "eventfd2",
    "inotify_init", "inotify_init1", "inotify_add_watch", "inotify_rm_watch",
    "timerfd_create", "timerfd_settime", "timerfd_gettime", "signalfd", "signalfd4",
    /* memory */
    "brk", "mmap", "munmap", "mremap", "mprotect", "madvise", "msync", "mincore",
    "mlock", "munlock",
    /* processes and threads (clone and clone3 have their own rules) */
    "fork", "vfork", "execve", "exit", "exit_group", "wait4", "waitid",
    "kill", "tkill", "tgkill", "getpid", "getppid", "gettid",
    "getpgid", "getpgrp", "setpgid", "getsid", "setsid",
    "getuid", "geteuid", "getgid", "getegid", "getgroups", "getresuid", "getresgid",
    "getpriority", "setpriority", "getrlimit", "setrlimit", "prlimit64", "getrusage",
    "prctl", "arch_prctl", "set_tid_address", "set_robust_list", "get_robust_list",
    "futex", "rseq", "getcpu", "capget",
    "sched_yield", "sched_getaffinity", "sched_setaffinity", "sched_getscheduler",
    "sched_getparam", "sched_get_priority_max", "sched_get_priority_min",
    /* signals */
    "rt_sigaction", "rt_sigprocmask", "rt_sigreturn", "rt_sigpending", "rt_sigsuspend",
    "rt_sigtimedwait", "sigaltstack", "pause", "alarm", "setitimer", "getitimer",
    /* time and system information */
    "nanosleep", "clock_nanosleep", "clock_gettime", "clock_getres", "gettimeofday",
    "time", "times", "getrandom", "uname", "sysinfo", "restart_syscall",
    /* sockets: these work on an fd that socket() already made (socket itself has rules below) */
    "connect", "bind", "listen", "accept", "accept4", "getsockname", "getpeername",
    "sendto", "recvfrom", "sendmsg", "recvmsg", "sendmmsg", "recvmmsg",
    "setsockopt", "getsockopt", "shutdown",
};

/* libseccomp returns a negative errno value instead of setting errno */
__attribute__((noreturn)) static void seccomp_die(const char *what, int rc)
{
    fprintf(stderr, "%s: %s\n", what, strerror(-rc));
    _exit(1);
}

static void drop_capabilities(void)
{
    /* 1. Empty the bounding set: no program started from now on can ever get a capability. */
    for (int cap = 0; cap < 64; cap++) {
        if (prctl(PR_CAPBSET_DROP, cap, 0, 0, 0) == -1) {
            if (errno == EINVAL)  /* past the last capability this kernel knows */
                break;
            die("PR_CAPBSET_DROP");
        }
    }

    /* 2. Empty this process's own sets too (effective, permitted, inheritable). */
    struct __user_cap_header_struct hdr;
    struct __user_cap_data_struct data[2];
    memset(&hdr, 0, sizeof(hdr));
    memset(data, 0, sizeof(data));
    hdr.version = _LINUX_CAPABILITY_VERSION_3;
    if (syscall(SYS_capset, &hdr, data) == -1)
        die("capset");
}

static int install_seccomp(void)
{
    /* the default answer for every syscall that is not on the list */
    scmp_filter_ctx ctx = seccomp_init(SCMP_ACT_ERRNO(EPERM));
    if (ctx == NULL)
        seccomp_die("seccomp_init", -ENOMEM);

    int rc, count = 0;

    for (size_t i = 0; i < sizeof(allowed_syscalls) / sizeof(allowed_syscalls[0]); i++) {
        int nr = seccomp_syscall_resolve_name(allowed_syscalls[i]);
        if (nr < 0)
            continue;  /* this name does not exist on this CPU type */
        rc = seccomp_rule_add(ctx, SCMP_ACT_ALLOW, nr, 0);
        if (rc < 0)
            seccomp_die(allowed_syscalls[i], rc);
        count++;
    }

    /* clone is allowed only if it asks for no new namespace: fork and threads are fine */
    const scmp_datum_t ns_flags = CLONE_NEWNS | CLONE_NEWCGROUP | CLONE_NEWUTS |
                                  CLONE_NEWIPC | CLONE_NEWUSER | CLONE_NEWPID | CLONE_NEWNET;
    rc = seccomp_rule_add(ctx, SCMP_ACT_ALLOW, SCMP_SYS(clone), 1,
                          SCMP_A0(SCMP_CMP_MASKED_EQ, ns_flags, 0));
    if (rc < 0)
        seccomp_die("clone rule", rc);
    count++;

    /*
     * socket(): only the families a normal program needs. No AF_PACKET (sniffing),
     * no other netlink kinds. AF_NETLINK is for "ip addr" and similar: reading only,
     * changing anything there needs CAP_NET_ADMIN, which we dropped.
     */
    static const int socket_domains[] = { AF_UNIX, AF_INET, AF_INET6 };
    for (size_t i = 0; i < sizeof(socket_domains) / sizeof(socket_domains[0]); i++) {
        rc = seccomp_rule_add(ctx, SCMP_ACT_ALLOW, SCMP_SYS(socket), 1,
                              SCMP_A0(SCMP_CMP_EQ, socket_domains[i]));
        if (rc < 0)
            seccomp_die("socket rule", rc);
    }
    rc = seccomp_rule_add(ctx, SCMP_ACT_ALLOW, SCMP_SYS(socket), 2,
                          SCMP_A0(SCMP_CMP_EQ, AF_NETLINK), SCMP_A2(SCMP_CMP_EQ, NETLINK_ROUTE));
    if (rc < 0)
        seccomp_die("socket netlink rule", rc);
    rc = seccomp_rule_add(ctx, SCMP_ACT_ALLOW, SCMP_SYS(socketpair), 1,
                          SCMP_A0(SCMP_CMP_EQ, AF_UNIX));
    if (rc < 0)
        seccomp_die("socketpair rule", rc);
    count += 2;

    /*
     * clone3 passes its flags inside a struct, which a filter cannot read.
     * "Not implemented" makes libc fall back to plain clone, which we can check.
     */
    rc = seccomp_rule_add(ctx, SCMP_ACT_ERRNO(ENOSYS), SCMP_SYS(clone3), 0);
    if (rc < 0)
        seccomp_die("clone3 rule", rc);

    rc = seccomp_load(ctx);
    if (rc < 0)
        seccomp_die("seccomp_load", rc);
    seccomp_release(ctx);
    return count;
}

/* the last thing the child does before it becomes the user's command */
static void sandbox(int keep_caps, int no_seccomp)
{
    /* no exec can gain privileges from now on (setuid files, file capabilities) */
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) == -1)
        die("PR_SET_NO_NEW_PRIVS");

    if (!keep_caps)
        drop_capabilities();

    int allowed = no_seccomp ? 0 : install_seccomp();

    printf("[child] sandbox: no_new_privs=on capabilities=%s",
           keep_caps ? "KEPT (demo)" : "dropped");
    if (no_seccomp)
        printf(" seccomp=OFF (demo)\n");
    else
        printf(" seccomp=on (%d syscalls allowed)\n", allowed);
    fflush(stdout);
}

/* ---------- tracer: a tiny strace (phase 5) ---------- */

#define MAX_TRACEES 512
#define STR_MAX     32    /* longest string or buffer we print */

/* what we know about one syscall, so we can print its arguments */
struct sc_info {
    const char *name;
    int nargs;          /* how many arguments to print */
    unsigned str_mask;  /* bit n set: argument n points to a text string */
    int buf_arg;        /* >= 0: this argument points to a buffer, the next one is its length */
};

#define S(n) (1u << (n))

static const struct sc_info sc_table[] = {
    { "read", 3, 0, -1 },          { "write", 3, 0, 1 },
    { "readv", 3, 0, -1 },         { "writev", 3, 0, -1 },
    { "pread64", 4, 0, -1 },       { "pwrite64", 4, 0, -1 },
    { "lseek", 3, 0, -1 },         { "close", 1, 0, -1 },
    { "open", 3, S(0), -1 },       { "openat", 4, S(1), -1 },
    { "stat", 2, S(0), -1 },       { "lstat", 2, S(0), -1 },
    { "fstat", 2, 0, -1 },         { "newfstatat", 4, S(1), -1 },
    { "statx", 5, S(1), -1 },      { "access", 2, S(0), -1 },
    { "faccessat", 3, S(1), -1 },  { "faccessat2", 4, S(1), -1 },
    { "execve", 3, S(0), -1 },     { "chdir", 1, S(0), -1 },
    { "getcwd", 2, 0, -1 },        { "mkdir", 2, S(0), -1 },
    { "rmdir", 1, S(0), -1 },      { "unlink", 1, S(0), -1 },
    { "unlinkat", 3, S(1), -1 },   { "rename", 2, S(0) | S(1), -1 },
    { "readlink", 3, S(0), -1 },   { "readlinkat", 4, S(1), -1 },
    { "chmod", 2, S(0), -1 },      { "chown", 3, S(0), -1 },
    { "getdents64", 3, 0, -1 },    { "umask", 1, 0, -1 },
    { "mount", 5, S(0) | S(1) | S(2), -1 },
    { "umount2", 2, S(0), -1 },    { "sethostname", 2, 0, 0 },
    { "pivot_root", 2, S(0) | S(1), -1 },
    { "dup", 1, 0, -1 },           { "dup2", 2, 0, -1 },
    { "dup3", 3, 0, -1 },          { "pipe", 1, 0, -1 },
    { "pipe2", 2, 0, -1 },         { "fcntl", 3, 0, -1 },
    { "ioctl", 3, 0, -1 },         { "poll", 3, 0, -1 },
    { "brk", 1, 0, -1 },           { "mmap", 6, 0, -1 },
    { "munmap", 2, 0, -1 },        { "mprotect", 3, 0, -1 },
    { "madvise", 3, 0, -1 },       { "getpid", 0, 0, -1 },
    { "getppid", 0, 0, -1 },       { "gettid", 0, 0, -1 },
    { "getuid", 0, 0, -1 },        { "geteuid", 0, 0, -1 },
    { "getgid", 0, 0, -1 },        { "getegid", 0, 0, -1 },
    { "getgroups", 2, 0, -1 },     { "setpgid", 2, 0, -1 },
    { "getpgid", 1, 0, -1 },       { "setsid", 0, 0, -1 },
    { "clone", 5, 0, -1 },         { "fork", 0, 0, -1 },
    { "vfork", 0, 0, -1 },         { "wait4", 4, 0, -1 },
    { "kill", 2, 0, -1 },          { "tgkill", 3, 0, -1 },
    { "exit", 1, 0, -1 },          { "exit_group", 1, 0, -1 },
    { "rt_sigaction", 4, 0, -1 },  { "rt_sigprocmask", 4, 0, -1 },
    { "rt_sigreturn", 0, 0, -1 },  { "nanosleep", 2, 0, -1 },
    { "clock_nanosleep", 4, 0, -1 }, { "clock_gettime", 2, 0, -1 },
    { "gettimeofday", 2, 0, -1 },  { "uname", 1, 0, -1 },
    { "getrandom", 3, 0, -1 },     { "prlimit64", 4, 0, -1 },
    { "prctl", 5, 0, -1 },         { "arch_prctl", 2, 0, -1 },
    { "set_tid_address", 1, 0, -1 }, { "set_robust_list", 2, 0, -1 },
    { "futex", 6, 0, -1 },         { "rseq", 4, 0, -1 },
    { "socket", 3, 0, -1 },        { "connect", 3, 0, -1 },
};

/* one slot per process or thread being watched */
struct tracee {
    pid_t pid;        /* the pid on the host; 0 = free slot */
    int nspid;        /* the pid inside the container: what the program itself sees */
    int pending;      /* we printed the start of a syscall and wait for its result */
    char line[256];
};

static struct tracee tracees[MAX_TRACEES];

static struct tracee *tracee_get(pid_t pid, int *is_new)
{
    struct tracee *free_slot = NULL;

    for (int i = 0; i < MAX_TRACEES; i++) {
        if (tracees[i].pid == pid) {
            *is_new = 0;
            return &tracees[i];
        }
        if (tracees[i].pid == 0 && free_slot == NULL)
            free_slot = &tracees[i];
    }
    if (free_slot != NULL) {
        memset(free_slot, 0, sizeof(*free_slot));
        free_slot->pid = pid;
        free_slot->nspid = pid;
    }
    *is_new = 1;
    return free_slot;
}

/* /proc/<pid>/status has a line "NSpid: <host pid> <pid inside the container>" */
static int ns_pid(pid_t pid)
{
    char path[64], line[256];
    int result = pid;

    snprintf(path, sizeof(path), "/proc/%d/status", pid);
    FILE *f = fopen(path, "r");
    if (f == NULL)
        return result;
    while (fgets(line, sizeof(line), f) != NULL) {
        if (strncmp(line, "NSpid:", 6) == 0) {
            char *last_tab = strrchr(line, '\t');
            if (last_tab != NULL)
                result = atoi(last_tab + 1);
            break;
        }
    }
    fclose(f);
    return result;
}

static const char *errno_name(int e)
{
    switch (e) {
#define E(x) case x: return #x
    E(EPERM); E(ENOENT); E(ESRCH); E(EINTR); E(EIO); E(ENXIO); E(E2BIG); E(ENOEXEC);
    E(EBADF); E(ECHILD); E(EAGAIN); E(ENOMEM); E(EACCES); E(EFAULT); E(EBUSY);
    E(EEXIST); E(EXDEV); E(ENODEV); E(ENOTDIR); E(EISDIR); E(EINVAL); E(ENFILE);
    E(EMFILE); E(ENOTTY); E(EFBIG); E(ENOSPC); E(ESPIPE); E(EROFS); E(EPIPE);
    E(ERANGE); E(ENOSYS); E(ENOTEMPTY); E(ELOOP);
#undef E
    default: return "E?";
    }
}

/* append formatted text to buf, never past its end */
__attribute__((format(printf, 4, 5)))
static void addf(char *buf, size_t size, size_t *len, const char *fmt, ...)
{
    if (*len >= size - 1)
        return;
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *len, size - *len, fmt, ap);
    va_end(ap);
    if (n > 0)
        *len += (size_t)n;
    if (*len > size - 1)
        *len = size - 1;
}

/* small numbers in decimal (fds, sizes, -100), big ones in hex (addresses) */
static void add_number(char *buf, size_t size, size_t *len, unsigned long long v)
{
    long long sv = (long long)v;

    if (sv >= -65536 && sv <= 65535)
        addf(buf, size, len, "%lld", sv);
    else
        addf(buf, size, len, "%#llx", v);
}

/*
 * Print the text the tracee's pointer points to. The tracee lives in its own
 * memory, so we cannot just read the pointer: we ask the kernel to copy bytes
 * out of the other process (process_vm_readv).
 * want < 0: a C string, stop at the first zero byte. want >= 0: exactly that many bytes.
 */
static void add_string(char *buf, size_t size, size_t *len, pid_t pid,
                       unsigned long long addr, long want)
{
    unsigned char mem[STR_MAX];
    size_t n = (want < 0 || want > STR_MAX) ? STR_MAX : (size_t)want;

    if (addr == 0) {
        addf(buf, size, len, "NULL");
        return;
    }
    if (n == 0) {
        addf(buf, size, len, "\"\"");
        return;
    }

    struct iovec local  = { mem, n };
    struct iovec remote = { (void *)(uintptr_t)addr, n };
    ssize_t got = process_vm_readv(pid, &local, 1, &remote, 1, 0);
    if (got <= 0) {
        addf(buf, size, len, "%#llx", addr);   /* unreadable: show the raw pointer */
        return;
    }

    size_t shown = (size_t)got;
    int cut = 0;
    if (want < 0) {
        const unsigned char *zero = memchr(mem, 0, shown);
        if (zero != NULL)
            shown = (size_t)(zero - mem);
        else if (shown == STR_MAX)
            cut = 1;
    } else if ((size_t)want > shown) {
        cut = 1;
    }

    addf(buf, size, len, "\"");
    for (size_t i = 0; i < shown; i++) {
        unsigned char c = mem[i];
        if (c == '\n')
            addf(buf, size, len, "\\n");
        else if (c == '\t')
            addf(buf, size, len, "\\t");
        else if (c == '"' || c == '\\')
            addf(buf, size, len, "\\%c", c);
        else if (c >= 32 && c < 127)
            addf(buf, size, len, "%c", c);
        else
            addf(buf, size, len, "\\x%02x", c);
    }
    addf(buf, size, len, cut ? "\"..." : "\"");
}

/* turn "syscall number + 6 raw numbers" into text like: openat(AT_FDCWD, "/etc/passwd", 0, 0) */
static void describe_entry(pid_t pid, unsigned long long nr, const unsigned long long *args,
                           char *line, size_t size)
{
    size_t len = 0;
    char *name = seccomp_syscall_resolve_num_arch(seccomp_arch_native(), (int)nr);

    line[0] = '\0';
    if (name == NULL) {
        addf(line, size, &len, "syscall_%llu(...)", nr);
        return;
    }

    const struct sc_info *si = NULL;
    for (size_t i = 0; i < sizeof(sc_table) / sizeof(sc_table[0]); i++) {
        if (strcmp(sc_table[i].name, name) == 0) {
            si = &sc_table[i];
            break;
        }
    }
    if (si == NULL) {  /* a real strace knows all ~400; we know the common ones */
        addf(line, size, &len, "%s(...)", name);
        free(name);
        return;
    }

    addf(line, size, &len, "%s(", name);
    for (int i = 0; i < si->nargs; i++) {
        if (i > 0)
            addf(line, size, &len, ", ");
        if (si->buf_arg == i)
            add_string(line, size, &len, pid, args[i], (long)args[i + 1]);
        else if (si->str_mask & S(i))
            add_string(line, size, &len, pid, args[i], -1);
        else if (i == 0 && si->str_mask == S(1) && (int)args[0] == AT_FDCWD)
            addf(line, size, &len, "AT_FDCWD");   /* the "...at" family: arg 0 is a directory fd */
        else
            add_number(line, size, &len, args[i]);
    }
    addf(line, size, &len, ")");
    free(name);
}

static void add_result(char *line, size_t size, long long rval, int is_error)
{
    size_t len = strlen(line);

    if (is_error && -rval >= 512)                 /* the kernel will restart the call itself */
        addf(line, size, &len, " = ? (restarted)");
    else if (is_error)
        addf(line, size, &len, " = -1 %s (%s)", errno_name((int)-rval), strerror((int)-rval));
    else {
        addf(line, size, &len, " = ");
        add_number(line, size, &len, (unsigned long long)rval);
    }
}

static void emit(int id, const char *text)
{
    dprintf(STDERR_FILENO, "[pid %d] %s\n", id, text);
}

/*
 * The tracee stops twice per syscall: once when it asks (entry), once when the
 * kernel has answered (exit). We print the whole line when the answer is in.
 */
static void on_syscall_stop(pid_t pid, struct tracee *t)
{
    struct ptrace_syscall_info info;

    if (ptrace(PTRACE_GET_SYSCALL_INFO, pid, (void *)sizeof(info), &info) == -1)
        die("PTRACE_GET_SYSCALL_INFO (needs kernel 5.3 or newer)");
    if (t == NULL)
        return;

    if (info.op == PTRACE_SYSCALL_INFO_ENTRY) {
        describe_entry(pid, info.entry.nr, info.entry.args, t->line, sizeof(t->line));
        t->pending = 1;
    } else if (info.op == PTRACE_SYSCALL_INFO_EXIT && t->pending) {
        add_result(t->line, sizeof(t->line), info.exit.rval, info.exit.is_error);
        emit(t->nspid, t->line);
        t->pending = 0;
    }
}

/*
 * Replaces the plain waitpid() of the parent. Returns the exit status of the
 * container's first process, like waitpid() would.
 */
static int trace_loop(pid_t main_pid)
{
    int st;
    const int options = PTRACE_O_TRACESYSGOOD |  /* mark syscall stops as SIGTRAP|0x80 */
                        PTRACE_O_TRACEEXEC    |  /* report execve as its own event */
                        PTRACE_O_TRACEFORK    |  /* follow children made by fork... */
                        PTRACE_O_TRACEVFORK   |  /* ...vfork... */
                        PTRACE_O_TRACECLONE   |  /* ...and clone (threads) */
                        PTRACE_O_EXITKILL;       /* if minibox dies, the tracees die too */

    /* the first stop: the child has just exec'd the user's command */
    if (waitpid(main_pid, &st, __WALL) == -1)
        die("waitpid");
    if (!WIFSTOPPED(st))
        return st;   /* it died before it got to run the command */
    if (ptrace(PTRACE_SETOPTIONS, main_pid, 0, (void *)(long)options) == -1)
        die("PTRACE_SETOPTIONS");

    dprintf(STDERR_FILENO,
            "[trace] \"[pid N]\" is the pid inside the container; the command's first "
            "syscalls come next\n");
    int first_sig = WSTOPSIG(st) == SIGTRAP ? 0 : WSTOPSIG(st);
    if (ptrace(PTRACE_SYSCALL, main_pid, 0, (void *)(long)first_sig) == -1)
        die("PTRACE_SYSCALL");

    int main_status = 1 << 8;   /* "exit code 1", in case we never learn the real one */

    for (;;) {
        pid_t w = waitpid(-1, &st, __WALL);   /* any tracee, process or thread */
        if (w == -1) {
            if (errno == EINTR)
                continue;
            break;                            /* ECHILD: nobody is left */
        }

        int is_new;
        struct tracee *t = tracee_get(w, &is_new);
        if (t != NULL && is_new)
            t->nspid = ns_pid(w);
        int id = t != NULL ? t->nspid : w;

        if (WIFEXITED(st) || WIFSIGNALED(st)) {
            char text[64];
            if (t != NULL && t->pending) {
                size_t len = strlen(t->line);
                addf(t->line, sizeof(t->line), &len, " = ?");
                emit(id, t->line);
            }
            if (WIFEXITED(st))
                snprintf(text, sizeof(text), "+++ exited with %d +++", WEXITSTATUS(st));
            else
                snprintf(text, sizeof(text), "+++ killed by SIG%s +++",
                         sigabbrev_np(WTERMSIG(st)));
            emit(id, text);
            if (w == main_pid)
                main_status = st;
            if (t != NULL)
                t->pid = 0;                   /* free the slot */
            continue;
        }
        if (!WIFSTOPPED(st))
            continue;

        int sig = WSTOPSIG(st);
        int inject = 0;                       /* the signal to hand over when we resume it */

        if (sig == (SIGTRAP | 0x80)) {
            on_syscall_stop(w, t);
        } else if (sig == SIGTRAP && (st >> 16) != 0) {
            /* a ptrace event (fork, clone, exec): the syscall line tells the story */
        } else if (sig == SIGSTOP && (is_new || t == NULL)) {
            /* every new process or thread starts with a SIGSTOP; swallow it */
        } else {
            char text[64];
            snprintf(text, sizeof(text), "--- SIG%s ---", sigabbrev_np(sig));
            emit(id, text);
            inject = sig;                     /* a real signal: deliver it unchanged */
        }

        if (ptrace(PTRACE_SYSCALL, w, 0, (void *)(long)inject) == -1 && errno != ESRCH)
            die("PTRACE_SYSCALL");
    }
    return main_status;
}

/* ---------- networking (phase 6) ---------- */

/*
 * The kernel is configured over "netlink": you open a special socket and send
 * it messages like "create a link called X" or "add address Y to link 3".
 * Programs like `ip` do exactly this. We build the messages by hand.
 *
 * A message is: a header, a fixed part (ifinfomsg, ifaddrmsg or rtmsg), then a
 * list of attributes. An attribute is: length, type, data (padded to 4 bytes).
 * Attributes can be nested inside each other.
 */
struct nlreq {
    struct nlmsghdr hdr;
    char body[1024];
};

static void nl_init(struct nlreq *r, unsigned short type, unsigned short flags,
                    const void *fixed, size_t fixed_len)
{
    memset(r, 0, sizeof(*r));
    r->hdr.nlmsg_type = type;
    r->hdr.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK | flags;   /* ACK: always answer, even on success */
    r->hdr.nlmsg_len = NLMSG_LENGTH(fixed_len);
    memcpy(r->body, fixed, fixed_len);
}

/* make room for len more bytes at the end of the message and return where they start */
static void *nl_grow(struct nlreq *r, size_t len)
{
    size_t off = NLMSG_ALIGN(r->hdr.nlmsg_len);

    if (off + NLMSG_ALIGN(len) > sizeof(*r)) {
        fprintf(stderr, "netlink message too big\n");
        _exit(1);
    }
    r->hdr.nlmsg_len = (unsigned)(off + NLMSG_ALIGN(len));
    return (char *)r + off;
}

static void nl_put(struct nlreq *r, unsigned short type, const void *data, size_t len)
{
    struct rtattr *a = nl_grow(r, RTA_LENGTH(len));

    a->rta_type = type;
    a->rta_len = (unsigned short)RTA_LENGTH(len);
    memcpy(RTA_DATA(a), data, len);
}

static void nl_put_str(struct nlreq *r, unsigned short type, const char *s)
{
    nl_put(r, type, s, strlen(s) + 1);   /* the kernel wants the final zero byte too */
}

static void nl_put_u32(struct nlreq *r, unsigned short type, uint32_t v)
{
    nl_put(r, type, &v, sizeof(v));
}

/* a nested attribute: start it, add things inside, then end it so its length is right */
static size_t nl_nest_start(struct nlreq *r, unsigned short type)
{
    size_t off = NLMSG_ALIGN(r->hdr.nlmsg_len);
    struct rtattr *a = nl_grow(r, RTA_LENGTH(0));

    a->rta_type = type;
    return off;
}

static void nl_nest_end(struct nlreq *r, size_t off)
{
    struct rtattr *a = (struct rtattr *)((char *)r + off);

    a->rta_len = (unsigned short)(r->hdr.nlmsg_len - off);
}

/* send one request and wait for the kernel's answer: 0 = done, otherwise -errno */
static int nl_talk(int fd, struct nlreq *r)
{
    struct sockaddr_nl kernel;
    struct { struct nlmsghdr h; char data[512]; } resp;
    ssize_t n;

    memset(&kernel, 0, sizeof(kernel));
    kernel.nl_family = AF_NETLINK;
    if (sendto(fd, r, r->hdr.nlmsg_len, 0, (struct sockaddr *)&kernel, sizeof(kernel)) == -1)
        return -errno;
    do {
        n = recv(fd, &resp, sizeof(resp), 0);
    } while (n == -1 && errno == EINTR);
    if (n < 0)
        return -errno;
    if (!NLMSG_OK(&resp.h, (unsigned)n) || resp.h.nlmsg_type != NLMSG_ERROR)
        return -EPROTO;
    return ((struct nlmsgerr *)NLMSG_DATA(&resp.h))->error;   /* 0 for a plain ACK */
}

static int nl_open(void)
{
    return socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
}

/* 10.200.0.<last>, in the byte order the kernel wants (network order) */
static uint32_t net_ip(unsigned last)
{
    return htonl(0x0AC80000u | last);
}

static int bridge_create(int fd, const char *name)
{
    struct ifinfomsg ifi;
    struct nlreq r;

    memset(&ifi, 0, sizeof(ifi));
    nl_init(&r, RTM_NEWLINK, NLM_F_CREATE | NLM_F_EXCL, &ifi, sizeof(ifi));
    nl_put_str(&r, IFLA_IFNAME, name);
    size_t li = nl_nest_start(&r, IFLA_LINKINFO);
    nl_put_str(&r, IFLA_INFO_KIND, "bridge");
    nl_nest_end(&r, li);
    return nl_talk(fd, &r);
}

/*
 * A veth is a virtual cable with a card on each end. We create it from the host
 * and say in the same message that the second card (peer) lives in the
 * container's network namespace, named peer_name.
 */
static int veth_create(int fd, const char *host_name, const char *peer_name, pid_t peer_ns_pid)
{
    struct ifinfomsg ifi;
    struct nlreq r;

    memset(&ifi, 0, sizeof(ifi));
    nl_init(&r, RTM_NEWLINK, NLM_F_CREATE | NLM_F_EXCL, &ifi, sizeof(ifi));
    nl_put_str(&r, IFLA_IFNAME, host_name);
    size_t li = nl_nest_start(&r, IFLA_LINKINFO);
    nl_put_str(&r, IFLA_INFO_KIND, "veth");
    size_t di = nl_nest_start(&r, IFLA_INFO_DATA);
    size_t pi = nl_nest_start(&r, VETH_INFO_PEER);
    memcpy(nl_grow(&r, sizeof(ifi)), &ifi, sizeof(ifi));   /* the peer starts with its own ifinfomsg */
    nl_put_str(&r, IFLA_IFNAME, peer_name);
    nl_put_u32(&r, IFLA_NET_NS_PID, (uint32_t)peer_ns_pid);
    nl_nest_end(&r, pi);
    nl_nest_end(&r, di);
    nl_nest_end(&r, li);
    return nl_talk(fd, &r);
}

static int link_set_master(int fd, int ifindex, int master)
{
    struct ifinfomsg ifi;
    struct nlreq r;

    memset(&ifi, 0, sizeof(ifi));
    ifi.ifi_index = ifindex;
    nl_init(&r, RTM_NEWLINK, 0, &ifi, sizeof(ifi));
    nl_put_u32(&r, IFLA_MASTER, (uint32_t)master);
    return nl_talk(fd, &r);
}

static int link_up(int fd, int ifindex)
{
    struct ifinfomsg ifi;
    struct nlreq r;

    memset(&ifi, 0, sizeof(ifi));
    ifi.ifi_index = ifindex;
    ifi.ifi_flags = IFF_UP;
    ifi.ifi_change = IFF_UP;   /* "change only this flag" */
    nl_init(&r, RTM_NEWLINK, 0, &ifi, sizeof(ifi));
    return nl_talk(fd, &r);
}

static int addr_add(int fd, int ifindex, uint32_t ip)
{
    struct ifaddrmsg ifa;
    struct nlreq r;

    memset(&ifa, 0, sizeof(ifa));
    ifa.ifa_family = AF_INET;
    ifa.ifa_prefixlen = NET_PREFIX;
    ifa.ifa_scope = RT_SCOPE_UNIVERSE;
    ifa.ifa_index = (unsigned)ifindex;
    nl_init(&r, RTM_NEWADDR, NLM_F_CREATE | NLM_F_EXCL, &ifa, sizeof(ifa));
    nl_put(&r, IFA_LOCAL, &ip, sizeof(ip));
    nl_put(&r, IFA_ADDRESS, &ip, sizeof(ip));
    return nl_talk(fd, &r);
}

/* "everything that is not on this network goes through the gateway" */
static int route_default(int fd, int ifindex, uint32_t gateway)
{
    struct rtmsg rt;
    struct nlreq r;

    memset(&rt, 0, sizeof(rt));
    rt.rtm_family = AF_INET;
    rt.rtm_table = RT_TABLE_MAIN;
    rt.rtm_protocol = RTPROT_BOOT;
    rt.rtm_scope = RT_SCOPE_UNIVERSE;
    rt.rtm_type = RTN_UNICAST;   /* dst length 0 = the default route */
    nl_init(&r, RTM_NEWROUTE, NLM_F_CREATE | NLM_F_EXCL, &rt, sizeof(rt));
    nl_put(&r, RTA_GATEWAY, &gateway, sizeof(gateway));
    nl_put_u32(&r, RTA_OIF, (uint32_t)ifindex);
    return nl_talk(fd, &r);
}

static int net_fail(const char *what, int rc)
{
    fprintf(stderr, "network: %s: %s\n", what, strerror(-rc));
    return -1;
}

/*
 * The host side, run by the parent. The picture:
 *
 *   container: eth0 10.200.0.N --(virtual cable)-- mbh<pid> --[ bridge minibox0 10.200.0.1 ]-- host
 *
 * The bridge is a virtual switch. It is created once and stays, so several
 * containers can plug into it and see each other. The cable's host end
 * disappears by itself when the container's network namespace dies.
 */
static int net_setup_host(pid_t child, char *veth, size_t size)
{
    int fd = nl_open();
    int rc;

    if (fd == -1)
        return net_fail("open netlink", -errno);

    rc = bridge_create(fd, NET_BRIDGE);
    if (rc < 0 && rc != -EEXIST) {
        close(fd);
        return net_fail("create bridge " NET_BRIDGE, rc);
    }
    int br = (int)if_nametoindex(NET_BRIDGE);
    if (br == 0) {
        close(fd);
        return net_fail("find bridge " NET_BRIDGE, -ENODEV);
    }
    rc = addr_add(fd, br, net_ip(1));
    if (rc < 0 && rc != -EEXIST) {
        close(fd);
        return net_fail("give the bridge an address", rc);
    }
    if ((rc = link_up(fd, br)) < 0) {
        close(fd);
        return net_fail("bring the bridge up", rc);
    }

    snprintf(veth, size, "mbh%d", (int)child);   /* at most 15 characters, a kernel limit */
    if ((rc = veth_create(fd, veth, "eth0", child)) < 0) {
        close(fd);
        return net_fail("create the virtual cable", rc);
    }
    int idx = (int)if_nametoindex(veth);
    if (idx == 0 || (rc = link_set_master(fd, idx, br)) < 0 || (rc = link_up(fd, idx)) < 0) {
        close(fd);
        return net_fail("plug the cable into the bridge", idx == 0 ? -ENODEV : rc);
    }
    close(fd);
    return 0;
}

/*
 * The container side, run by the child inside its own network namespace.
 * Without --net there is only "lo" (the loopback, 127.0.0.1). With --net the
 * card eth0 is already there (the parent moved it in): address it and add a route.
 */
static void net_setup_child(int with_card, unsigned ip_last)
{
    int fd = nl_open();
    int rc, lo = (int)if_nametoindex("lo");

    if (fd == -1)
        die("open netlink");
    if (lo == 0 || (rc = link_up(fd, lo)) < 0) {
        net_fail("bring lo up", lo == 0 ? -ENODEV : rc);
        _exit(1);
    }
    if (with_card) {
        int eth = (int)if_nametoindex("eth0");
        if (eth == 0 || (rc = addr_add(fd, eth, net_ip(ip_last))) < 0 ||
            (rc = link_up(fd, eth)) < 0 || (rc = route_default(fd, eth, net_ip(1))) < 0) {
            net_fail("set up eth0", eth == 0 ? -ENODEV : rc);
            _exit(1);
        }
    }
    close(fd);

    /*
     * A new network namespace starts with ping for ordinary users switched off.
     * Without CAP_NET_RAW (dropped), ping can only work through this setting,
     * which allows "ICMP echo" sockets. It affects this namespace only.
     */
    if (write_file("/proc/sys/net/ipv4/ping_group_range", "0 2147483647") == -1)
        fprintf(stderr, "[child] warning: could not enable ping: %s\n", strerror(errno));
}

/* ---------- the child and the parent ---------- */

/*
 * PID 1 of a namespace ignores signals it has no handler for, so a polite
 * SIGINT or SIGTERM would do nothing. SIGKILL cannot be ignored.
 */
static void kill_container(int sig)
{
    (void)sig;
    if (g_child_pid > 0)
        kill(g_child_pid, SIGKILL);
}

static int child_main(void *arg)
{
    struct child_args *a = arg;
    char go;

    /* wait at the starting line until the parent has set up the cgroup */
    close(a->sync_w);
    if (read(a->sync_r, &go, 1) != 1)
        return 1;  /* the parent gave up */
    close(a->sync_r);

    if (sethostname("minibox", strlen("minibox")) == -1)
        die("sethostname");

    setup_rootfs(a->rootfs);

    /* network first (it writes under /proc/sys), then lock /proc/sys for good */
    net_setup_child(a->net, a->ip_last);
    mask_proc();

    printf("[child] my pid inside the namespace: %d\n", getpid());
    fflush(stdout);

    /*
     * "Please let my parent watch me." It must come before sandbox(): once
     * the syscall filter is on, ptrace() is not on the allowed list.
     * The first stop happens by itself when we exec the user's command.
     */
    if (a->trace && ptrace(PTRACE_TRACEME, 0, 0, 0) == -1)
        die("PTRACE_TRACEME");

    sandbox(a->keep_caps, a->no_seccomp);

    execvp(a->argv[0], a->argv);
    perror("execvp");
    return 127;
}

int main(int argc, char **argv)
{
    struct limits lim = { NULL, NULL, NULL };
    int keep_caps = 0, no_seccomp = 0, trace = 0, net = 0;
    int i = 1;

    if (argc < 2 || strcmp(argv[i], "run") != 0)
        usage(argv[0]);
    i++;

    while (i < argc && strncmp(argv[i], "--", 2) == 0) {
        /* switches that take no value */
        if (strcmp(argv[i], "--keep-caps") == 0) {
            keep_caps = 1;
            i++;
            continue;
        }
        if (strcmp(argv[i], "--no-seccomp") == 0) {
            no_seccomp = 1;
            i++;
            continue;
        }
        if (strcmp(argv[i], "--trace") == 0) {
            trace = 1;
            i++;
            continue;
        }
        if (strcmp(argv[i], "--net") == 0) {
            net = 1;
            i++;
            continue;
        }
        if (i + 1 >= argc)
            usage(argv[0]);
        if (strcmp(argv[i], "--mem") == 0 && is_size(argv[i + 1]))
            lim.mem = argv[i + 1];
        else if (strcmp(argv[i], "--pids") == 0 && is_number(argv[i + 1]))
            lim.pids = argv[i + 1];
        else if (strcmp(argv[i], "--cpu") == 0 && is_number(argv[i + 1])
                 && atol(argv[i + 1]) <= cpu_max_percent())
            lim.cpu = argv[i + 1];
        else {
            fprintf(stderr,
                    "bad option or value: %s %s\n"
                    "(values must be positive; --cpu is a percent from 1 to %ld)\n",
                    argv[i], argv[i + 1], cpu_max_percent());
            return 2;
        }
        i += 2;
    }
    if (argc - i < 2)
        usage(argv[0]);

    char *stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (stack == MAP_FAILED)
        die("mmap");

    int sync_pipe[2];
    if (pipe2(sync_pipe, O_CLOEXEC) == -1)
        die("pipe2");

    struct child_args args = {
        .rootfs = argv[i],
        .argv   = &argv[i + 1],
        .sync_r = sync_pipe[0],
        .sync_w = sync_pipe[1],
        .keep_caps = keep_caps,
        .no_seccomp = no_seccomp,
        .trace = trace,
        .net = net,
        .ip_last = 2 + (unsigned)getpid() % 250,   /* 10.200.0.2 ... 10.200.0.251 */
    };
    /* CLONE_NEWNET: the container gets its own, empty network stack */
    int flags = CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | CLONE_NEWIPC | CLONE_NEWNET | SIGCHLD;

    pid_t pid = clone(child_main, stack + STACK_SIZE, flags, &args);
    if (pid == -1)
        die("clone (are you root?)");
    close(sync_pipe[0]);

    /* Ctrl+C or kill on minibox must also stop the container */
    g_child_pid = pid;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = kill_container;
    sa.sa_flags = SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    char cg[PATH_MAX];
    int n = snprintf(cg, sizeof(cg), CGROUP_PARENT "/%d", pid);
    int path_ok = (n > 0 && (size_t)n < sizeof(cg));
    int ok = path_ok;

    /* set the rules, then tell the child "go" (or just hang up if it failed) */
    if (ok)
        ok = (cgroup_setup(cg, &lim, pid) == 0);
    char veth[32] = "";
    if (ok && net)
        ok = (net_setup_host(pid, veth, sizeof(veth)) == 0);
    if (ok && write(sync_pipe[1], "1", 1) != 1)
        ok = 0;
    close(sync_pipe[1]);

    printf("[parent] child's pid on the host: %d\n", pid);
    if (ok)
        printf("[parent] cgroup: %s\n", cg);
    if (ok && net)
        printf("[parent] network: container 10.200.0.%u, host end %s on bridge %s (10.200.0.1)\n",
               args.ip_last, veth, NET_BRIDGE);
    fflush(stdout);

    int status;
    if (trace)
        status = trace_loop(pid);
    else if (waitpid(pid, &status, 0) == -1)
        die("waitpid");

    /* clean up even if setup failed halfway: the folder may already exist */
    if (path_ok) {
        if (ok)
            report(cg);
        cgroup_cleanup(cg);
    }

    if (!ok)
        return 1;
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return 1;
}
