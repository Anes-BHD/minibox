"""Tiny SVG diagram library for the Linux course. One style for every figure."""
import html, os, subprocess
from PIL import ImageFont

FONT_DIR = "/usr/share/fonts/opentype/inter/"
_F = {}


def font(size, weight="regular", mono=False):
    key = (size, weight, mono)
    if key not in _F:
        if mono:
            p = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono%s.ttf" % ("-Bold" if weight == "bold" else "")
        else:
            p = FONT_DIR + {"regular": "Inter-Regular.otf", "bold": "Inter-SemiBold.otf", "medium": "Inter-Medium.otf"}[weight]
        _F[key] = ImageFont.truetype(p, size)
    return _F[key]


def tw(s, size=13, weight="regular", mono=False):
    return font(size, weight, mono).getlength(s)


SANS = "Inter, 'DejaVu Sans', Arial, sans-serif"
MONO = "'DejaVu Sans Mono', monospace"

# fill, stroke, title colour
KINDS = {
    "blue":   ("#eaf2ff", "#6ea0f5", "#173a7a"),
    "green":  ("#e8f7ee", "#58b57e", "#14532d"),
    "amber":  ("#fff4dc", "#e0a526", "#7a4b00"),
    "red":    ("#fde9e9", "#e07070", "#7f1d1d"),
    "purple": ("#f1ecff", "#9b82e6", "#43238a"),
    "gray":   ("#f3f4f6", "#a3acb9", "#27303b"),
    "dark":   ("#1f2937", "#111827", "#ffffff"),
    "white":  ("#ffffff", "#a3acb9", "#27303b"),
}
INK = "#27303b"
MUTED = "#5b6675"
LINE = "#475467"


class Box:
    def __init__(self, x, y, w, h):
        self.x, self.y, self.w, self.h = x, y, w, h

    def t(self, dx=0.5): return (self.x + self.w * dx, self.y)
    def b(self, dx=0.5): return (self.x + self.w * dx, self.y + self.h)
    def l(self, dy=0.5): return (self.x, self.y + self.h * dy)
    def r(self, dy=0.5): return (self.x + self.w, self.y + self.h * dy)
    @property
    def cx(self): return self.x + self.w / 2
    @property
    def cy(self): return self.y + self.h / 2


class D:
    def __init__(self, w, h, name):
        self.w, self.h, self.name = w, h, name
        self.parts = []
        self.rects = []; self.texts = []; self.segs = []; self._own = None

    # ---- primitives
    def raw(self, s): self.parts.append(s)

    def text(self, x, y, s, size=13, weight="regular", color=INK, anchor="start", mono=False, italic=False, halo=False):
        s = s.replace('`', '')
        _w = tw(s, size, weight, mono)
        _x0 = x - _w / 2 if anchor == 'middle' else (x - _w if anchor == 'end' else x)
        self.texts.append((_x0, y - size * 0.8, _x0 + _w, y + size * 0.25, s, self._own))
        fam = MONO if mono else SANS
        fw = {"regular": 400, "medium": 500, "bold": 600}[weight]
        extra = ' font-style="italic"' if italic else ""
        halo_s = ' stroke="#ffffff" stroke-width="4" paint-order="stroke" stroke-linejoin="round"' if halo else ""
        self.raw('<text x="%.1f" y="%.1f" font-family="%s" font-size="%s" font-weight="%d" fill="%s" text-anchor="%s"%s%s style="font-feature-settings:\'cv05\'">%s</text>'
                 % (x, y, fam, size, fw, color, anchor, extra, halo_s, html.escape(s, quote=False)))

    def box(self, x, y, w=None, hh=None, title=None, lines=(), kind="blue", minw=0, minh=0, align="center",
            size=13, tsize=14, pad=12, mono_lines=False, dashed=False, radius=10, lh=None, h=None):
        h = h if h is not None else hh
        lines = list(lines)
        lh = lh or (size + 6)
        content_w = 0
        if title: content_w = max(content_w, tw(title, tsize, "bold"))
        for ln in lines: content_w = max(content_w, tw(ln, size, "regular", mono_lines))
        W = w if w is not None else max(minw, content_w + 2 * pad)
        title_h = (tsize + 7) if title else 0
        total = title_h + len(lines) * lh - (6 if lines else 0)
        H = h if h is not None else max(minh, total + 2 * pad)
        self.rects.append((x, y, x + W, y + H, title or (lines[0] if lines else '')))
        fill, stroke, tcol = KINDS[kind]
        lcol = "#cbd5e1" if kind == "dark" else INK
        dash = ' stroke-dasharray="6 4"' if dashed else ""
        self.raw('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="%d" fill="%s" stroke="%s" stroke-width="1.6"%s/>'
                 % (x, y, W, H, radius, fill, stroke, dash))
        y0 = y + (H - total) / 2
        if title:
            if align == "center": self.text(x + W / 2, y0 + tsize * 0.92, title, tsize, "bold", tcol, "middle")
            else: self.text(x + pad, y0 + tsize * 0.92, title, tsize, "bold", tcol, "start")
        for i, ln in enumerate(lines):
            by = y0 + title_h + i * lh + size * 0.92
            if align == "center": self.text(x + W / 2, by, ln, size, "regular", lcol, "middle", mono_lines)
            else: self.text(x + pad, by, ln, size, "regular", lcol, "start", mono_lines)
        return Box(x, y, W, H)

    def group(self, x, y, w, h, label=None, kind="gray", dashed=True, lsize=12):
        fill, stroke, tcol = KINDS[kind]
        dash = ' stroke-dasharray="7 5"' if dashed else ""
        self.raw('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="14" fill="%s" fill-opacity="0.45" stroke="%s" stroke-width="1.5"%s/>'
                 % (x, y, w, h, fill, stroke, dash))
        if label: self.text(x + 14, y + 20, label, lsize, "bold", tcol)
        return Box(x, y, w, h)

    def pill(self, x, y, s, kind="gray", size=12):
        w = tw(s, size, "medium") + 18
        fill, stroke, tcol = KINDS[kind]
        self.raw('<rect x="%.1f" y="%.1f" width="%.1f" height="%d" rx="%d" fill="%s" stroke="%s" stroke-width="1.2"/>' % (x, y, w, size + 10, (size + 10) // 2, fill, stroke))
        self.text(x + w / 2, y + size + 1.5, s, size, "medium", tcol, "middle")
        return Box(x, y, w, size + 10)

    def arrow(self, pts, label=None, lpos=0.5, dashed=False, color=LINE, both=False, lside="auto", lsize=12, width=1.8, head=True, loff=(0, 0)):
        d = "M " + " L ".join("%.1f %.1f" % p for p in pts)
        _id = len(self.segs) + 1000 * len(self.parts)
        for _i in range(len(pts) - 1): self.segs.append((pts[_i][0], pts[_i][1], pts[_i + 1][0], pts[_i + 1][1], _id, width))
        dash = ' stroke-dasharray="6 5"' if dashed else ""
        me = ' marker-end="url(#ah)"' if head else ""
        ms = ' marker-start="url(#ahs)"' if both else ""
        self.raw('<path d="%s" fill="none" stroke="%s" stroke-width="%s" stroke-linejoin="round" stroke-linecap="round"%s%s%s/>' % (d, color, width, dash, me, ms))
        if label:
            # label position along the longest segment
            segs = [(pts[i], pts[i + 1]) for i in range(len(pts) - 1)]
            lens = [abs(b[0] - a[0]) + abs(b[1] - a[1]) for a, b in segs]
            i = max(range(len(segs)), key=lambda k: lens[k])
            (x1, y1), (x2, y2) = segs[i]
            mx, my = x1 + (x2 - x1) * lpos + loff[0], y1 + (y2 - y1) * lpos + loff[1]
            horiz = abs(x2 - x1) >= abs(y2 - y1)
            self._own = _id
            if horiz:
                self.text(mx, my - 7, label, lsize, "regular", MUTED, "middle", halo=True)
            else:
                self.text(mx + 8, my + 4, label, lsize, "regular", MUTED, "start", halo=True)
            self._own = None

    def line(self, p1, p2, color="#c3cad4", width=1.4, dashed=False):
        self.segs.append((p1[0], p1[1], p2[0], p2[1], -1, width))
        dash = ' stroke-dasharray="5 5"' if dashed else ""
        self.raw('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="%s" stroke-width="%s"%s/>' % (p1[0], p1[1], p2[0], p2[1], color, width, dash))

    def title(self, s, sub=None):
        self.text(24, 30, s, 17, "bold", "#111827")
        if sub: self.text(24, 50, sub, 12.5, "regular", MUTED)

    def audit(self):
        iss = []
        W, H = self.w, self.h
        R = self.rects
        for i in range(len(R)):
            for j in range(i + 1, len(R)):
                a, b = R[i], R[j]
                gx = max(b[0] - a[2], a[0] - b[2]); gy = max(b[1] - a[3], a[1] - b[3])
                inside = (a[0] <= b[0] and a[1] <= b[1] and a[2] >= b[2] and a[3] >= b[3]) or (b[0] <= a[0] and b[1] <= a[1] and b[2] >= a[2] and b[3] >= a[3])
                if inside: continue
                if gx < 8 and gy < 8:
                    iss.append("boxes touch/overlap (gap %.0f,%.0f): '%s' / '%s'" % (gx, gy, a[4], b[4]))
        for (x0, y0, x1, y1, t, own) in [(a - 3, b - 3, c + 3, d_ + 3, t, o) for (a, b, c, d_, t, o) in self.texts]:
            if x0 < 4 or y0 < 2 or x1 > W - 4 or y1 > H - 2: iss.append("text near/over canvas edge: '%s'" % t[:40])
            for (a0, b0, a1, b1, rt) in R:
                inter = not (x1 <= a0 or x0 >= a1 or y1 <= b0 or y0 >= b1)
                cont = x0 >= a0 + 8 and x1 <= a1 - 8 and y0 >= b0 + 3 and y1 <= b1 - 3
                if inter and not cont: iss.append("text '%s' crosses box '%s'" % (t[:30], rt[:25]))
            for (sx0, sy0, sx1, sy1, sid, sw) in self.segs:
                if sid == own: continue
                lx0, lx1 = min(sx0, sx1) - 2, max(sx0, sx1) + 2; ly0, ly1 = min(sy0, sy1) - 2, max(sy0, sy1) + 2
                if not (x1 <= lx0 or x0 >= lx1 or y1 <= ly0 or y0 >= ly1) and (own is not None or sid != -1 or True):
                    # ignore tiny text-line overlaps for group-edge lines? report all
                    iss.append("text '%s' touches a line/arrow" % t[:30])
        for i in range(len(self.texts)):
            for j in range(i + 1, len(self.texts)):
                a, b = self.texts[i], self.texts[j]
                if not (a[2] <= b[0] or a[0] >= b[2] or a[3] <= b[1] or a[1] >= b[3]): iss.append("texts overlap: '%s' / '%s'" % (a[4][:25], b[4][:25]))
        return iss

    # ---- output
    def svg(self):
        defs = ('<defs>'
                '<marker id="ah" viewBox="0 0 10 10" refX="8.6" refY="5" markerUnits="userSpaceOnUse" markerWidth="11" markerHeight="11" orient="auto">'
                '<path d="M 0 0.8 L 9.5 5 L 0 9.2 z" fill="%s"/></marker>'
                '<marker id="ahs" viewBox="0 0 10 10" refX="1.4" refY="5" markerUnits="userSpaceOnUse" markerWidth="11" markerHeight="11" orient="auto-start-reverse">'
                '<path d="M 0 0.8 L 9.5 5 L 0 9.2 z" fill="%s"/></marker>'
                '</defs>' % (LINE, LINE))
        return ('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d">'
                '<rect width="100%%" height="100%%" fill="#ffffff"/>%s%s</svg>' % (self.w, self.h, self.w, self.h, defs, "".join(self.parts)))


REGISTRY = []


def figure(name, w, h):
    """decorator: @figure('d1_1', 900, 500) def f(d): ..."""
    def deco(fn):
        REGISTRY.append((name, w, h, fn))
        return fn
    return deco


def render_all(outdir, only=None, scale=2):
    os.makedirs(outdir, exist_ok=True)
    tmp = os.path.join(outdir, "_tmp")
    os.makedirs(tmp, exist_ok=True)
    for name, w, h, fn in REGISTRY:
        if only and name not in only: continue
        d = D(w, h, name)
        fn(d)
        for _i in d.audit(): print('  AUDIT', name, _i)
        svg = d.svg()
        with open(os.path.join(outdir, name + ".svg"), "w") as f: f.write(svg)
        page = os.path.join(tmp, name + ".html")
        with open(page, "w") as f:
            f.write('<!DOCTYPE html><html><body style="margin:0;background:#fff">%s</body></html>' % svg)
        png = os.path.join(outdir, name + ".png")
        subprocess.run(["google-chrome", "--headless=new", "--disable-gpu", "--hide-scrollbars",
                        "--user-data-dir=" + os.path.join(tmp, "profile"), "--force-device-scale-factor=%d" % scale,
                        "--window-size=%d,%d" % (w, h), "--screenshot=" + png, "file://" + page],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True)
        print("rendered", name)
