"""Ferry report from a journal: where the ferries and the land vehicles are every turn.
usage: python -I ferry_report.py journal.tsv save.SAV"""
import sys, os
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from savelib import *
from collections import defaultdict, Counter

s = Save(sys.argv[2])
vehicles = defaultdict(dict)   # turn -> id -> row
kres = defaultdict(Counter)
for line in open(sys.argv[1]):
    p = line.rstrip("\n").split("\t")
    if p[0] == "V":
        turn, fac, vid, name, x, y = int(p[1]), int(p[2]), int(p[3]), p[4], int(p[5]), int(p[6])
        vehicles[turn][vid] = (fac, name, x, y)
    elif p[0] == "K":
        kres[(int(p[1]), int(p[2]))][p[10]] += 1

def is_ferry(name):
    return "Ferry" in name or "Transport" in name

for t in sorted(vehicles):
    rows = vehicles[t]
    for fac in (1, 2):
        ferries = [(vid, r) for vid, r in rows.items() if r[0] == fac and is_ferry(r[1])]
        landers = [(vid, r) for vid, r in rows.items() if r[0] == fac and not is_ferry(r[1]) and "Garrison" not in r[1]]
        aboard = [vid for vid, r in landers if is_ocean(s, r[2], r[3])]
        # crossed: Gaians (south) now north of the strait, Hive (north) now south of it, on land
        crossed = [vid for vid, r in landers if not is_ocean(s, r[2], r[3]) and ((fac == 1 and r[3] <= 21) or (fac == 2 and r[3] >= 24))]
        print("turn %2d F%d ferries %s | land attackers %d aboard %d crossed %d | K %s" % (
            t, fac, [(r[2], r[3]) for vid, r in ferries], len(landers), len(aboard), len(crossed), dict(kres[(t, fac)])))
