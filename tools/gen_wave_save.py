"""Adds Hive garrisons (plain, AAA, ECM) and Gaian Wave/plain attackers to compare the Wave ability in the AI valuation."""
import os, sys, random
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from savelib import *

# usage: python -I gen_wave_save.py output.SAV [source.sav]
# the source defaults to patch/saves/test_combat.sav
SRC = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "patch", "saves", "test_combat.sav")
DST = sys.argv[1]
s = Save(SRC)
INF, HOVER, CRUISER, NEEDLE, COPTER, GRAV = 0, 2, 4, 5, 6, 7
ART, SOPOR, WAVE, AAA, JAM = 0x8000, 0x1000000, 0x2000000, 0x100, 0x200

def gaian(key):
    return {"garrison": find_unit(s, 1, INF, 0, 0, 2),
            "tank": find_unit(s, 1, HOVER, 7, 0), "wavetank": find_unit(s, 1, HOVER, 7, WAVE),
            "jet": find_unit(s, 1, NEEDLE, 7, 0, 0), "wavejet": find_unit(s, 1, NEEDLE, 7, WAVE),
            "copter": find_unit(s, 1, COPTER, 7, 0, 0), "wavecopter": find_unit(s, 1, COPTER, 7, WAVE),
            "grav": find_unit(s, 1, GRAV, 7, 0), "wavegrav": find_unit(s, 1, GRAV, 7, WAVE)}[key]

hive = {"plain": find_unit(s, 2, INF, 0, 0, 2), "aaa": find_unit(s, 2, INF, 0, AAA, 2), "ecm": find_unit(s, 2, INF, 0, JAM, 2)}
rng = random.Random(7)

# Hive: garrisons only, three kinds rotating over its bases
hb = [s.base(i) for i in range(s.base_count) if s.base(i)["faction"] == 2]
for k, b in enumerate(hb):
    add_vehicle(s, 2, hive[["plain", "aaa", "ecm"][k % 3]], b["x"], b["y"])
# Gaians: a garrison per base, one of every tested attacker twice, spread over land bases
gb = [s.base(i) for i in range(s.base_count) if s.base(i)["faction"] == 1]
for b in gb:
    add_vehicle(s, 1, gaian("garrison"), b["x"], b["y"])
land = [b for b in gb if not is_ocean(s, b["x"], b["y"])]
k = 0
for key in ("tank", "wavetank", "jet", "wavejet", "copter", "wavecopter", "grav", "wavegrav"):
    for _ in range(2):
        b = land[k % len(land)]; k += 1
        add_vehicle(s, 1, gaian(key), b["x"], b["y"])
check(s)
open(DST, "wb").write(s.pack())
print("written", DST, "vehicles", len(s.vehs) // VEH_SIZE)
for k, b in enumerate(hb):
    print("  Hive", b["name"], b["x"], b["y"], ["plain", "aaa", "ecm"][k % 3])
