# minibox

A minimal Linux container runtime written in C. It uses raw syscalls instead of Docker or runc, to show what a container really is: a normal process with a restricted view of the system.

> Work in progress. It is built phase by phase; see the roadmap.

## Roadmap

| Phase | Feature | Main syscalls | Status |
|-------|---------|---------------|--------|
| 1 | PID, UTS, mount and IPC namespaces | `clone`, `sethostname`, `waitpid` | Done |
| 2 | Own root filesystem | `mount`, `pivot_root`, `umount2` | Done |
| 3 | Resource limits with cgroups v2 | `mkdir`, `open`, `write`, `rmdir` | Done |
| 4 | Syscall filter | `prctl`, `seccomp` | Done |
| 5 | Syscall tracer (mini strace) | `ptrace`, `waitpid` | Done |
| 6 | Networking (optional) | `clone` with `CLONE_NEWNET`, netlink | Planned |

## Requirements

- Linux with cgroup v2 (`stat -fc %T /sys/fs/cgroup` prints `cgroup2fs`)
- `gcc`, `make`, `libseccomp-dev`
- Root privileges

Developed on Ubuntu 24.04 (kernel 6.8) inside a Multipass VM. Run it in a VM, not on your main machine: it mounts filesystems and sets kernel limits.

## Root filesystem

The container needs a filesystem to run in. Alpine's minimal root filesystem is about 3 MB:

```bash
BASE=https://dl-cdn.alpinelinux.org/alpine/latest-stable/releases/x86_64
FILE=$(curl -s $BASE/latest-releases.yaml | grep -o 'alpine-minirootfs-[0-9.]*-x86_64.tar.gz' | head -1)
curl -O $BASE/$FILE
mkdir rootfs && sudo tar -xzf $FILE -C rootfs
```

## Build and run

```bash
make
sudo ./build/minibox run ./rootfs /bin/sh
# with limits: memory, max processes, CPU percent of one core
sudo ./build/minibox run --mem 64M --pids 50 --cpu 50 ./rootfs /bin/sh
# demo only: switch one protection off (--keep-caps or --no-seccomp)
sudo ./build/minibox run --no-seccomp ./rootfs /bin/sh
# watch every syscall the container makes (like strace)
sudo ./build/minibox run --trace ./rootfs /bin/echo hi
```

## License

MIT
