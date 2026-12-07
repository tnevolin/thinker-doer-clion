"""Ferry test: the continent is cut by a strait (two rows of ocean), Gaians in the south, Hive in the north.
Every land vehicle must be ferried to reach an enemy base. Both factions get Transport Foils at their ocean bases
and land attackers only (no ships, no aircraft), so that the ferry mechanics is not disturbed by other fights.
"""
import os, sys, random, struct
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from savelib import *

# usage: python -I gen_ferry_save.py output.SAV [source.sav]
SRC = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, "..", "patch", "saves", "test_combat.sav")
DST = sys.argv[1]
COPTER = os.path.join(HERE, "..", "patch", "saves", "test_copter.SAV")
s = Save(SRC)
assert s.veh_count == 8

STRAIT_ROWS = (22, 23)
FERRIES_PER_FACTION = 3
TILE_ITEMS, TILE_LANDMARKS, TILE_VISIBLE, TILE_OWNER, TILE_REGION, TILE_VAL3 = 8, 12, 16, 7, 3, 5

# ---------------------------------------------------------------- the strait
carved = 0
for y in STRAIT_ROWS:
    for x in range(s.map_x):
        if (x + y) & 1:
            continue
        assert base_at(s, x, y) is None
        o = tile_index(s, x, y) * MAP_SIZE
        if tile_altitude(s, x, y) < 3:
            continue
        s.tiles[o] = (2 << 5) | (s.tiles[o] & 0x1F)
        s.tiles[o + TILE_VAL3] &= 0x3F
        s.tiles[o + TILE_OWNER] = 0xFF
        struct.pack_into("<II", s.tiles, o + TILE_ITEMS, 0, 0)
        for k in range(7):
            struct.pack_into("<I", s.tiles, o + TILE_VISIBLE + 4 * k, 0)
        carved += 1

# regions: the land is split in two, the strait joins the main sea
W, H = s.map_x, s.map_y

def neighbours(x, y):
    for dx, dy in ((1, 1), (1, -1), (-1, 1), (-1, -1), (2, 0), (-2, 0), (0, 2), (0, -2)):
        nx, ny = (x + dx) % W, y + dy
        if 0 <= ny < H:
            yield nx, ny

def region_of(x, y):
    return s.tiles[tile_index(s, x, y) * MAP_SIZE + TILE_REGION]

land = {(x, y) for y in range(H) for x in range(W) if not ((x + y) & 1) and not is_ocean(s, x, y) and region_of(x, y) == 1}
components = []
seen = set()
for t in sorted(land):
    if t in seen:
        continue
    comp = [t]
    seen.add(t)
    stack = [t]
    while stack:
        c = stack.pop()
        for n in neighbours(*c):
            if n in land and n not in seen:
                seen.add(n)
                comp.append(n)
                stack.append(n)
    components.append(comp)
components.sort(key=len, reverse=True)
newRegions = [1, 5, 6, 7, 8][:len(components)]
assert len(components) <= 5
continents = bytearray(s.between1)
contOffset = len(continents) - CONTINENTS

def set_count(region, delta=None, value=None):
    o = contOffset + region * 28
    current = struct.unpack_from("<i", continents, o)[0]
    struct.pack_into("<i", continents, o, value if value is not None else current + delta)

for comp, region in zip(components, newRegions):
    for (x, y) in comp:
        s.tiles[tile_index(s, x, y) * MAP_SIZE + TILE_REGION] = region
    set_count(region, value=len(comp))
for y in STRAIT_ROWS:
    for x in range(W):
        if (x + y) & 1:
            continue
        o = tile_index(s, x, y) * MAP_SIZE
        if s.tiles[o + TILE_REGION] == 1:
            s.tiles[o + TILE_REGION] = 65
set_count(65, delta=carved)
s.between1 = bytes(continents)

# ---------------------------------------------------------------- the ferry design
copter = Save(COPTER)
record = bytearray(copter.units[3 * UNIT_SIZE:4 * UNIT_SIZE])
assert copter.unit(3)["weapon"] == 19
record[:32] = b"Foil Ferry".ljust(32, b"\0")
struct.pack_into("<h", record, 50, -1)
ferryUnits = {}
for f in (1, 2):
    slot = next(u for u in range(f * 64, f * 64 + 64) if not s.unit(u)["name"])
    s.units[slot * UNIT_SIZE:(slot + 1) * UNIT_SIZE] = record
    ferryUnits[f] = slot

# ---------------------------------------------------------------- the armies
INF, SPEEDER, HOVER, FOIL, CRUISER, NEEDLE, COPTER_CH, GRAV, MISSILE = range(9)
ART, SOPOR, WAVE = 0x8000, 0x1000000, 0x2000000

def roster(f):
    return {
        "garrison": find_unit(s, f, INF, 0, 0, 2),
        "shock":    find_unit(s, f, INF, 7, 0, 1),
        "battery":  find_unit(s, f, INF, 7, ART),
        "gasshock": find_unit(s, f, INF, 7, SOPOR),
        "tank":     find_unit(s, f, HOVER, 7, 0),
        "gastank":  find_unit(s, f, HOVER, 7, SOPOR),
    }

ATTACKERS = [("shock", 5), ("gasshock", 1), ("battery", 3), ("tank", 5), ("gastank", 1)]

rng = random.Random(20261207)
for f in (1, 2):
    r = roster(f)
    bases = [s.base(i) for i in range(s.base_count) if s.base(i)["faction"] == f]
    land_bases = [b for b in bases if not is_ocean(s, b["x"], b["y"])]
    sea_bases = [b for b in bases if is_ocean(s, b["x"], b["y"])]
    rng.shuffle(land_bases)
    for b in bases:
        add_vehicle(s, f, r["garrison"], b["x"], b["y"])
    cursor = 0
    for key, n in ATTACKERS:
        for _ in range(n):
            b = land_bases[cursor % len(land_bases)]
            cursor += 1
            add_vehicle(s, f, r[key], b["x"], b["y"])
    for i in range(FERRIES_PER_FACTION):
        b = sea_bases[i % len(sea_bases)]
        add_vehicle(s, f, ferryUnits[f], b["x"], b["y"])

check(s)
open(DST, "wb").write(s.pack())
print("written", DST, "vehicles", len(s.vehs) // VEH_SIZE, "carved", carved, "components", [len(c) for c in components])
