#define _GNU_SOURCE
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/wait.h>

#define STACK_SIZE (1024 * 1024)

struct child_args {
    char **argv;
};

static int child_main(void *arg)
{
    struct child_args *a = arg;

    if (sethostname("minibox", strlen("minibox")) == -1) {
        perror("sethostname");
        return 1;
    }

    printf("[child] my pid inside the namespace: %d\n", getpid());
    fflush(stdout);

    execvp(a->argv[0], a->argv);
    perror("execvp");
    return 127;
}

int main(int argc, char **argv)
{
    if (argc < 3 || strcmp(argv[1], "run") != 0) {
        fprintf(stderr, "usage: %s run <command> [args...]\n", argv[0]);
        return 2;
    }

    char *stack = mmap(NULL, STACK_SIZE, PROT_READ | PROT_WRITE,
                       MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
    if (stack == MAP_FAILED) {
        perror("mmap");
        return 1;
    }

    struct child_args args = { .argv = &argv[2] };
    int flags = CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | CLONE_NEWIPC | SIGCHLD;

    pid_t pid = clone(child_main, stack + STACK_SIZE, flags, &args);
    if (pid == -1) {
        perror("clone (are you root?)");
        return 1;
    }

    printf("[parent] child's pid on the host: %d\n", pid);

    int status;
    if (waitpid(pid, &status, 0) == -1) {
        perror("waitpid");
        return 1;
    }
    if (WIFEXITED(status))
        return WEXITSTATUS(status);
    if (WIFSIGNALED(status))
        return 128 + WTERMSIG(status);
    return 1;
}
