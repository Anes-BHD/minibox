from lib import *


@figure("d10_1", 760, 560)
def _(d):
    d.box(24, 14, 712, 54, "process  (UID 1001, groups: bob, devs)", ["wants to open /srv/proj/plan.txt for writing"], "blue", h=54, size=12.5)
    qs = [("owner of the file?", "check the owner bits  (rw-)", "green"), ("in the file's group?", "check the group bits", "green"),
          ("an ACL entry for me?", "check it, limited by the mask", "green")]
    y = 106
    prev = (380, 68)
    for q, a, k in qs:
        qb = d.box(24, y, 330, 52, q, [], "amber", h=52)
        d.arrow([prev, (189, y)] if prev[0] == 189 else [prev, (prev[0], y - 0) , (189, y)] if False else [(189 if prev[1] != 68 else 189, prev[1]), (189, y)], width=2)
        ab = d.box(440, y, 296, 52, a, [], k, h=52, tsize=13)
        d.arrow([qb.r(), ab.l()], "yes", 0.5, color="#15803d", width=2)
        prev = (189, y + 52)
        y += 100
        if q != qs[-1][0]:
            d.text(200, y - 22, "no", 12, "bold", "#b42318")
    d.text(200, y - 22, "no", 12, "bold", "#b42318")
    d.arrow([(189, y - 48), (189, y)], width=2, color="#b42318") if False else None
    d.arrow([(189, y - 48), (189, y)], width=2)
    fin = d.box(24, y + 0, 330, 52, "check the \u201cother\u201d bits", [], "gray", h=52)
    d.arrow([(189, y - 48), (189, y)], width=2, color="#b42318") if False else None
    d.box(24, y + 78, 712, 52, "exception: UID 0, or CAP_DAC_OVERRIDE, skips all of this", ["module 9"], "purple", h=52, size=12)


@figure("d10_2", 860, 440)
def _(d):
    you = d.box(24, 14, 400, 46, "you:  apt-get install screen", [], "gray", h=46, tsize=13)
    apt = d.box(24, 96, 812, 200, None, [], "blue", h=200)
    d.text(48, 124, "apt", 15, "bold", "#173a7a")
    d.arrow([(60, 60), (60, 96)], width=2)
    steps = ["1. reads /etc/apt/sources.list.d/*.sources: the repositories on the internet",
             "2. downloads the signed Release file, verifies the signature with the key in /usr/share/keyrings",
             "3. reads the package index: versions, dependencies, checksums",
             "4. works out which packages are needed",
             "5. downloads the .deb files and verifies their checksums"]
    for i, t in enumerate(steps): d.text(48, 154 + i * 28, t, 13, "regular", INK)
    dp = d.box(24, 340, 812, 80, "dpkg", ["unpacks the files into /usr, /etc ...   \u00b7   runs the package's install scripts", "updates /var/lib/dpkg/status  (the package database)"], "amber", h=80, tsize=15, size=13, align="left")
    d.arrow([(60, 296), (60, 340)], "hands over the .deb files", 0.5, width=2, loff=(40, 0))


# ------------------------------------------------------------------ module 11
@figure("d11_1", 820, 440)
def _(d):
    rows = [("files and folders", "what programs see", "green", "white"),
            ("filesystem (ext4, vfat, xfs ...)", "decides where files go on the blocks; mkfs creates it", "amber", ""),
            ("optional: LVM logical volume", "a flexible \u201cpartition\u201d you can resize and snapshot", "purple", ""),
            ("partition (sda1)", "a piece of the disk, listed in the partition table", "blue", ""),
            ("disk (sda) or a file (loop0)", "the block device", "dark", "")]
    y = 14; prev = None
    for t, s, k, _ in rows:
        b = d.box(24, y, 772, 58, t, [s], k, h=58, size=12.5, align="left", dashed=(k == "purple"))
        if prev: d.arrow([(60, y - 26), (60, y)], width=2, both=False)
        prev = b; y += 84


@figure("d11_2", 860, 380)
def _(d):
    p1 = d.box(24, 14, 180, 52, "PV /dev/loop0", [], "blue", h=52, tsize=13)
    p2 = d.box(224, 14, 180, 52, "PV /dev/loop1", [], "blue", h=52, tsize=13)
    d.text(440, 46, "two disks given to LVM", 12.5, "regular", MUTED)
    vg = d.box(24, 120, 380, 60, "VG labvg", ["one pool of space (592 MB in Lab 9)"], "amber", h=60, size=12.5)
    d.arrow([p1.b(), (114, 120)], width=2); d.arrow([p2.b(), (314, 120)], width=2)
    lv1 = d.box(24, 240, 180, 60, "LV data", ["/dev/labvg/data"], "green", h=60, size=12)
    lv2 = d.box(224, 240, 180, 60, "LV snap", ["a snapshot"], "green", h=60, size=12)
    d.arrow([(114, 180), (114, 240)], width=2); d.arrow([(314, 180), (314, 240)], width=2)
    d.text(440, 214, "slices of the pool, each a block device", 12.5, "regular", MUTED)
    fs = d.box(24, 330, 180, 40, "ext4 filesystem", [], "white", h=40, tsize=13) if False else None
    fs = d.box(24, 324, 330, 44, "ext4 filesystem  \u2192  mounted on /mnt/lv", [], "gray", h=44, tsize=13)
    d.arrow([(114, 300), (114, 324)], width=2)


@figure("d11_3", 860, 470)
def _(d):
    f = d.box(24, 14, 300, 56, "unit file on disk", ["/etc/systemd/system/X.service"], "gray", h=56, size=12)
    m = d.box(460, 14, 250, 56, "systemd's memory", [], "blue", h=56, tsize=13)
    d.arrow([f.r(), m.l()], "daemon-reload", 0.5, width=2)
    sp = d.pill(24, 96, "systemctl start X", "gray", 13)
    d.arrow([(sp.x + sp.w, 113), (585, 113)], width=2)
    cr = d.box(24, 150, 812, 70, "systemd starts the service", ["creates cgroup /system.slice/X.service and sets MemoryMax, TasksMax ...", "sets up the sandbox (mount namespace, seccomp ...), runs ExecStart"], "amber", h=70, size=12.5)
    d.arrow([m.b(), (585, 150)], width=2)
    ex = d.box(24, 262, 250, 50, "process exits", [], "gray", h=50)
    st = d.box(586, 262, 250, 50, "systemctl stop", [], "gray", h=50)
    d.arrow([(149, 220), (149, 262)], width=2); d.arrow([(711, 220), (711, 262)], width=2)
    d.arrow([st.b(), (711, 350)], width=2); d.pill(666, 350, "inactive", "gray", 13)
    q = d.box(24, 340, 330, 56, "Restart=on-failure and a failure?", [], "blue", h=56, tsize=13)
    d.arrow([ex.b(), (149, 340)], width=2)
    r = d.box(24, 428, 200, 36, "wait RestartSec, start again", [], "green", h=36, tsize=11.5) if False else None
    d.arrow([(354, 368), (440, 368)], "yes", 0.5, color="#15803d", width=2)
    d.box(440, 344, 190, 48, "wait RestartSec, start again", [], "green", h=48, tsize=11.5)
    d.text(24, 424, "no: inactive, or \u201cfailed\u201d if the exit was a failure", 12, "regular", MUTED)
    d.text(440, 424, "too many starts in StartLimitIntervalSec: failed (\u201crepeated too quickly\u201d)", 12, "regular", "#7f1d1d") if False else None
    d.text(440, 424, "too many starts too fast: failed", 12, "regular", "#7f1d1d")
    d.text(440, 442, "(\u201cStart request repeated too quickly\u201d)", 12, "regular", "#7f1d1d")


@figure("d11_4", 860, 320)
def _(d):
    srcs = ["kernel (printk)", "program stdout / stderr", "logger / syslog(3)", "native journal API", "audit records"]
    for i, t in enumerate(srcs):
        b = d.box(24, 14 + i * 58, 220, 44, t, [], "gray", h=44, tsize=12.5, radius=8)
        d.arrow([b.r(), (350, 124 + i * 12)], width=1.6)
    j = d.box(350, 112, 190, 72, "systemd-journald", [], "blue", h=72, tsize=14)
    a = d.box(620, 50, 220, 64, "/var/log/journal", ["persistent, binary"], "green", h=64, size=12) if False else None
    d.arrow([j.r(), (620, 82)], width=2)
    d.box(620, 40, 220, 80, "journal files", ["/var/log/journal  (persistent)", "/run/log/journal  (in memory)"], "green", h=80, size=11.5)
    d.arrow([j.b(0.5), (445, 232), (620, 232)], width=2, label="forwards", lpos=0.5)
    rs = d.box(620, 196, 220, 72, "rsyslog", ["/var/log/syslog, auth.log (text)"], "amber", h=72, size=11.5)
    lr = d.box(620, 290, 220, 26, "logrotate (weekly)", [], "gray", h=26, tsize=11.5) if False else None
    d.arrow([(730, 268), (730, 290)], width=1.8)
    d.pill(660, 290, "logrotate (weekly)", "gray", 12)


# ------------------------------------------------------------------ module 12
@figure("d12_1", 900, 520)
def _(d):
    d.text(150, 24, "client", 14, "bold", "#173a7a", "middle"); d.text(150, 42, "has the private key", 12, "regular", MUTED, "middle")
    d.text(560, 24, "server", 14, "bold", "#14532d", "middle"); d.text(560, 42, "has your public key in authorized_keys", 12, "regular", MUTED, "middle")
    xl, xr = 150, 560
    d.line((xl, 54), (xl, 510), "#a3acb9", 2.4); d.line((xr, 54), (xr, 510), "#a3acb9", 2.4)
    ev = [(80, "connect to port 22", "r", "#173a7a", "", ""),
          (130, "server's host PUBLIC key + proof", "l", "#b54708", "client checks known_hosts|new key? asks you. changed key? REFUSE", ""),
          (190, "encrypted channel set up", "b", "#15803d", "", ""),
          (250, "\u201cI am alice; I offer public key K\u201d", "r", "#173a7a", "Lab 2: \u201cOffering public key\u201d", ""),
          (310, "\u201cK is in authorized_keys: send proof\u201d", "l", "#b54708", "Lab 2: \u201cServer accepts key\u201d", ""),
          (370, "signature by the PRIVATE key (it never leaves the client)", "r", "#173a7a", "server checks the signature with K", ""),
          (440, "session starts", "l", "#15803d", "Lab 2: \u201cAuthenticated ... publickey\u201d", "")]
    for y, lab, dr, col, note, _ in ev:
        if dr == "r": d.arrow([(xl + 3, y), (xr - 3, y + 8)], lab, 0.5, color=col, width=2, lsize=12.5, loff=(0, -2))
        elif dr == "l": d.arrow([(xr - 3, y), (xl + 3, y + 8)], lab, 0.5, color=col, width=2, lsize=12.5, loff=(0, -2))
        else: d.arrow([(xl + 3, y), (xr - 3, y)], lab, 0.5, color=col, width=2.6, both=True, lsize=12.5, loff=(0, -2))
        if note:
            for j, part in enumerate(note.split("|")): d.text(580, y + 4 + j * 16 - (8 if "|" in note else 0), part, 12, "regular", MUTED)


@figure("d12_2", 900, 440)
def _(d):
    d.pill(24, 14, "packet arrives", "gray", 13)
    d.arrow([(60, 50), (60, 80)], width=2)
    r = d.box(24, 80, 400, 56, "chain input (policy drop)", [], "amber", h=56, tsize=14)
    d.text(444, 100, "rules are checked top to bottom, first match wins", 12.5, "regular", MUTED)
    rules = [("1. ct state established,related", "accept", "green"), ("2. iif lo", "accept", "green"), ("3. tcp dport 22", "accept", "green"), ("4. tcp dport 8080 \u2192 reject", "reject", "red")]
    y = 160
    for t, a, k in rules:
        b = d.box(24, y, 400, 40, t, [], "white", h=40, tsize=12.5)
        d.pill(444, y + 6, a, k, 12.5)
        d.text(520, y + 25, "(stop)", 12, "regular", MUTED) if False else None
        y += 52
    d.box(24, y + 4, 400, 44, "no rule matched: the policy decides", ["drop in this lab"], "red", h=44, tsize=13, size=12) if False else None
    nm = d.box(24, y + 4, 400, 56, "no rule matched", ["the chain's policy decides: drop (silently)"], "red", h=56, size=12.5)
    d.arrow([(224, 136), (224, 160)], width=1.8)
    for i in range(3): d.arrow([(224, 200 + i * 52), (224, 212 + i * 52)], width=1.8, color="#b42318") if False else None


# ------------------------------------------------------------------ module 13
@figure("d13_1", 900, 548)
def _(d):
    q = d.pill(450 - (tw("\u201cit is slow / down / full\u201d", 14, "medium") + 18) / 2, 6, "\u201cit is slow / down / full\u201d", "red", 14)
    s1 = d.box(24, 52, 852, 52, "1. snapshot first", ["uptime, free, df, ss, journalctl: keep the output"], "gray", h=52, size=12.5)
    s2 = d.box(24, 140, 852, 34, "2. which resource?   USE: utilization, saturation, errors", [], "blue", h=34, tsize=13)
    cols = [("CPU", "top: us / sy", "load vs CPUs"), ("memory", "free: available", "OOM in dmesg"), ("disk", "vmstat: wa, b", "iostat util"), ("network", "ss: SYN-SENT", "timeout or refused?"), ("a service", "systemctl status", "journalctl -u")]
    w = 160; gap = 13
    for i, (t, a, b) in enumerate(cols):
        x = 24 + i * (w + gap) + (852 - 5 * w - 4 * gap) / 2
        d.box(x, 194, w, 82, t, [a, b], "white", h=82, size=11.5, tsize=14)
        d.arrow([(x + w / 2, 174), (x + w / 2, 194)], width=1.6)
        d.arrow([(x + w / 2, 276), (x + w / 2, 298)], width=1.6, head=False)
    d.line((24 + 82, 298), (24 + 852 - 82, 298), LINE, 1.8)
    d.arrow([(450, 298), (450, 320)], width=2)
    s3 = d.box(24, 320, 852, 54, "3. which process?", ["ps / top / lsof / ss -p   (one process, one cause)"], "blue", h=46, size=12)
    s4 = d.box(24, 402, 852, 54, "4. what does it do?", ["strace: calls and errno   \u00b7   perf: functions"], "amber", h=46, size=12)
    s5 = d.box(24, 484, 852, 46, "5. change ONE thing, check the symptom, write it down", [], "green", h=46, tsize=13)
    d.arrow([(450, 374), (450, 402)], width=2); d.arrow([(450, 456), (450, 484)], width=2); d.arrow([(450, 34), (450, 52)], width=2)
    d.arrow([(450, 104), (450, 140)], width=2)



@figure("d7_5", 900, 250)
def _(d):
    segs = [("Ethernet header", ["MAC src / dst"], "amber", 200), ("IP header", ["IP src / dst"], "blue", 170), ("TCP header", ["ports, seq"], "purple", 170),
            ("your data", ["\u201cGET / ...\u201d"], "green", 220), ("trailer", [""], "gray", 90)]
    x = 24; pos = []
    for t, l, k, w in segs:
        d.box(x, 50, w - 8, 76, t, [l[0]] if l[0] else [], k, h=76, size=12.5)
        pos.append((x, w - 8)); x += w
    d.text(24, 30, "one Ethernet frame on the wire (not to scale)", 12.5, "medium", MUTED)
    labs = [("link layer", 0, 0, "#7a4b00"), ("internet layer", 1, 1, "#173a7a"), ("transport layer", 2, 2, "#43238a"), ("application", 3, 3, "#14532d")]
    for t, a, b, col in labs:
        x0 = pos[a][0] + 6; x1 = pos[b][0] + pos[b][1] - 6
        d.line((x0, 144), (x1, 144), col, 2.4)
        d.line((x0, 138), (x0, 144), col, 2.4); d.line((x1, 138), (x1, 144), col, 2.4)
        d.text((x0 + x1) / 2, 168, t, 13, "bold", col, "middle")
    d.text(24, 220, "each layer adds its own header around what the layer above handed down", 12.5, "regular", MUTED)


@figure("d13_2", 900, 400)
def _(d):
    t = d.box(24, 14, 852, 92, "your terminal", ["read:   top  ps  free  vmstat  iostat  ss  lsof  df  journalctl  dmesg", "trace:  strace (watch the calls)     perf (sample the CPU)"], "dark", h=92, size=12.5, mono_lines=True, align="left")
    cols = [("/proc, /sys", "the kernel's own numbers", "read", "green"), ("ptrace, perf events", "module 2: the kernel stops or samples", "watch / sample", "amber"), ("journal + kernel log buffer", "text the kernel and services wrote", "read", "blue")]
    xs = [24, 322, 620]
    for (a, b, v, k), x in zip(cols, xs):
        d.arrow([(x + 128, 106), (x + 128, 190)], v, 0.5, width=2, loff=(0, 0))
        d.box(x, 190, 256, 76, a, [b], k, h=76, size=12)
        d.arrow([(x + 128, 266), (x + 128, 300), (450, 300), (450, 316)] if x != 322 else [(x + 128, 266), (x + 128, 316)], width=1.8, head=(x == 322))
    d.line((152, 300), (748, 300), LINE, 1.8)
    d.arrow([(450, 300), (450, 316)], width=2)
    d.box(300, 316, 300, 56, "the running kernel", [], "gray", h=56, tsize=15)


if __name__ == "__main__":
    import sys
    render_all("out", only=set(sys.argv[1:]) or None)
