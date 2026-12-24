#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <linux/capability.h>
#include <sched.h>
#include <seccomp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>

#define STACK_SIZE    (1024 * 1024)
#define CGROUP_ROOT   "/sys/fs/cgroup"
#define CGROUP_PARENT CGROUP_ROOT "/minibox"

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
            "              <rootfs> <command> [args...]\n"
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
 * There are no sockets on purpose: until phase 6 the container shares the
 * host network, so it must not be able to talk to it.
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

    printf("[child] my pid inside the namespace: %d\n", getpid());
    fflush(stdout);

    sandbox(a->keep_caps, a->no_seccomp);

    execvp(a->argv[0], a->argv);
    perror("execvp");
    return 127;
}

int main(int argc, char **argv)
{
    struct limits lim = { NULL, NULL, NULL };
    int keep_caps = 0, no_seccomp = 0;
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
    };
    int flags = CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | CLONE_NEWIPC | SIGCHLD;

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
    if (ok && write(sync_pipe[1], "1", 1) != 1)
        ok = 0;
    close(sync_pipe[1]);

    printf("[parent] child's pid on the host: %d\n", pid);
    if (ok)
        printf("[parent] cgroup: %s\n", cg);
    fflush(stdout);

    int status;
    if (waitpid(pid, &status, 0) == -1)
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
