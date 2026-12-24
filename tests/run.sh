#!/usr/bin/env bash
# Integration tests for minibox, one group per phase of the roadmap.
#
# Needs: a built ./build/minibox, an Alpine rootfs (./rootfs, or ROOTFS=/path),
# and sudo (or run as root). Takes about half a minute. Exit code 0 = everything passed.
# Run it when no other minibox container is running: a few tests stop all of them.
set -u
cd "$(dirname "$0")/.."

MB=./build/minibox
R=${ROOTFS:-./rootfs}
SUDO=sudo
[ "$(id -u)" -eq 0 ] && SUDO=

[ -x "$MB" ] || { echo "build first: make" >&2; exit 2; }
[ -d "$R/bin" ] || { echo "no rootfs at $R (see tests/fetch-rootfs.sh)" >&2; exit 2; }

pass=0; fail=0; skipped=0
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# ---------- tiny test helpers ----------

ok()   { printf '  PASS  %s\n' "$1"; pass=$((pass + 1)); }
skip() { printf '  SKIP  %s (%s)\n' "$1" "$2"; skipped=$((skipped + 1)); }
bad() {
    printf '  FAIL  %s\n' "$1"; fail=$((fail + 1))
    [ -n "${2:-}" ] && printf '%s\n' "$2" | head -12 | sed 's/^/        | /'
    return 0
}
group() { printf '\n%s\n' "$1"; }

# run a container; stdout and stderr together. The exit code is minibox's own.
mb() { $SUDO "$MB" run "$@" 2>&1; }

# Like mb, but a container that takes longer than SECONDS is stopped (the same way
# Ctrl+C stops it), so one broken limit cannot hang the whole suite.
# Results: $bout = its output, $brc = its exit code, or "timeout".
run_bounded() {
    local secs=$1 waited=0 pid
    shift
    mb "$@" > "$TMP/bounded" &
    pid=$!
    while kill -0 "$pid" 2>/dev/null; do
        if [ "$waited" -ge "$secs" ]; then
            $SUDO pkill -INT -x minibox
            wait "$pid" 2>/dev/null
            brc=timeout
            bout="$(cat "$TMP/bounded")"$'\n'"(stopped after ${secs}s)"
            return 0
        fi
        sleep 1; waited=$((waited + 1))
    done
    wait "$pid"; brc=$?
    bout=$(cat "$TMP/bounded")
}

# has NAME OUTPUT TEXT     OUTPUT must contain TEXT
has() {
    case $2 in
        *"$3"*) ok "$1" ;;
        *) bad "$1" "wanted: $3"$'\n'"got:"$'\n'"$2" ;;
    esac
}
# hasnt NAME OUTPUT TEXT   OUTPUT must NOT contain TEXT
hasnt() {
    case $2 in
        *"$3"*) bad "$1" "must not contain: $3"$'\n'"got:"$'\n'"$2" ;;
        *) ok "$1" ;;
    esac
}
# eq NAME ACTUAL WANTED
eq() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1" "wanted: $3"$'\n'"got:    $2"; fi; }

# ---------- phase 1: namespaces ----------
group "phase 1: namespaces"
out=$(mb "$R" /bin/sh -c 'echo "name=$(hostname) pid=$$"'); rc=$?
has "the container's hostname is minibox" "$out" "name=minibox"
has "the command is PID 1" "$out" "pid=1"
eq  "exit code 0 comes through" "$rc" 0
[ "$(hostname)" != "minibox" ] && ok "the host's hostname is untouched" || bad "the host's hostname is untouched"

# ---------- phase 2: root filesystem ----------
group "phase 2: root filesystem"
out=$(mb "$R" /bin/sh -c 'cat /etc/os-release; ls -d /.pivot_old; echo devs=$(head -c4 /dev/zero | wc -c)')
has "the container sees Alpine, not the host" "$out" "ID=alpine"
has "the old root is gone" "$out" "No such file or directory"
has "/dev/zero and /dev/null work" "$out" "devs=4"
n=$(mb "$R" /bin/sh -c 'ls /proc | grep -cE "^[0-9]+$"' | grep -E '^[0-9]+$' | tail -1)
[ "${n:-99}" -le 8 ] && ok "/proc shows only the container's own processes ($n)" || bad "/proc shows only the container's own processes" "found ${n:-?} pids"

# ---------- phase 3: cgroup limits ----------
group "phase 3: cgroup limits"
mb --mem 64M --pids 20 --cpu 50 "$R" /bin/sleep 4 > "$TMP/lim" &
sleep 2
cg=$(grep -o '/sys/fs/cgroup/minibox/[0-9]*' "$TMP/lim" | head -1)
if [ -n "$cg" ]; then
    eq "memory.max is 64M"      "$($SUDO cat "$cg/memory.max")" 67108864
    eq "pids.max is 20"         "$($SUDO cat "$cg/pids.max")" 20
    eq "cpu.max is 50000 100000" "$($SUDO cat "$cg/cpu.max")" "50000 100000"
else
    bad "the container has a cgroup folder" "$(cat "$TMP/lim")"
fi
wait

run_bounded 60 --mem 64M "$R" /bin/dd if=/dev/zero of=/dev/hog bs=1M count=200
has "memory limit: the kernel OOM-kills the hog" "$bout" "OOM-killed"
eq  "...and the exit code is 137 (SIGKILL)" "$brc" 137

run_bounded 30 --pids 5 "$R" /bin/sh -c 'for i in 1 2 3 4 5 6 7 8 9 10; do sleep 1 & done; wait'
has "pids limit: a fork is refused" "$bout" "Resource temporarily unavailable"
has "...and the peak is capped at 5" "$bout" "peak_processes=5"

run_bounded 60 --cpu 10 "$R" /bin/sh -c 'i=0; while [ $i -lt 300000 ]; do i=$((i+1)); done'
thr=$(printf '%s\n' "$bout" | sed -n 's/.*throttled=\([0-9]*\).*/\1/p')
[ "${thr:-0}" -gt 0 ] && ok "cpu limit: the container was throttled ($thr times)" || bad "cpu limit: the container was throttled" "$bout"

# ---------- phase 4: sandbox ----------
group "phase 4: sandbox"
out=$(mb "$R" /bin/sh -c 'grep -E "^(NoNewPrivs|Seccomp|CapEff|CapBnd)" /proc/self/status' | tr '\t' ' ')
has "no_new_privs is on"          "$out" "NoNewPrivs: 1"
has "a seccomp filter is loaded"  "$out" "Seccomp: 2"
has "effective capabilities: none" "$out" "CapEff: 0000000000000000"
has "bounding capabilities: none"  "$out" "CapBnd: 0000000000000000"
# libseccomp sets no_new_privs by itself when it loads the filter, so check it without seccomp too
out=$(mb --no-seccomp "$R" /bin/sh -c 'grep NoNewPrivs /proc/self/status' | tr '\t' ' ')
has "no_new_privs is on even with seccomp off" "$out" "NoNewPrivs: 1"

mnt() { mb "$@" "$R" /bin/sh -c 'mount -n -t tmpfs none /mnt && echo MOUNTED'; }
hasnt "mount is refused with both layers on"        "$(mnt)" "MOUNTED"
hasnt "mount is still refused by seccomp alone"      "$(mnt --keep-caps)" "MOUNTED"
hasnt "mount is still refused by capabilities alone" "$(mnt --no-seccomp)" "MOUNTED"
has   "mount works with both layers off (demo)"      "$(mnt --keep-caps --no-seccomp)" "MOUNTED"

# ---------- phase 5: tracer ----------
group "phase 5: tracer"
out=$(mb --trace "$R" /bin/echo hi)
has 'the trace shows write(1, "hi\n", 3) = 3' "$out" 'write(1, "hi\n", 3) = 3'
has "the trace shows the exit" "$out" "+++ exited with 0 +++"
out=$(mb --trace "$R" /bin/sh -c '/bin/ls /dev >/dev/null; echo done')
has "the tracer follows a forked child" "$out" '[pid 2] execve("/bin/ls"'
out=$(mb --trace "$R" /bin/sh -c 'mount -n -t tmpfs none /mnt')
has "the trace shows a refused syscall (EPERM)" "$out" "= -1 EPERM"
out=$(mb --trace --keep-caps --no-seccomp "$R" /bin/sh -c 'mount -n -t tmpfs none /mnt')
has "...and the same syscall working with protections off" "$out" 'mount("none", "/mnt", "tmpfs", 32768, 0) = 0'
mb --trace "$R" /bin/sh -c 'exit 7' >/dev/null; eq "the exit code comes through the tracer" "$?" 7

# ---------- phase 6: networking ----------
group "phase 6: networking"
# start without a bridge, so the first --net run has to create it from scratch
$SUDO ip link del minibox0 2>/dev/null
IFS_CMD='ip -o addr | cut -d" " -f2 | sort -u | xargs | sed "s/^/ifs=/"'
out=$(mb "$R" /bin/sh -c "$IFS_CMD")
has "without --net the container only has lo" "$out" "ifs=lo"
out=$(mb --net "$R" /bin/sh -c "$IFS_CMD; ip route; ping -c2 -W2 10.200.0.1")
has "with --net it also has eth0"          "$out" "ifs=eth0 lo"
has "the default route is the bridge"      "$out" "default via 10.200.0.1"
has "the container can ping the host side" "$out" "received, 0% packet loss"
has "minibox created the bridge with 10.200.0.1/24" "$(ip -br addr show minibox0 2>&1)" "10.200.0.1/24"

if command -v nc >/dev/null 2>&1; then
    nc -l -p 9000 > "$TMP/got" 2>/dev/null &
    listener=$!
    sleep 1
    mb --net "$R" /bin/sh -c 'echo hello-from-container | nc -w2 10.200.0.1 9000' >/dev/null
    sleep 1
    kill "$listener" 2>/dev/null; wait "$listener" 2>/dev/null
    eq "TCP works from the container to the host" "$(cat "$TMP/got")" "hello-from-container"
else
    skip "TCP from the container to the host" "nc is not installed"
fi

out=$(mb "$R" /bin/sh -c 'v=$(cat /proc/sys/vm/overcommit_ratio); echo $v > /proc/sys/vm/overcommit_ratio && echo WRITABLE')
has   "/proc/sys is read-only inside the container" "$out" "Read-only file system"
hasnt "...so host-wide settings cannot be changed"  "$out" "WRITABLE"
out=$(mb --net "$R" /bin/sh -c 'ip link add x type dummy; ifconfig eth0 down')
has "the container cannot reconfigure its network" "$out" "not permitted"

# ---------- command line, exit codes, cleanup ----------
group "command line and cleanup"
$SUDO "$MB" >/dev/null 2>&1;                       eq "no arguments: usage, exit code 2" "$?" 2
$SUDO "$MB" run --mem abc "$R" /bin/true >/dev/null 2>&1; eq "a bad option value is rejected (exit 2)" "$?" 2
out=$(mb "$R" /bin/nope); rc=$?
has "a missing command is reported" "$out" "No such file or directory"
eq  "...with exit code 127" "$rc" 127
mb "$R" /bin/sh -c 'exit 7' >/dev/null;            eq "the command's exit code 7 comes through" "$?" 7

mb --net "$R" /bin/sleep 60 >/dev/null &
pid=$!
sleep 2
$SUDO pkill -INT -x minibox
wait "$pid"; eq "a Ctrl+C style stop kills the container (137)" "$?" 137

sleep 3
n=$(ip -br link | grep -c '^mbh');                          eq "no virtual cables left"  "$n" 0
n=$(ls /sys/class/net/minibox0/brif 2>/dev/null | wc -l);   eq "no ports left on the bridge" "$n" 0
n=$(ls /sys/fs/cgroup/minibox 2>/dev/null | grep -cE '^[0-9]+$'); eq "no cgroup folders left" "$n" 0
n=$(pgrep -c -x minibox);                                   eq "no minibox processes left" "$n" 0

printf '\n%d passed, %d failed, %d skipped\n' "$pass" "$fail" "$skipped"
[ "$fail" -eq 0 ]
