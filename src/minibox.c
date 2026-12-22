#define _GNU_SOURCE
#include <errno.h>
#include <limits.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>

#define STACK_SIZE (1024 * 1024)

struct child_args {
    const char *rootfs;
    char **argv;
};

__attribute__((noreturn)) static void die(const char *what)
{
    perror(what);
    exit(1);
}

/* glibc has no wrapper for pivot_root, so we call the syscall directly */
static int sys_pivot_root(const char *new_root, const char *put_old)
{
    return syscall(SYS_pivot_root, new_root, put_old);
}

static void setup_rootfs(const char *rootfs)
{
    char old[PATH_MAX];

    /* 1. Make all mounts private so nothing we do leaks to the host */
    if (mount(NULL, "/", NULL, MS_REC | MS_PRIVATE, NULL) == -1)
        die("mount / private");

    /* 2. pivot_root needs the new root to be a mount point: bind it onto itself */
    if (mount(rootfs, rootfs, NULL, MS_BIND | MS_REC, NULL) == -1)
        die("bind mount rootfs");

    /* 3. A folder inside the new root to park the old root in */
    snprintf(old, sizeof(old), "%s/.pivot_old", rootfs);
    if (mkdir(old, 0700) == -1 && errno != EEXIST)
        die("mkdir .pivot_old");

    /* 4. Swap: rootfs becomes "/", the old root lands in /.pivot_old */
    if (sys_pivot_root(rootfs, old) == -1)
        die("pivot_root");
    if (chdir("/") == -1)
        die("chdir /");

    /* 5. Cut the old root loose and delete the parking folder */
    if (umount2("/.pivot_old", MNT_DETACH) == -1)
        die("umount old root");
    rmdir("/.pivot_old");

    /* 6. /proc: the container's own view of its processes */
    if (mount("proc", "/proc", "proc", MS_NOSUID | MS_NODEV | MS_NOEXEC, NULL) == -1)
        die("mount /proc");

    /* 7. /dev: a small tmpfs with only the devices we choose */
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

static int child_main(void *arg)
{
    struct child_args *a = arg;

    if (sethostname("minibox", strlen("minibox")) == -1)
        die("sethostname");

    setup_rootfs(a->rootfs);

    printf("[child] my pid inside the namespace: %d\n", getpid());
    fflush(stdout);

    execvp(a->argv[0], a->argv);
    perror("execvp");
    return 127;
}

int main(int argc, char **argv)
{
    if (argc < 4 || strcmp(argv[1], "run") != 0) {
        fprintf(stderr, "usage: %s run <rootfs> <command> [args...]\n", argv[0]);
        return 2;
    }

    char *stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (stack == MAP_FAILED)
        die("mmap");

    struct child_args args = { .rootfs = argv[2], .argv = &argv[3] };
    int flags = CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | CLONE_NEWIPC | SIGCHLD;

    pid_t pid = clone(child_main, stack + STACK_SIZE, flags, &args);
    if (pid == -1)
        die("clone (are you root?)");

    printf("[parent] child's pid on the host: %d\n", pid);

    int status;
    if (waitpid(pid, &status, 0) == -1)
        die("waitpid");
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return 1;
}
