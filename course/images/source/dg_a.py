from lib import *


def row(d, cx, y, labels, kind="blue", gap=14, **kw):
    """place auto-sized boxes in a row, centred on cx; labels are str or (title, lines)"""
    items = []
    for lb in labels:
        title, lines = (lb, ()) if isinstance(lb, str) else lb
        w = max([tw(title, kw.get("tsize", 14), "bold") if title else 0] + [tw(l, kw.get("size", 13)) for l in lines]) + 2 * kw.get("pad", 12)
        items.append((title, lines, w))
    total = sum(w for _, _, w in items) + gap * (len(items) - 1)
    x = cx - total / 2
    out = []
    h = kw.pop("h", None)
    for title, lines, w in items:
        out.append(d.box(x, y, w, h, title, lines, kind, **kw))
        x += w + gap
    return out


# ------------------------------------------------------------------ module 1
@figure("d1_1", 880, 580)
def _(d):
    d.group(24, 20, 832, 205, "USER SPACE  \u00b7  ring 3 (user mode)", "blue", dashed=False)
    apps = row(d, 440, 56, ["bash", "ls", "nginx", "docker", "minibox"], "white", gap=18, minw=0)
    libc = d.box(190, 128, 500, 70, "C library (glibc)", ["wrappers: one C function per system call"], "blue", h=70)
    for a_ in apps:
        d.arrow([a_.b(), (a_.cx, 128)], head=True, width=1.4)
    d.line((24, 254), (856, 254), "#b42318", 2, True)
    d.arrow([(440, 198), (440, 274)], color="#b42318", width=2.4)
    d.text(456, 244, "the syscall instruction: the only door", 12, "regular", MUTED)
    d.text(840, 244, "privilege boundary", 12, "bold", "#b42318", "end")
    d.group(24, 274, 832, 208, "KERNEL SPACE  \u00b7  ring 0 (kernel mode)", "amber", dashed=False)
    e = d.box(310, 306, 260, 34, "system call entry", (), "amber", h=34)
    subs = row(d, 440, 358, ["processes", "memory", "filesystems", "network"], "white", gap=14, minw=0)
    drv = d.box(190, 416, 500, 54, "device drivers", ["(some built in, some loadable modules)"], "white", h=54, size=12)
    hw = d.box(190, 506, 500, 58, "HARDWARE", ["CPU \u00b7 RAM \u00b7 disk \u00b7 network card"], "dark", h=58)
    d.arrow([(440, 482), (440, 506)], width=1.8)


@figure("d1_2", 860, 380)
def _(d):
    d.text(130, 34, "user space (ring 3)", 14, "bold", "#173a7a", "middle")
    d.text(700, 34, "kernel (ring 0)", 14, "bold", "#7a4b00", "middle")
    d.line((430, 50), (430, 118), "#c3cad4", 2, True); d.line((430, 240), (430, 360), "#c3cad4", 2, True)
    a = d.box(30, 56, 200, 46, "echo calls write()", [], "white", h=46)
    b = d.box(30, 130, 330, 100, "glibc wrapper", ["rax = number of \u201cwrite\u201d", "rdi = 1,  rsi = \u201chi\\n\u201d,  rdx = 3", "runs the `syscall` instruction"], "blue", align="left", h=100)
    d.arrow([a.b(0.3), (a.x + a.w * 0.3, 130)], width=1.8)
    k = d.box(490, 130, 330, 100, "kernel entry point", ["checks the arguments", "finds what fd 1 is (a terminal)", "hands the bytes to it"], "amber", align="left", h=100)
    d.arrow([(360, 160), (490, 160)], "switch to ring 0", 0.5, color="#b42318", width=2.2)
    d.arrow([(490, 205), (360, 205)], "return, rax = 3", 0.5, color="#15803d", width=2.2)
    c = d.box(30, 280, 230, 52, "continues", ["3 bytes were written"], "green", h=52)
    d.arrow([b.b(0.3), (b.x + b.w * 0.3, 255), (c.cx, 255), (c.cx, 280)], width=1.8)


@figure("d1_3", 860, 360)
def _(d):
    d.text(215, 36, "MONOLITHIC  (Linux)", 15, "bold", INK, "middle")
    d.text(645, 36, "MICROKERNEL", 15, "bold", INK, "middle")
    d.box(40, 56, 350, 74, "apps", ["ring 3"], "blue", h=74)
    d.box(40, 140, 350, 162, "ONE big kernel  (ring 0)", ["scheduler, memory, filesystems,", "network, drivers, modules"], "amber", h=168)
    d.box(470, 56, 350, 106, "apps, drivers, filesystems, network", ["separate programs", "ring 3"], "blue", h=106)
    d.box(470, 172, 350, 130, "tiny kernel  (ring 0)", ["memory, scheduling, messages"], "amber", h=136)
    d.text(215, 336, "a bug in a driver can crash everything", 12.5, "regular", MUTED, "middle")
    d.text(645, 336, "a bug in a driver crashes only that driver", 12.5, "regular", MUTED, "middle")


@figure("d1_4", 900, 480)
def _(d):
    d.text(220, 34, "VIRTUAL MACHINES", 15, "bold", INK, "middle")
    d.text(680, 34, "CONTAINERS", 15, "bold", INK, "middle")
    a1 = d.box(30, 56, 180, 90, "app", ["own kernel"], "blue", h=90)
    a2 = d.box(230, 56, 180, 90, "app", ["own kernel"], "blue", h=90)
    h = d.box(30, 190, 380, 56, "hypervisor", [], "amber", h=56)
    hw = d.box(30, 290, 380, 56, "hardware", [], "dark", h=56)
    d.arrow([a1.b(), (a1.cx, 190)]); d.arrow([a2.b(), (a2.cx, 190)]); d.arrow([h.b(), (h.cx, 290)])
    c1 = d.box(490, 56, 180, 90, "app", [], "blue", h=90)
    c2 = d.box(690, 56, 180, 90, "app", [], "blue", h=90)
    k = d.box(490, 190, 380, 56, "ONE shared host kernel", [], "amber", h=56)
    hw2 = d.box(490, 290, 380, 56, "hardware", [], "dark", h=56)
    d.arrow([c1.b(), (c1.cx, 190)]); d.arrow([c2.b(), (c2.cx, 190)]); d.arrow([k.b(), (k.cx, 290)])
    d.line((450, 50), (450, 380), "#c3cad4", 1.5, True)
    d.text(220, 392, "each VM boots its own kernel", 12.5, "regular", MUTED, "middle")
    d.text(680, 392, "containers are processes on the host kernel", 12.5, "regular", MUTED, "middle")


# ------------------------------------------------------------------ module 2
@figure("d2_1", 800, 590)
def _(d):
    steps = [
        ("FIRMWARE (UEFI)", "reads the EFI System Partition", "gray", "no kernel yet"),
        ("BOOTLOADER (GRUB)", "loads vmlinuz (the kernel) and initrd into RAM, passes the command line", "gray", "no kernel yet"),
        ("KERNEL starts", "sets up the CPU, memory and drivers", "amber", "ring 0"),
        ("INITRAMFS", "a tiny temporary root in RAM: loads disk drivers, finds the real disk", "amber", "ring 0"),
        ("REAL ROOT", "mounts the real root filesystem and starts PID 1", "amber", "ring 0"),
        ("PID 1 (systemd)", "starts the services, then the login prompt", "blue", "ring 3"),
    ]
    y = 56
    d.pill(24, 18, "power on", "gray")
    prev = None
    for t, sub, k, ring in steps:
        b = d.box(24, y, 640, 62, t, [sub], k, h=62, align="left", size=12.5)
        d.pill(684, y + 20, ring, "red" if ring == "ring 0" else ("blue" if ring == "ring 3" else "gray"))
        d.arrow([(60, 46 if not prev else prev.y + prev.h), (60, y)], width=2)
        prev = b
        y += 88

@figure("d2_2", 860, 540)
def _(d):
    d.box(24, 20, 812, 60, "user space", ["programs, libc"], "blue", h=60)
    d.arrow([(430, 80), (430, 112)], width=1.8, both=True)
    d.box(24, 112, 812, 36, "system call interface  (about 400 entry points)", [], "red", h=36)
    d.group(24, 160, 812, 280, "KERNEL", "amber", dashed=False)
    xs = [44, 244, 444, 644]
    names = [("process management", "+ scheduler"), ("memory manager", ""), ("VFS + filesystems", "+ block layer"), ("network stack", "")]
    bx = []
    for x, (t, s) in zip(xs, names):
        bx.append(d.box(x, 192, 172, 80, t, [s] if s else [], "white", h=80))
    drv = d.box(44, 312, 772, 50, "device drivers  +  interrupt handling", [], "white", h=50)
    for b in bx: d.arrow([b.b(), (b.cx, 312)], width=1.4)
    d.box(44, 378, 772, 52, "security hooks (LSM, capabilities, seccomp)", ["run on the way in, at many of the points above"], "purple", h=52)
    d.box(44, 444, 772, 0 + 30, "", [], "white", h=30) if False else None
    d.box(24, 462, 812, 58, "hardware", ["CPU · RAM · disks · network cards"], "dark", h=58)
    d.arrow([(430, 440), (430, 464)], width=1.8)


if __name__ == "__main__":
    import sys
    render_all("out", only=set(sys.argv[1:]) or None)
