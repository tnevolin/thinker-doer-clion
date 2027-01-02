"""Read/write SMAC/SMAX savegames (TERRAN/TERRAE, version 0x56, unencrypted).

Layout follows game_data() in src/savegame.cpp. Everything after the Bases array is kept
as an opaque tail, so a load + save without edits reproduces the file byte for byte.
"""
import struct

UNIT_SIZE = 52
VEH_SIZE = 52
BASE_SIZE = 308
MAP_SIZE = 44

PREFS_LEGACY = 0x31C
PREFS = 0x398
FACTIONS = 0x10660
MFACTIONS = 0x2CE0
RANKINGS = 0x20
MAPHEADER = 0xAA4
MIGHT = 0x3E80
CONTINENTS = 0xE00
UNITS = 0x6800
BUNGLIST = 0x1000

# offsets inside the GamePrefs block (src/engine_data.h)
OFF_GAMESTATE = 48
OFF_VEHCOUNT = 56
OFF_BASECOUNT = 60
OFF_CURRENTTURN = 68
OFF_CURRENTVEHID = 76
OFF_SAVEVERSION = None  # computed below

STATE_IS_SCENARIO = None


class Save:
    def __init__(self, path):
        self.path = path
        d = open(path, "rb").read()
        self.raw = d
        hdr_end = d.index(b"\x1a") + 1
        self.header = d[:hdr_end]
        self.version = struct.unpack_from("<i", d, hdr_end)[0]
        p = hdr_end + 4
        self.legacy_prefs = d[p:p + PREFS_LEGACY]
        p += PREFS_LEGACY
        self.prefs = bytearray(d[p:p + PREFS])
        p += PREFS
        game_state = struct.unpack_from("<i", self.prefs, OFF_GAMESTATE)[0]
        assert not (game_state & 0x10000000), "encrypted save"
        self.game_state = game_state
        self.player_id = struct.unpack_from("<i", d, p)[0]
        a = p
        p += 4
        p += FACTIONS
        p += MFACTIONS
        p += RANKINGS
        self.pre_map = d[hdr_end + 4:p]  # prefs .. rankings, kept opaque (includes prefs copy)
        self.mapheader = bytearray(d[p:p + MAPHEADER])
        self.map_x, self.map_y = struct.unpack_from("<ii", self.mapheader, 0)
        self.sea_level = struct.unpack_from("<i", self.mapheader, 12)[0]
        p += MAPHEADER
        self.map_tiles_n = self.map_y * (self.map_x // 2)
        self.tiles = bytearray(d[p:p + self.map_tiles_n * MAP_SIZE])
        p += self.map_tiles_n * MAP_SIZE
        ax, ay = (self.map_x + 4) // 5, (self.map_y + 4) // 5
        abstract = ay * ((ax + 1) // 2)
        self.abstract = d[p:p + abstract]
        p += abstract
        self.between1 = d[p:p + MIGHT]
        p += MIGHT
        replay = struct.unpack_from("<i", d, p)[0]
        self.between1 += d[p:p + 4 + replay]
        p += 4 + replay
        self.between1 += d[p:p + CONTINENTS]
        p += CONTINENTS
        self.units = bytearray(d[p:p + UNITS])
        p += UNITS
        self.bunglist = d[p:p + BUNGLIST]
        p += BUNGLIST
        self.veh_count = struct.unpack_from("<i", self.prefs, OFF_VEHCOUNT)[0]
        self.base_count = struct.unpack_from("<i", self.prefs, OFF_BASECOUNT)[0]
        self.vehs = bytearray(d[p:p + VEH_SIZE * self.veh_count])
        p += VEH_SIZE * self.veh_count
        self.bases = bytearray(d[p:p + BASE_SIZE * self.base_count])
        p += BASE_SIZE * self.base_count
        self.tail = d[p:]

    def pack(self):
        struct.pack_into("<i", self.prefs, OFF_VEHCOUNT, len(self.vehs) // VEH_SIZE)
        struct.pack_into("<i", self.prefs, OFF_BASECOUNT, len(self.bases) // BASE_SIZE)
        # legacy prefs + prefs + player id + factions... come from pre_map, whose prefs block must follow edits
        pre = bytearray(self.pre_map)
        pre[PREFS_LEGACY:PREFS_LEGACY + PREFS] = self.prefs
        out = bytearray()
        out += self.header
        out += struct.pack("<i", self.version)
        out += pre
        out += self.mapheader
        out += self.tiles
        out += self.abstract
        out += self.between1[:MIGHT + 4 + struct.unpack_from("<i", self.between1, MIGHT)[0]]
        out += self.between1[MIGHT + 4 + struct.unpack_from("<i", self.between1, MIGHT)[0]:]
        out += self.units
        out += self.bunglist
        out += self.vehs
        out += self.bases
        out += self.tail
        return bytes(out)

    # --- accessors
    def unit(self, uid):
        o = uid * UNIT_SIZE
        b = self.units[o:o + UNIT_SIZE]
        name = b[:32].split(b"\0")[0].decode("latin-1")
        (ability, chassis, weapon, armor, reactor, carry, cost, plan, group,
         obsolete, combat, icon, pad1, flags, preq) = struct.unpack_from("<IBBBBBBbbBBbbHh", b, 32)
        return dict(id=uid, name=name, ability=ability, chassis=chassis, weapon=weapon, armor=armor,
                    reactor=reactor, carry=carry, cost=cost, plan=plan, group=group, flags=flags, preq=preq)

    def veh(self, i):
        o = i * VEH_SIZE
        b = self.vehs[o:o + VEH_SIZE]
        f = struct.unpack_from("<hhIHhhBBBBBB4h4hBBBBBbBBBBhhh", b)
        keys = ("x y state flags unit_id pad_0 faction year_end_lurking damage order wp_count patrol "
                "wx0 wx1 wx2 wx3 wy0 wy1 wy2 wy3 morale movement_turns order_auto visibility moves_spent "
                "rotate iter status_icon probe_action probe_sabotage home next prev").split()
        # struct.unpack of 4h in the middle expands to individual items
        return dict(zip(keys, f))

    def base(self, i):
        o = i * BASE_SIZE
        b = self.bases[o:o + BASE_SIZE]
        x, y, fac, fac_former, pop = struct.unpack_from("<hhbbb", b, 0)
        name = b[19:44].split(b"\0")[0].decode("latin-1")
        return dict(i=i, x=x, y=y, faction=fac, pop=pop, name=name)


# ---------------------------------------------------------------- editing
MFACTION_SIZE = MFACTIONS // 8
MFACTION_RULE_MORALE = 1240
VEH_FMT = "<hhIHhhBBBBBB4h4hBBBBBbBBBBhhh"
MIN_IDENTITY = 8193  # MaxVehModNum + 1, see veh_assign_identity


def tile_index(s, x, y):
    assert 0 <= x < s.map_x and 0 <= y < s.map_y and not ((x + y) & 1), (x, y)
    return (x + s.map_x * y) // 2


def tile_altitude(s, x, y):
    return s.tiles[tile_index(s, x, y) * MAP_SIZE] >> 5


def is_ocean(s, x, y):
    return tile_altitude(s, x, y) < 3


def rule_morale(s, faction):
    o = (PREFS_LEGACY + PREFS + 4 + FACTIONS) + faction * MFACTION_SIZE + MFACTION_RULE_MORALE
    return struct.unpack_from("<i", s.pre_map, o)[0]


def base_at(s, x, y):
    for i in range(len(s.bases) // BASE_SIZE):
        b = s.base(i)
        if b["x"] == x and b["y"] == y:
            return b
    return None


def next_identity(s):
    n = len(s.vehs) // VEH_SIZE
    last = MIN_IDENTITY - 1
    for i in range(n - 1, -1, -1):
        if s.veh(i)["pad_0"] >= MIN_IDENTITY:
            last = s.veh(i)["pad_0"]
            break
    used = {s.veh(i)["pad_0"] for i in range(n)}
    ident = last
    while True:
        ident = MIN_IDENTITY if ident >= 0x7FFF else ident + 1
        if ident not in used:
            return ident


def add_vehicle(s, faction, unit_id, x, y):
    """Appends a vehicle the way veh_init + veh_clear + veh_drop leave it."""
    unit = s.unit(unit_id)
    assert unit["flags"] & 1, "unit %d is not active" % unit_id
    assert unit_id < 64 or unit_id // 64 == faction, "unit %d belongs to faction %d" % (unit_id, unit_id // 64)
    n = len(s.vehs) // VEH_SIZE
    base = base_at(s, x, y)
    home = base["i"] if base and base["faction"] == faction and unit["plan"] != 8 else -1
    # the top of the stack at the tile (veh_drop puts the new vehicle on top)
    top = -1
    for i in range(n):
        v = s.veh(i)
        if v["x"] == x and v["y"] == y:
            top = i
            while s.veh(top)["prev"] >= 0:
                top = s.veh(top)["prev"]
            break
    ident = next_identity(s)
    morale = rule_morale(s, faction) & 0xFF
    rec = struct.pack(VEH_FMT, x, y, 0, 0, unit_id, ident, faction, 0, 0, 0, 0, 0,
                      -1, -1, -1, -1, -1, -1, -1, -1,
                      morale, 0, 0, 0, 0, 2, 0, 0, 0, 0, home, top, -1)
    assert len(rec) == VEH_SIZE
    s.vehs += rec
    if top >= 0:
        o = top * VEH_SIZE
        # prev_veh_id_stack is the last int16
        struct.pack_into("<h", s.vehs, o + VEH_SIZE - 2, n)
    return n


def find_unit(s, faction, chassis, weapon=None, ability=0, plan=None):
    hits = []
    for u in range(faction * 64, faction * 64 + 64):
        d = s.unit(u)
        if not d["name"] or not (d["flags"] & 1):
            continue
        if d["chassis"] != chassis or d["ability"] != ability:
            continue
        if weapon is not None and d["weapon"] != weapon:
            continue
        if plan is not None and d["plan"] != plan:
            continue
        hits.append(u)
    assert len(hits) == 1, (faction, chassis, weapon, ability, plan, hits)
    return hits[0]


def check(s):
    """Consistency of the stacks and positions."""
    n = len(s.vehs) // VEH_SIZE
    vs = [s.veh(i) for i in range(n)]
    for i, v in enumerate(vs):
        assert not ((v["x"] + v["y"]) & 1), i
        assert 0 <= v["x"] < s.map_x and 0 <= v["y"] < s.map_y, (i, v["x"], v["y"])
        for k in ("next", "prev"):
            j = v[k]
            assert j == -1 or 0 <= j < n, (i, k, j)
            if j >= 0:
                assert (vs[j]["x"], vs[j]["y"]) == (v["x"], v["y"]), (i, k, j)
                assert vs[j]["prev" if k == "next" else "next"] == i, (i, k, j)
    ids = [v["pad_0"] for v in vs]
    assert len(set(ids)) == len(ids), "duplicate identity"
    tiles = {}
    for i, v in enumerate(vs):
        tiles.setdefault((v["x"], v["y"]), []).append(i)
    for t, members in tiles.items():
        tops = [i for i in members if vs[i]["prev"] < 0]
        bottoms = [i for i in members if vs[i]["next"] < 0]
        assert len(tops) == 1 and len(bottoms) == 1, (t, members)
        # walk the chain: must visit all members
        seen, cur = [], tops[0]
        while cur >= 0:
            seen.append(cur)
            cur = vs[cur]["next"]
        assert sorted(seen) == sorted(members), (t, members, seen)
    return True
