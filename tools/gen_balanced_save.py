"""Adds a symmetric army to both factions (13 garrisons and 26 attackers each) placed in their own bases."""
import os, sys, random
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from savelib import *

# usage: python -I gen_balanced_save.py output.SAV [source.sav]
# the source defaults to patch/saves/test_combat.sav
SRC = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "patch", "saves", "test_combat.sav")
DST = sys.argv[1]
s = Save(SRC)
assert s.veh_count == 8

INF, SPEEDER, HOVER, FOIL, CRUISER, NEEDLE, COPTER, GRAV, MISSILE = range(9)
ART, SOPOR, WAVE = 0x8000, 0x1000000, 0x2000000

def roster(f):
    return {
        "garrison":  find_unit(s, f, INF, 0, 0, 2),
        "shock":     find_unit(s, f, INF, 7, 0, 1),
        "battery":   find_unit(s, f, INF, 7, ART),
        "gasshock":  find_unit(s, f, INF, 7, SOPOR),
        "tank":      find_unit(s, f, HOVER, 7, 0),
        "gastank":   find_unit(s, f, HOVER, 7, SOPOR),
        "wavetank":  find_unit(s, f, HOVER, 7, WAVE),
        "ship":      find_unit(s, f, CRUISER, 7, 0),
        "jet":       find_unit(s, f, NEEDLE, 7, 0, 0),
        "copter":    find_unit(s, f, COPTER, 7, 0, 0),
        "wavecopter":find_unit(s, f, COPTER, 7, WAVE),
        "grav":      find_unit(s, f, GRAV, 7, 0),
    }

# per faction: attackers (same for both), one garrison defender per base
ATTACKERS = [("shock",5),("gasshock",1),("battery",3),("tank",5),("gastank",1),("wavetank",1),
             ("ship",3),("jet",2),("copter",2),("wavecopter",1),("grav",2)]
DOMAIN = {"ship":"sea","jet":"any","copter":"any","grav":"any"}  # everything else: land

rng = random.Random(20261205)
summary = {}
for f in (1, 2):
    r = roster(f)
    bases = [s.base(i) for i in range(s.base_count) if s.base(i)["faction"] == f]
    land = [b for b in bases if not is_ocean(s, b["x"], b["y"])]
    sea = [b for b in bases if is_ocean(s, b["x"], b["y"])]
    pools = {"land": land[:], "sea": sea[:], "any": bases[:]}
    for p in pools.values():
        rng.shuffle(p)
    cursor = {"land": 0, "sea": 0, "any": 0}
    counts = {}
    # garrisons
    for b in bases:
        add_vehicle(s, f, r["garrison"], b["x"], b["y"])
    for key, n in ATTACKERS:
        dom = DOMAIN.get(key, "land")
        pool = pools[dom]
        assert pool, (f, dom)
        for _ in range(n):
            b = pool[cursor[dom] % len(pool)]
            cursor[dom] += 1
            add_vehicle(s, f, r[key], b["x"], b["y"])
            counts.setdefault(b["name"], []).append(key)
    summary[f] = (len(bases), len(land), len(sea), counts)

check(s)
open(DST, "wb").write(s.pack())
print("written", DST, "vehicles", len(s.vehs)//VEH_SIZE)
for f in (1, 2):
    nb, nl, ns, counts = summary[f]
    print("faction", f, "bases", nb, "land", nl, "sea", ns)
    for name, items in counts.items():
        print("   ", name, items)
