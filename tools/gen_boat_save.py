"""Boat test: a land colony stands in a sea base of a faction that has no transport.
The base has to build a transport next, not one more colony.
"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from savelib import *

# usage: python -I gen_boat_save.py source.SAV [output.SAV]
# without an output lists the factions of the source with a sea base
COLONY_POD = 0
TRANSPORT_WEAPON = 19  # WPN_TROOP_TRANSPORT
s = Save(sys.argv[1])
bases = [s.base(i) for i in range(len(s.bases) // BASE_SIZE)]
vehicles = [s.veh(i) for i in range(s.veh_count)]

def transports(faction):
    return sum(v["faction"] == faction and s.unit(v["unit_id"])["weapon"] == TRANSPORT_WEAPON for v in vehicles)

candidates = [b for b in bases if is_ocean(s, b["x"], b["y"])]
for b in candidates:
    print("faction %d base %s (%d,%d) pop %d, transports of the faction %d" % (b["faction"], b["name"], b["x"], b["y"], b["pop"], transports(b["faction"])))

if len(sys.argv) > 2:
    base = [b for b in candidates if transports(b["faction"]) == 0][0]
    add_vehicle(s, base["faction"], COLONY_POD, base["x"], base["y"])
    check(s)
    open(sys.argv[2], "wb").write(s.pack())
    print("Colony Pod added to", base["name"])
