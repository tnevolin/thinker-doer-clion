"""Paths of the vehicles of a faction through the turns, by identity.
usage: python -I ferry_paths.py journal.tsv save.SAV faction [name filter]"""
import sys, os
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from savelib import *
from collections import defaultdict
s = Save(sys.argv[2])
fac = int(sys.argv[3])
flt = sys.argv[4] if len(sys.argv) > 4 else None
bases = {(s.base(i)["x"], s.base(i)["y"]): s.base(i) for i in range(s.base_count)}
veh = defaultdict(dict)
names = {}
for line in open(sys.argv[1]):
    p = line.rstrip("\n").split("\t")
    if p[0] == "V" and int(p[2]) == fac:
        pad = int(p[-1])
        veh[pad][int(p[1])] = (int(p[5]), int(p[6]), int(p[7]))
        names[pad] = p[4]
def cls(x, y):
    t = (x, y)
    if is_ocean(s, x, y):
        return "SB" if t in bases else "sea"
    if t in bases:
        return "bas"
    return "N" if y <= 21 else "S"
turns = sorted({t for r in veh.values() for t in r})
print("turns", turns[0], "-", turns[-1])
for pad, rows in sorted(veh.items()):
    name = names[pad]
    if "Garrison" in name or "Sentinel" in name or "Probe" in name and False:
        continue
    if flt and flt not in name:
        continue
    seq = []
    for t in turns:
        if t in rows:
            x, y, order = rows[t]
            seq.append("%s%d,%d" % (cls(x, y), x, y))
        else:
            seq.append("--")
    print(str(pad).rjust(5), name[:20].ljust(20), " ".join(seq))
