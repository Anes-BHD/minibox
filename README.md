# minibox

[![ci](https://github.com/Anes-BHD/minibox/actions/workflows/ci.yml/badge.svg)](https://github.com/Anes-BHD/minibox/actions/workflows/ci.yml)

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
| 6 | Networking (optional) | `clone` with `CLONE_NEWNET`, netlink | Done |
| 7 | Tests, CI and a recorded demo | none (shell, GitHub Actions) | Done |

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
# give the container a network card (eth0 10.200.0.x, bridge minibox0 on the host)
sudo ./build/minibox run --net ./rootfs /bin/sh
```

## Networking

Every container gets its own network namespace. By default it only has `lo`.
With `--net` it also gets `eth0` (10.200.0.x), connected to a bridge called
`minibox0` (10.200.0.1) on the host, so the host and other containers can reach it.

Internet access is opt-in and done by hand with NAT on the host:

```bash
sudo sysctl -w net.ipv4.ip_forward=1
sudo iptables -t nat -A POSTROUTING -s 10.200.0.0/24 ! -o minibox0 -j MASQUERADE
echo "nameserver 1.1.1.1" | sudo tee rootfs/etc/resolv.conf
```

The bridge stays after the container exits. Remove it with `sudo ip link del minibox0`.

## Tests

`tests/run.sh` checks every phase: namespaces, root filesystem, cgroup limits, sandbox, tracer and networking. It needs sudo and takes about half a minute:

```bash
make && tests/run.sh
```

GitHub Actions runs the same script on every push (see `.github/workflows/ci.yml`). `tests/fetch-rootfs.sh` downloads the Alpine root filesystem the tests need.

## Demo

`demo/minibox.cast` is a recording of `demo/demo.sh`, about 40 seconds. Play it with [asciinema](https://asciinema.org):

```bash
asciinema play demo/minibox.cast
```

## License

MIT
