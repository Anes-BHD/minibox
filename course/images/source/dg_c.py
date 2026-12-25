from lib import *


def chip(d, x, y, s, k="white", size=13):
    return d.box(x, y, tw(s, size, "bold") + 24, 34, s, [], k, h=34, tsize=size, radius=8)


# ------------------------------------------------------------------ module 6
@figure("d6_1", 880, 500)
def _(d):
    p = d.box(24, 20, 420, 50, "program", ["open(\"/dev/sda\") ... read(...)"], "blue", h=50, size=12.5)
    v = d.box(24, 110, 560, 66, "VFS", ["/dev/sda is a block device node: type b, major 8, minor 0"], "blue", h=66, size=12.5)
    bl = d.box(24, 216, 560, 66, "block layer", ["major 8 selects the registered driver \u201csd\u201d; minor 0 selects disk number 0"], "amber", h=66, size=12.5)
    dr = d.box(24, 322, 560, 56, "driver \u201csd\u201d", ["talks to the controller"], "amber", h=56, size=12.5)
    hw = d.box(24, 418, 560, 56, "the disk", [], "dark", h=56)
    d.arrow([p.b(0.3), (p.x + p.w * 0.3, 110)], "system call", 0.5, width=2)
    d.arrow([(160, 176), (160, 216)], width=2)
    d.arrow([(160, 282), (160, 322)], width=2)
    d.arrow([(160, 378), (160, 418)], width=2)
    irq = d.box(655, 322, 210, 70, "INTERRUPT", ["\u201cdata is ready\u201d"], "red", h=70, size=12.5)
    d.arrow([hw.r(), (760, hw.cy), (760, 392)], "done", 0.5, color="#b42318", width=2.2)
    w = d.box(655, 190, 210, 80, "handler wakes the program", ["its read() returns"], "green", h=80, size=12)
    d.arrow([(760, 322), (760, 270)], width=2.2, color="#b42318")


@figure("d6_2", 860, 290)
def _(d):
    d.text(24, 28, "ls -l /dev/null /dev/sda /dev/sda1", 13, "bold", INK, mono=True)
    rows = [("crw-rw-rw-", "1,", "3", "/dev/null"), ("brw-rw----", "8,", "0", "/dev/sda"), ("brw-rw----", "8,", "1", "/dev/sda1")]
    for i, (m, a, b, n) in enumerate(rows):
        y = 50 + i * 40
        d.raw('<rect x="24" y="%d" width="560" height="34" rx="6" fill="#f3f4f6" stroke="#c3cad4"/>' % y)
        d.text(40, y + 22, m, 14, "regular", INK, mono=True)
        d.raw('<rect x="260" y="%d" width="34" height="34" fill="#eaf2ff" stroke="#6ea0f5"/>' % y); d.text(277, y + 22, a.rstrip(","), 14, "bold", "#173a7a", "middle", mono=True)
        d.raw('<rect x="300" y="%d" width="34" height="34" fill="#fff4dc" stroke="#e0a526"/>' % y); d.text(317, y + 22, b, 14, "bold", "#7a4b00", "middle", mono=True)
        d.text(360, y + 22, n, 14, "regular", INK, mono=True)
    d.line((277, 164), (277, 180), "#6ea0f5", 1.8); d.line((317, 164), (317, 180), "#e0a526", 1.8)
    d.text(270, 198, "major: which driver", 12.5, "bold", "#173a7a", "end")
    d.text(324, 198, "minor: which device", 12.5, "bold", "#7a4b00", "start")
    d.text(24, 250, "c = character device (a stream of bytes)", 12.5, "regular", MUTED)
    d.text(24, 270, "b = block device (fixed-size blocks, random access)", 12.5, "regular", MUTED)
    d.box(610, 50, 226, 130, "/proc/devices", ["Character devices:", "  1 mem", "Block devices:", "  8 sd"], "gray", h=130, size=12, mono_lines=True, align="left")
    d.text(723, 204, "which driver owns which major", 12, "regular", MUTED, "middle")


@figure("d6_3", 640, 430)
def _(d):
    a = d.box(60, 20, 440, 56, "CPU runs program A", ["in ring 3"], "blue", h=56)
    irq = d.pill(330, 100, "a device raises an interrupt (IRQ)", "red", 12.5)
    d.arrow([(330, 118), (284, 118)], width=2, color="#b42318")
    b = d.box(60, 160, 440, 56, "save A's registers", ["switch to ring 0"], "amber", h=56, size=12.5)
    c = d.box(60, 250, 440, 70, "interrupt handler", ["kernel code, quick: marks \u201cdata ready\u201d,", "may defer the rest of the work"], "amber", h=70, size=12.5)
    e = d.box(60, 354, 440, 56, "return", ["restore registers: back to A (or the scheduler picks another)"], "green", h=56, size=12)
    d.arrow([a.b(), (280, 160)], width=2); d.arrow([b.b(), c.t()], width=2); d.arrow([c.b(), e.t()], width=2)


# ------------------------------------------------------------------ module 7
@figure("d7_1", 640, 540)
def _(d):
    steps = [("socket layer", "TCP or UDP: builds segments, keeps connection state", "blue"),
             ("IP layer", "routing decision: which interface, which next hop", "blue"),
             ("netfilter hooks", "firewall rules and NAT", "red"),
             ("link layer", "ARP / neighbour lookup, builds the Ethernet frame", "amber"),
             ("device driver", "the network card queues the frame (module 6)", "amber")]
    p = d.box(24, 14, 400, 44, "program: write() on a socket", [], "gray", h=44)
    y = 90; prev = p
    for t, s, k in steps:
        b = d.box(24, y, 560, 56, t, [s], k, h=56, size=12.5, align="left")
        d.arrow([(60, prev.y + prev.h), (60, y)], width=2)
        prev = b; y += 76
    d.arrow([(60, prev.y + prev.h), (60, y + 14)], width=2)
    d.pill(24, y + 18, "the wire", "dark", 13)


@figure("d7_2", 880, 310)
def _(d):
    d.pill(24, 22, "packet in", "gray", 13)
    pre = d.box(24, 100, 130, 52, "prerouting", [], "amber", h=52, tsize=13)
    d.arrow([(60, 62), (60, 100)], width=2)
    inp = d.box(300, 30, 120, 52, "input", [], "blue", h=52)
    fwd = d.box(300, 170, 120, 52, "forward", [], "blue", h=52)
    prog = d.box(520, 30, 150, 52, "local program", [], "green", h=52, tsize=13)
    out = d.box(720, 30, 120, 52, "output", [], "blue", h=52)
    post = d.box(700, 170, 160, 52, "postrouting", [], "amber", h=52, tsize=13)
    d.arrow([(154, 126), (230, 126), (230, 56), (300, 56)], width=2)
    d.arrow([(154, 126), (230, 126), (230, 196), (300, 196)], width=2)
    d.text(222, 82, "for this host", 12, "regular", MUTED, "end")
    d.text(222, 186, "for someone else", 12, "regular", MUTED, "end") if False else d.text(222, 176, "for someone else", 12, "regular", MUTED, "end")
    d.arrow([inp.r(), prog.l()], width=2)
    d.arrow([prog.r(), out.l()], width=2)
    d.arrow([out.b(), (780, 170)], width=2)
    d.arrow([fwd.r(), (700, 196)], width=2)
    d.arrow([(780, 222), (780, 252)], width=2)
    d.pill(718, 254, "packet out", "gray", 13)


@figure("d7_3", 860, 340)
def _(d):
    d.text(24, 30, "client  127.0.0.1:42182", 13, "bold", "#173a7a")
    d.text(836, 30, "server  127.0.0.1:8080", 13, "bold", "#14532d", "end")
    xl, xr = 120, 740
    d.line((xl, 44), (xl, 330), "#a3acb9", 2.4); d.line((xr, 44), (xr, 330), "#a3acb9", 2.4)
    ev = [(78, "SYN", "r", "[S]", "#b54708"), (112, "SYN-ACK", "l", "[S.]", "#b54708"), (146, "ACK", "r", "[.]   connected", "#15803d"),
          (190, "\u201cGET / HTTP/1.1 ...\u201d  (77 bytes)", "r", "[P.]", "#173a7a"), (224, "ACK", "l", "[.]", MUTED),
          (258, "\u201cHTTP/1.0 200 OK ...\u201d  (185 bytes)", "l", "[P.]", "#173a7a"), (292, "FIN", "l", "[F.]   closing", "#b42318")]
    for y, lab, dr, flag, col in ev:
        if dr == "r": d.arrow([(xl + 3, y), (xr - 3, y + 8)], lab, 0.5, color=col, width=2, lsize=12.5, loff=(0, -2))
        else: d.arrow([(xr - 3, y), (xl + 3, y + 8)], lab, 0.5, color=col, width=2, lsize=12.5, loff=(0, -2))
        d.text(752, y + 14, flag, 12, "regular", MUTED, mono=True) if False else None
    for (y, lab, dr, flag, col), fl in zip(ev, ["[S]", "[S.]", "[.]", "[P.]", "[.]", "[P.]", "[F.]"]):
        d.text(770, y + 12, fl, 12, "bold", MUTED, mono=True)
    d.text(24, 164, "connected", 12.5, "bold", "#15803d"); d.text(24, 304, "closing", 12.5, "bold", "#b42318")


@figure("d7_4", 900, 340)
def _(d):
    d.group(24, 20, 560, 270, "HOST  (default namespace)", "blue", dashed=False)
    d.group(700, 20, 176, 270, "CONTAINER", "green", dashed=False)
    d.text(788, 56, "(own namespace)", 12, "regular", MUTED, "middle")
    e0 = d.box(48, 56, 200, 52, "eth0  10.97.0.16", ["to the internet"], "white", h=52, size=12)
    nat = d.box(48, 132, 200, 52, "NAT (masquerade)", ["postrouting rewrites the source"], "amber", h=52, size=11)
    rt = d.box(48, 208, 200, 52, "routing", ["ip_forward = 1"], "white", h=52, size=12)
    vh = d.box(340, 208, 220, 52, "vh0  10.99.0.1", ["host end of the veth pair"], "white", h=52, size=12)
    vr = d.box(710, 199, 156, 70, "eth0 (= vr0)", ["10.99.0.2", "default via 10.99.0.1"], "white", h=70, size=11)
    d.arrow([rt.t(), nat.b()], width=1.8); d.arrow([nat.t(), e0.b()], width=1.8)
    d.arrow([vh.l(), rt.r()], width=1.8)
    d.arrow([vh.r(), vr.l()], width=2.6, color="#15803d", both=True)
    d.text(642, 222, "veth pair:", 12, "bold", "#14532d", "middle"); d.text(642, 260, "a virtual cable", 12, "regular", MUTED, "middle")
    d.text(450, 322, "packet out: source 10.99.0.2  \u2192  NAT rewrites  \u2192  source 10.97.0.16", 12.5, "medium", MUTED, "middle")


# ------------------------------------------------------------------ module 8
@figure("d8_1", 880, 400)
def _(d):
    d.group(24, 16, 832, 150, "HOST namespaces  (the initial ones)", "blue", dashed=False)
    names = ["pid", "mnt", "net", "uts", "ipc", "user", "cgroup", "time"]
    x = 48
    xs = {}
    for n in names:
        k = "white"
        b = chip(d, x, 56, n, k, 14); xs[n] = b; x += b.w + 14
    d.text(48, 130, "systemd, sshd, your shell ... live here", 12.5, "regular", MUTED)
    d.group(24, 230, 832, 150, "a minibox container", "green", dashed=False)
    own = ["pid", "mnt", "net", "uts", "ipc"]; shared = ["user", "cgroup", "time"]
    x = 48
    d.text(48, 280, "its OWN", 12, "bold", "#14532d")
    cx = {}
    x = 120
    for n in own:
        b = chip(d, x, 262, n, "green", 14); cx[n] = b; x += b.w + 14
    x += 20
    d.text(x, 280, "SHARED with the host", 12, "bold", "#7a4b00"); x += 156
    for n in shared:
        b = chip(d, x, 262, n, "amber", 14); cx[n] = b; x += b.w + 14
    d.text(48, 350, "clone(CLONE_NEWPID | NEWNS | NEWUTS | NEWIPC | NEWNET)", 12, "regular", INK, mono=True)
    for n in shared:
        d.arrow([cx[n].t(), (cx[n].cx, 166)], dashed=True, color="#b54708", width=1.6)
    d.arrow([(440, 166), (440, 230)], head=False, width=0) if False else None


@figure("d8_2", 760, 450)
def _(d):
    d.text(24, 26, "/sys/fs/cgroup", 14, "bold", INK, mono=True)
    d.text(220, 26, "root: subtree_control = cpu memory pids", 12.5, "regular", MUTED)
    def folder(x, y, name, note, k="gray", w=190):
        b = d.box(x, y, w, 34, name, [], k, h=34, tsize=13, radius=8)
        d.text(x + w + 14, y + 22, note, 12.5, "regular", MUTED)
        return b
    folder(50, 46, "user.slice/ ...", "systemd: your login session")
    folder(50, 88, "system.slice/ ...", "systemd: the services")
    folder(50, 130, "lab/", "mkdir lab", "blue")
    d.box(100, 176, 440, 100, "", ["memory.max = 100M", "pids.max = 5", "cpu.max = 20000 100000  (20 % of one CPU)", "cgroup.procs: write a PID here to join"], "white", h=100, size=12, align="left")
    d.line((75, 164), (75, 226), "#c3cad4", 1.6); d.line((75, 226), (100, 226), "#c3cad4", 1.6)
    folder(50, 300, "minibox/", "parent, holds no processes itself", "green")
    d.box(100, 344, 150, 34, "40085/", [], "green", h=34, tsize=13, radius=8)
    d.text(264, 366, "one folder per container (its host PID)", 12.5, "regular", MUTED)
    d.box(100, 390, 440, 50, "", ["memory.max 52428800     pids.max 20", "cpu.max 50000 100000"], "white", h=50, size=12, align="left")
    d.line((25, 60), (25, 317), "#c3cad4", 1.6)
    for yy in (63, 105, 147, 317): d.line((25, yy), (50, yy), "#c3cad4", 1.6)
    d.line((75, 334), (75, 361), "#c3cad4", 1.6); d.line((75, 361), (100, 361), "#c3cad4", 1.6)


@figure("d8_3", 880, 280)
def _(d):
    d.text(440, 26, "a container is an ordinary process with:", 14, "bold", INK, "middle")
    cols = [("namespaces", "what it sees", "module 8: this module", "blue"), ("cgroups", "how much it can use", "module 8: this module", "green"),
            ("root filesystem", "pivot_root", "module 5", "amber"), ("capabilities + seccomp", "what it may ask the kernel", "module 9", "purple")]
    x = 24
    for t, a, b, k in cols:
        d.box(x, 50, 200, 110, t, [a, b], k, h=110, size=12.5)
        x += 212
    d.box(24, 190, 832, 56, "all of it enforced by the one shared host kernel", [], "dark", h=56)
    for i in range(4): d.arrow([(24 + 100 + i * 212, 160), (124 + i * 212, 190)], width=1.8)


# ------------------------------------------------------------------ module 9
@figure("d9_1", 880, 470)
def _(d):
    d.pill(250, 8, "a process wants to do something dangerous, say: mount", "red", 13)
    rows = [("namespaces", "can it even SEE the target?", "module 8", "green"), ("seccomp", "is this system call allowed?", "this module", "amber"),
            ("capabilities", "does it hold CAP_SYS_ADMIN?", "this module", "amber"), ("LSM", "does AppArmor / SELinux allow it?", "this module", "purple"),
            ("no_new_privs", "can it get stronger by exec?", "this module", "blue")]
    y = 52
    prev = None
    for i, (t, q, m, k) in enumerate(rows):
        b = d.box(120, y, 640, 56, "", [], k, h=56)
        d.text(144, y + 34, t, 15, "bold", KINDS[k][2])
        d.text(300, y + 34, q, 14, "regular", INK)
        d.text(740, y + 34, m, 12, "regular", MUTED, "end")
        if i == 0: d.arrow([(440, 36), (440, y)], width=2)
        else: d.arrow([(440, y - 18), (440, y)], width=2, color="#15803d")
        d.text(790, y + 30, "no", 11.5, "bold", "#b42318") if False else None
        y += 74
    d.text(440, y + 8, "a request must pass every layer that applies. Any \u201cno\u201d is final.", 13, "medium", MUTED, "middle")
    d.arrow([(760, 80), (830, 80), (830, 400)], head=False, width=0) if False else None


if __name__ == "__main__":
    import sys
    render_all("out", only=set(sys.argv[1:]) or None)
