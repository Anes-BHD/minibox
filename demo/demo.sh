#!/usr/bin/env bash
# A paced tour of minibox, made to be recorded:
#   asciinema rec -c ./demo/demo.sh demo/minibox.cast
# Needs a built ./build/minibox, ./rootfs and sudo without a password prompt.
set -u
cd "$(dirname "$0")/.."

say() { printf '\n\033[1;36m# %s\033[0m\n' "$*"; sleep 1.5; }
# show a command, then run exactly what was shown
cmd() { printf '\033[1;32m$\033[0m %s\n' "$1"; sleep 1; bash -c "$1"; sleep 2.5; }

sudo -n true 2>/dev/null || sudo -v   # ask for the password now, not in the middle of the recording

say "1. A container: its own hostname, its own PID 1, its own root filesystem"
cmd "sudo ./build/minibox run ./rootfs /bin/sh -c 'echo hostname: \$(hostname); echo my pid: \$\$; head -2 /etc/os-release'"
say "The host is untouched:"
cmd "hostname"

say "2. Resource limits: a program that eats memory is killed at 64 MB"
cmd "sudo ./build/minibox run --mem 64M ./rootfs /bin/dd if=/dev/zero of=/dev/hog bs=1M count=200 2>&1 | tail -3"

say "3. A sandbox: no capabilities, a syscall filter, and mount is refused"
cmd "sudo ./build/minibox run ./rootfs /bin/sh -c 'grep -E \"^(NoNewPrivs|Seccomp|CapEff)\" /proc/self/status; mount -t tmpfs none /mnt' 2>&1 | grep -v '^\\[child\\]'"

say "4. A tracer: every syscall the container makes (a tiny strace)"
cmd "sudo ./build/minibox run --trace ./rootfs /bin/echo hi 2>&1 | grep -E 'write|exit_group|exited'"

say "5. A network: its own card, connected to the host through a virtual bridge"
cmd "sudo ./build/minibox run --net ./rootfs /bin/sh -c 'ip -o addr | grep -v inet6; ping -c2 10.200.0.1' 2>&1 | grep -v '^\\[child\\]'"

say "Nothing is left behind"
sleep 3
cmd "ls /sys/fs/cgroup/minibox | grep -E '^[0-9]+\$' || echo 'no cgroups left'"
