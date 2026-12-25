import dg_a, dg_b, dg_c, dg_d
from lib import REGISTRY, D
tot = 0
for name, w, h, fn in REGISTRY:
    d = D(w, h, name); fn(d)
    for i in sorted(set(d.audit())): print(name, "|", i); tot += 1
print("issues:", tot, "figures:", len(REGISTRY))
