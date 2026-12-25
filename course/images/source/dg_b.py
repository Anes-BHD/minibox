from lib import *
from dg_a import row


# ------------------------------------------------------------------ module 3
@figure("d3_1", 820, 430)
def _(d):
    L, R = 170, 610
    a = d.box(40, 20, 260, 46, "bash  (PID 1680)", [], "blue", h=46)
    d.line((L, 66), (L, 400), "#c3cad4", 2, True)
    d.arrow([(L, 118), (R - 130, 118)], "fork()", 0.5, color="#173a7a", width=2.2)
    c = d.box(R - 130, 96, 260, 46, "child  (PID 1681)", ["a copy of bash"], "green", h=46) if False else None
    c = d.box(R - 130, 90, 260, 56, "child  (PID 1681)", ["a copy of bash"], "green", h=56)
    d.line((R, 146), (R, 400), "#c3cad4", 2, True)
    # parent waits
    d.raw('<rect x="%d" y="150" width="14" height="170" rx="4" fill="#e0a526" fill-opacity="0.35" stroke="#e0a526"/>' % (L - 7))
    d.text(L + 18, 190, "wait() ... sleeping", 12.5, "regular", "#7a4b00")
    e = d.box(R - 130, 170, 260, 56, "exec(\"/usr/bin/ls\")", ["now it is ls"], "amber", h=56, size=12)
    r = d.box(R - 130, 252, 260, 44, "runs, then exit()", [], "gray", h=44)
    d.arrow([(R, 146), (R, 170)], width=1.6)
    d.arrow([(R, 226), (R, 252)], width=1.6)
    d.arrow([(R - 130, 330), (L + 10, 330)], "SIGCHLD + exit status", 0.5, color="#15803d", width=2.2)
    d.line((R, 296), (R, 330), LINE, 1.6)
    d.box(40, 350, 260, 44, "continues", [], "green", h=44)


@figure("d3_2", 1000, 450)
def _(d):
    new = d.pill(24, 100, "new", "gray", 13)
    ready = d.box(150, 76, 170, 64, "READY (R)", ["waiting for a CPU"], "blue", h=64, size=12)
    run = d.box(460, 76, 170, 64, "RUNNING (R)", ["on a CPU"], "green", h=64, size=12)
    zom = d.box(780, 76, 170, 64, "ZOMBIE (Z)", ["exited, not yet reaped"], "red", h=64, size=11.5)
    gone = d.pill(840, 214, "gone", "gray", 13)
    sleep = d.box(290, 262, 200, 64, "SLEEPING (S or D)", ["waiting for an event"], "amber", h=64, size=12)
    stop = d.box(610, 262, 170, 64, "STOPPED (T)", ["frozen by a signal"], "gray", h=64, size=12)
    d.arrow([(new.x + new.w, 112), (150, 108)], "fork", 0.5)
    d.arrow([(320, 98), (460, 98)], "scheduler picks it", 0.5)
    d.arrow([(460, 124), (320, 124)], "time slice used up", 0.5, loff=(0, 22))
    d.arrow([(630, 108), (780, 108)], "exit", 0.5)
    d.arrow([(865, 140), (865, 214)], "parent calls wait()", 0.5, loff=(-120, 0))
    d.arrow([(520, 140), (520, 200), (400, 200), (400, 262)])
    d.text(510, 190, "waits for input, timer, disk", 12, "regular", MUTED, "end")
    d.arrow([(290, 300), (235, 300), (235, 140)], "woken up", 0.5)
    d.arrow([(580, 140), (580, 200), (695, 200), (695, 262)], "SIGSTOP", 0.5, loff=(30, 0))
    d.arrow([(695, 326), (695, 392), (180, 392), (180, 140)], "SIGCONT: back to READY", 0.45)


@figure("d3_3", 900, 330)
def _(d):
    segs = [("A", "blue", 150), ("B", "green", 120), ("A", "blue", 110), ("C", "amber", 140), ("B", "green", 100), ("A", "blue", 120)]
    x = 40; xs = []
    for name, k, w in segs:
        d.box(x, 60, w - 8, 56, "process " + name, [], k, h=56)
        xs.append((x, w)); x += w
    d.text(x + 14, 94, "...", 20, "bold", MUTED)
    d.arrow([(40, 140), (x + 60, 140)], width=2)
    d.text(x + 64, 145, "time", 12.5, "medium", MUTED)
    d.text(40, 40, "one CPU runs one process at a time", 13, "medium", MUTED)
    b1 = xs[0][0] + xs[0][1] - 4; b2 = xs[1][0] + xs[1][1] - 4
    for bx, col in ((b1, "#b42318"), (b2, "#b54708")):
        d.line((bx, 60), (bx, 150), col, 2)
    d.box(40, 190, 400, 72, "A's time slice ended: preempted", ["an involuntary context switch"], "red", h=72, size=12.5)
    d.box(470, 190, 400, 72, "B asked for input and blocked", ["a voluntary context switch"], "amber", h=72, size=12.5)
    d.arrow([(b1, 150), (b1, 176), (240, 176), (240, 190)], width=1.6, color="#b42318")
    d.arrow([(b2, 150), (b2, 176), (670, 176), (670, 190)], width=1.6, color="#b54708")
    d.text(450, 300, "every switch is a context switch: save one task's registers, load the next one's", 12.5, "regular", MUTED, "middle")


@figure("d3_4", 940, 330)
def _(d):
    d.text(150, 30, "fork()", 15, "bold", INK, "middle")
    p = d.box(60, 50, 180, 64, "parent", ["memory"], "blue", h=64)
    c = d.box(60, 170, 180, 64, "child", ["a copy of the memory"], "green", h=64, size=12)
    d.arrow([p.b(), c.t()], "copies", 0.5)
    d.text(150, 270, "a copy", 12.5, "regular", MUTED, "middle")
    d.line((314, 40), (314, 290), "#d6dbe3", 1.4, True)
    d.text(470, 30, "clone(CLONE_VM | FS | FILES | SIGHAND | THREAD)", 13, "bold", INK, "middle")
    g = d.group(345, 50, 250, 184, "one process", "blue", dashed=False)
    d.text(470, 96, "memory and files are shared", 12, "regular", MUTED, "middle")
    for i, nme in enumerate(("thr 1", "thr 2", "thr 3")):
        d.box(361 + i * 76, 122, 66, 56, nme, [], "white", h=56, tsize=13)
    d.text(470, 270, "threads share almost everything", 12.5, "regular", MUTED, "middle")
    d.line((626, 40), (626, 290), "#d6dbe3", 1.4, True)
    d.text(790, 30, "clone(CLONE_NEW...)", 13, "bold", INK, "middle")
    d.group(658, 50, 250, 184, "host view", "gray", dashed=False)
    d.group(688, 90, 190, 124, "new namespaces", "green")
    d.box(713, 130, 140, 64, "child", ["its own view"], "white", h=64, size=12)
    d.text(790, 270, "a process with new namespaces", 12.5, "regular", MUTED, "middle")


# ------------------------------------------------------------------ module 4
@figure("d4_1", 920, 540)
def _(d):
    d.text(24, 28, "process A: its page table", 14, "bold", "#173a7a")
    d.text(460, 28, "PHYSICAL RAM (page frames)", 14, "bold", "#7a4b00", "middle")
    d.text(896, 28, "process B: its page table", 14, "bold", "#173a7a", "end")
    rows = [("A.p0", "frame"), ("shared code", "frame"), ("A.p2", "frame"), ("B.p0", "frame"), ("B.p2", "frame"), ("B.p3", "frame")]
    y0 = 50; rh = 62
    fr = []
    for i, (n, _) in enumerate(rows):
        k = "purple" if n == "shared code" else "amber"
        fr.append(d.box(360, y0 + i * rh, 200, 46, n, [], k, h=46))
    A = [("page 0", 0, "blue"), ("page 1  (code)", 1, "blue"), ("page 2  (heap)", 2, "blue"), ("page 3  (never touched)", None, "white")]
    for i, (n, tgt, k) in enumerate(A):
        yy = y0 + i * rh
        b = d.box(24, yy, 210, 46, n, [], k, h=46, tsize=13, dashed=(tgt is None))
        if tgt is not None: d.arrow([b.r(), fr[tgt].l()], width=1.8)
        else:
            d.arrow([b.r(), (340, b.cy)], dashed=True, head=False, color="#b42318")
            d.text(287, b.cy - 8, "no frame yet", 12, "bold", "#b42318", "middle")
    B = [("page 1  (code)", 1), ("page 0", 3), ("page 2  (heap)", 4), ("page 3  (stack)", 5)]
    rowsB = [1, 3, 4, 5]
    for (n, tgt), r in zip(B, rowsB):
        b = d.box(686, y0 + r * rh, 210, 46, n, [], "blue", h=46, tsize=13)
        d.arrow([b.l(), fr[tgt].r()], width=1.8)
    d.box(24, 450, 872, 70, "the MMU and the TLB do the translation in hardware", ["page 3 of process A has no frame yet: touching it causes a page fault"], "gray", h=70, size=12.5)


@figure("d4_2", 820, 490)
def _(d):
    a = d.box(60, 20, 480, 54, "the program writes to p[off]", ["a page that was never used before"], "blue", h=54, size=12.5)
    b = d.box(60, 106, 480, 54, "the CPU finds no page-table entry", ["page fault: an alarm to the kernel (ring 0)"], "red", h=54, size=12.5)
    q = d.box(60, 192, 480, 54, "kernel: is this address part of a mapping?", [], "amber", h=54)
    d.arrow([a.b(), b.t()], width=2); d.arrow([b.b(), q.t()], width=2)
    no = d.box(600, 270, 190, 54, "SIGSEGV", ["the program is killed"], "red", h=54, size=12)
    yes = d.box(60, 288, 480, 80, "take a free page frame", ["fill it with zeros", "write the page-table entry, return"], "green", h=80, size=12.5)
    d.arrow([(540, 219), (695, 219), (695, 270)], "no", 0.5, color="#b42318", width=2, loff=(0, 0))
    d.arrow([q.b(), yes.t()], "yes", 0.5, color="#15803d", width=2)
    end = d.box(60, 410, 480, 60, "the CPU retries the write: it works", ["the program never noticed"], "gray", h=60, size=12.5)
    d.arrow([yes.b(), end.t()], width=2)


@figure("d4_3", 940, 300)
def _(d):
    segs = [("anonymous", "heap, stacks", "cannot be dropped: swap or kill", "blue", 300), ("kernel", "Slab, PageTables", "", "purple", 170),
            ("page cache", "Cached", "reclaimable: dropped first", "green", 270), ("free", "", "", "gray", 120)]
    x = 24; xs = []
    for t, s1, s2, k, w in segs:
        lines = [l for l in (s1, s2) if l]
        d.box(x, 40, w - 8, 110, t, lines, k, h=110, size=12.5)
        xs.append((x, w - 8)); x += w
    cx0 = xs[2][0]; cx1 = xs[3][0] + xs[3][1]
    d.arrow([(cx0, 178), (cx1, 178)], head=True, both=True, width=2, color="#15803d")
    d.text((cx0 + cx1) / 2, 204, "available  \u2248  free + the reclaimable part", 13, "bold", "#14532d", "middle")
    d.text(24, 30, "what fills 1 GiB of RAM (not to scale)", 12.5, "medium", MUTED)
    d.text(24, 250, "\u201cfree\u201d alone looks small on a healthy machine: Linux uses spare RAM as cache.", 12.5, "regular", MUTED)
    d.text(24, 272, "Read the \u201cavailable\u201d column instead.", 12.5, "regular", MUTED)


@figure("d4_4", 900, 450)
def _(d):
    s0 = d.box(24, 20, 400, 56, "a program touches a new page", ["no free frame is left"], "blue", h=56, size=12.5)
    s1 = d.box(24, 120, 400, 56, "reclaim: drop clean cache", [], "green", h=56)
    s2 = d.box(24, 220, 400, 56, "swap out anonymous pages", ["(only if swap exists)"], "amber", h=56, size=12.5)
    s3 = d.box(24, 320, 400, 80, "OOM killer", ["choose a victim by oom_score \u2192 SIGKILL", "the shell reports exit code 137"], "red", h=80, size=12.5)
    d.arrow([s0.b(), s1.t()], width=2)
    d.arrow([s1.b(), s2.t()], "not enough", 0.5, color="#b42318", width=2)
    d.arrow([s2.b(), s3.t()], "still not enough", 0.5, color="#b42318", width=2)
    ok = d.box(560, 118, 300, 60, "the allocation succeeds", ["the program carries on"], "green", h=60, size=12.5)
    d.arrow([s1.r(), (560, s1.cy)], "enough", 0.5, color="#15803d", width=2)
    d.arrow([s2.r(), (710, s2.cy), (710, 178)], "enough", 0.3, color="#15803d", width=2)
    d.box(500, 330, 360, 70, "inside a cgroup at its memory.max", ["the victim is chosen only among that cgroup"], "gray", h=70, size=12)


# ------------------------------------------------------------------ module 5
@figure("d5_1", 640, 250)
def _(d):
    d.text(24, 26, "ls -l shows this for each file:", 13, "medium", MUTED)
    parts = [("-", "file type", "- file, d directory, l symlink, c char device", "gray", 90),
             ("rw-", "owner (user)", "", "blue", 150), ("r--", "group", "", "green", 150), ("---", "other", "everybody else", "amber", 150)]
    x = 24
    for ch, lab, sub, k, w in parts:
        fill, stroke, tc = KINDS[k]
        d.raw('<rect x="%d" y="44" width="%d" height="70" rx="10" fill="%s" stroke="%s" stroke-width="1.6"/>' % (x, w, fill, stroke))
        d.text(x + w / 2, 92, ch, 32, "bold", tc, "middle", mono=True)
        d.line((x + w / 2, 114), (x + w / 2, 140), stroke, 1.6)
        d.text(x + w / 2, 160, lab, 14, "bold", tc, "middle")
        if sub: d.text(x + w / 2, 180, sub if len(sub) < 18 else "", 12, "regular", MUTED, "middle")
        x += w + 12
    d.text(24, 214, "file type: - file, d directory, l symlink, c char device ...", 12.5, "regular", MUTED)


@figure("d5_2", 900, 330)
def _(d):
    d.text(24, 28, "directory /tmp/demo  (itself an inode with a list of entries)", 13, "medium", MUTED)
    d.raw('<rect x="24" y="44" width="330" height="40" rx="8" fill="#eaf2ff" stroke="#6ea0f5" stroke-width="1.6"/>')
    d.text(40, 70, "name", 13, "bold", "#173a7a"); d.text(210, 70, "inode no.", 13, "bold", "#173a7a")
    rowsy = [("a.txt", "262200"), ("hard.txt", "262200"), ("soft.txt", "262201")]
    ys = []
    for i, (n, ino) in enumerate(rowsy):
        y = 84 + i * 50
        d.raw('<rect x="24" y="%d" width="330" height="50" fill="#ffffff" stroke="#a3acb9" stroke-width="1.4"/>' % y)
        d.text(40, y + 31, n, 14, "regular", INK, mono=True); d.text(210, y + 31, ino, 14, "regular", INK, mono=True)
        ys.append(y + 25)
    i1 = d.box(520, 70, 360, 100, "inode 262200", ["link count 2, owner, mode, size", "pointers to data blocks"], "green", h=100, size=12.5)
    dat = d.box(660, 190, 220, 44, "data: \u201chello\u201d", [], "white", h=44)
    d.arrow([i1.b(0.65), dat.t(0.5)], width=1.6)
    i2 = d.box(520, 250, 360, 70, "inode 262201  (type: symlink)", ["content = the text \u201ca.txt\u201d, a path resolved each time"], "purple", h=70, size=12)
    d.arrow([(354, ys[0]), (520, 100)], width=1.8); d.arrow([(354, ys[1]), (520, 140)], width=1.8)
    d.arrow([(354, ys[2]), (385, ys[2]), (385, 285), (520, 285)], width=1.8)
    d.text(452, 196, "a hard link:", 12, "bold", "#14532d", "middle")
    d.text(452, 212, "two names,", 12, "regular", MUTED, "middle")
    d.text(452, 228, "one inode", 12, "regular", MUTED, "middle")


@figure("d5_3", 820, 470)
def _(d):
    c1 = d.box(60, 20, 300, 44, "cat /etc/hostname", [], "white", h=44, mono_lines=False)
    c2 = d.box(440, 20, 300, 44, "cat /proc/version", [], "white", h=44)
    v = d.box(60, 110, 680, 62, "VFS", ["open, read, close: find the mount, call its filesystem"], "blue", h=62, size=12.5)
    d.arrow([c1.b(), (c1.cx, 110)], "system calls", 0.5); d.arrow([c2.b(), (c2.cx, 110)])
    e = d.box(60, 224, 300, 70, "ext4", ["on /dev/sda1"], "amber", h=70, size=12.5)
    p = d.box(440, 224, 300, 70, "proc", ["generated by the kernel, not on any disk"], "purple", h=70, size=12.5)
    d.arrow([(210, 172), (210, 224)], width=1.8); d.arrow([(590, 172), (590, 224)], width=1.8)
    b = d.box(60, 342, 300, 40, "block layer", [], "gray", h=40)
    dd = d.box(60, 410, 300, 40, "disk driver \u2192 disk", [], "dark", h=40)
    d.arrow([e.b(), b.t()], width=1.8); d.arrow([b.b(), dd.t()], width=1.8)


@figure("d5_4", 860, 460)
def _(d):
    def chip(x, y, s, k="white"):
        return d.box(x, y, tw(s, 13, "bold") + 24, 34, s, [], k, h=34, tsize=13, radius=8)
    d.group(24, 20, 812, 100, "merged: what the container sees", "green", dashed=False)
    chip(44, 62, "a.txt (edited)"); chip(210, 62, "new.txt"); d.text(330, 84, "gone.txt is hidden", 12.5, "regular", MUTED)
    d.group(24, 170, 812, 120, "upperdir (writable)", "amber", dashed=False)
    ua = chip(200, 214, "a.txt"); d.text(286, 236, "a copy-up of the lower a.txt", 12.5, "regular", INK)
    chip(540, 214, "new.txt"); d.text(630, 236, "created here", 12.5, "regular", INK)
    g = chip(44, 214, "gone.txt", "red"); d.text(g.x, 276, "a whiteout (char device 0/0)", 12, "regular", "#7f1d1d")
    d.group(24, 340, 812, 100, "lowerdir (read-only, shared)", "blue", dashed=False)
    la = chip(200, 384, "a.txt"); chip(44, 384, "gone.txt"); d.text(300, 406, "never changed", 12.5, "regular", MUTED)
    d.arrow([(430, 170), (430, 120)], "read / write", 0.5, both=True)
    d.arrow([la.t(), ua.b()], "copy-up on first write", 0.5, dashed=True, color="#b54708", width=1.8)


if __name__ == "__main__":
    import sys
    render_all("out", only=set(sys.argv[1:]) or None)
