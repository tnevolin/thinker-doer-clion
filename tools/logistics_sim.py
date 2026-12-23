"""
Toy simulation of a unit travelling through unfriendly (neutral) territory, and a scoring bench for
travel time formulas. It does not use the game; it is a stand-alone model of the movement rules.

Model
  Square grid, 8 neighbours, one move per turn.
  The traveler cannot enter a tile holding an unfriendly unit or base, and cannot move from a ZOC tile
  to a ZOC tile (ZOC = next to an unfriendly unit or base). A world built without ZOC stands for sea.
  Fixed obstacles: bases and standing units (crawlers). Field units wander: formers work a tile for
  4-10 turns inside their base radius, marching units go between the interior and the front.

Modes
  python tools/logistics_sim.py survey   out.json     crossing times by density, depth and passage width
  python tools/logistics_sim.py facts    out.json     crossing and approach times for two base layouts by
                                                      moving and standing units per base, and for an open
                                                      field by land share and unit density
  python tools/logistics_sim.py accuracy out.json     predicted against simulated time for each formula
  python tools/logistics_sim.py stability out.json    turn-to-turn change of the prediction for a fixed trip,
                                                      and the time of a traveler steered by each formula
  Add trials=N to change the number of trips per case.

Formulas scored
  E   empty map distance
  A   exact positions of all units, a forbidden ZOC-to-ZOC move costs P
  B   the blur used by the game now (wtp_aiRoute.cpp populateImpediments), neutral land units
  C   fixed obstacles exact; each field unit is a weight of one shared among the tiles it can reach in K
      turns; a tile costs the weight covering it times the detour one blocker there would force (cap P)
  G   fixed obstacles only, field units ignored
  D   density formula fitted to the facts table by tools/logistics_fit.py: a tile costs a slowdown computed
      from the passable share, standing blockers and moving unit weight in a window around it
  H   fixed obstacles exact as in C; moving units cost by the moving term of D; plus P times the weight of
      moving units on tiles where one blocker cuts the way
  S   H with the simple moving term: 2 c_m^2 / D, closed share from 0.8 standing and 0.25 moving coverage
  X   H without the density term: moving units cost only where one blocker cuts the way
"""
import sys
import json
import math
import random
import time
from collections import deque
from heapq import heappush, heappop
from multiprocessing import Pool

N8 = [(-1, -1), (0, -1), (1, -1), (-1, 0), (1, 0), (-1, 1), (0, 1), (1, 1)]
RING2 = [(dx, dy) for dx in range(-2, 3) for dy in range(-2, 3) if max(abs(dx), abs(dy)) == 2]
PAIRS = [(p, (-p[0], -p[1])) for p in RING2 if p > (-p[0], -p[1])]
INF = float('inf')
P_FIXED = 30.0          # C: price of a ZOC-to-ZOC move across fixed obstacles
P_LIST = [5, 10, 20, 40]
WINDOW = 5              # C: how far around a blocker the detour is searched
DET_CACHE = {}


class World:
    def __init__(self, W, H, wrap, passable, use_zoc=True):
        self.W, self.H, self.wrap, self.use_zoc = W, H, wrap, use_zoc
        self.n = W * H
        self.passable = passable
        self.nb = [[] for _ in range(self.n)]
        for y in range(H):
            for x in range(W):
                i = y * W + x
                if not passable[i]:
                    continue
                for dx, dy in N8:
                    j = self.at(i, dx, dy)
                    if j >= 0 and passable[j]:
                        self.nb[i].append(j)
        self.occ = [0] * self.n
        self.zoc = [0] * self.n
        self.fix_occ = [0] * self.n
        self.fix_zoc = [0] * self.n
        self.units = []
        self.bases = []
        self.standing = []
        self.geo_key = None
        self.det = {}
        self.mark = [0] * self.n
        self.stamp = 0

    def at(self, i, dx, dy):
        x, y = i % self.W + dx, i // self.W + dy
        if self.wrap:
            x %= self.W
        elif x < 0 or x >= self.W:
            return -1
        if y < 0 or y >= self.H:
            return -1
        return y * self.W + x

    def add_block(self, i):
        self.occ[i] += 1
        if self.use_zoc:
            zoc = self.zoc
            for j in self.nb[i]:
                zoc[j] += 1

    def del_block(self, i):
        self.occ[i] -= 1
        if self.use_zoc:
            zoc = self.zoc
            for j in self.nb[i]:
                zoc[j] -= 1

    def add_fixed(self, i, base):
        self.add_block(i)
        self.fix_occ[i] += 1
        if self.use_zoc:
            for j in self.nb[i]:
                self.fix_zoc[j] += 1
        (self.bases if base else self.standing).append(i)

    def cheb(self, a, b):
        W = self.W
        dx = abs(a % W - b % W)
        if self.wrap:
            dx = min(dx, W - dx)
        return max(dx, abs(a // W - b // W))


# ---------------------------------------------------------------- wandering units

class Unit:
    __slots__ = ('pos', 'pools', 'dwells', 'k', 'target', 'dwell', 'stuck')


def add_unit(w, rng, pools, dwells):
    free = [i for i in pools[0] if not w.occ[i]]
    if not free:
        return
    u = Unit()
    u.pos = rng.choice(free)
    u.pools, u.dwells, u.k = pools, dwells, 0
    u.target = u.pos
    u.dwell = rng.randint(0, dwells[0][1])
    u.stuck = 0
    w.add_block(u.pos)
    w.units.append(u)


def unit_step(w, u, rng, trav):
    if u.dwell > 0:
        u.dwell -= 1
        return
    if u.pos == u.target or u.stuck >= 2:
        u.k = (u.k + 1) % len(u.pools)
        u.target = rng.choice(u.pools[u.k])
        u.stuck = 0
        return
    d0 = w.cheb(u.pos, u.target)
    occ = w.occ
    cands = [j for j in w.nb[u.pos] if not occ[j] and j != trav and w.cheb(j, u.target) < d0]
    # the traveler's own ZOC binds the unit
    if trav >= 0 and w.use_zoc and w.cheb(u.pos, trav) <= 1:
        cands = [j for j in cands if w.cheb(j, trav) > 1]
    if not cands:
        u.stuck += 1
        return
    w.del_block(u.pos)
    u.pos = rng.choice(cands)
    w.add_block(u.pos)
    if u.pos == u.target:
        lo, hi = u.dwells[u.k]
        u.dwell = rng.randint(lo, hi)


def step_units(w, rng, trav):
    for u in w.units:
        unit_step(w, u, rng, trav)


# ---------------------------------------------------------------- the traveler that replans on exact positions

def static_h(w, goal):
    """steps to the nearest goal tile over fixed obstacles only, ZOC ignored"""
    h = [10 ** 6] * w.n
    dq = deque()
    for i in range(w.n):
        if goal[i] and w.passable[i] and not w.occ[i]:
            h[i] = 0
            dq.append(i)
    while dq:
        i = dq.popleft()
        d = h[i] + 1
        for j in w.nb[i]:
            if h[j] > d and not w.occ[j]:
                h[j] = d
                dq.append(j)
    return h


def plan(w, start, goal, h, probe):
    """next tile on the shortest currently legal path to a goal tile;
    if none exists, the next tile toward the reachable tile closest to the goal"""
    dist = [-1] * w.n
    first = [0] * w.n
    occ, zoc, nb = w.occ, w.zoc, w.nb
    dist[start] = 0
    dq = deque()
    zi = (not probe) and zoc[start] > 0
    for j in nb[start]:
        if occ[j] or (zi and zoc[j] > 0):
            continue
        dist[j] = 1
        first[j] = j
        dq.append(j)
    best, bestkey = start, (h[start], 0)
    while dq:
        i = dq.popleft()
        if goal[i]:
            return first[i]
        key = (h[i], dist[i])
        if key < bestkey:
            bestkey, best = key, i
        zi = (not probe) and zoc[i] > 0
        d = dist[i] + 1
        f = first[i]
        for j in nb[i]:
            if dist[j] >= 0 or occ[j] or (zi and zoc[j] > 0):
                continue
            dist[j] = d
            first[j] = f
            dq.append(j)
    return first[best] if best != start else start


def path_exists(w, start, goal, probe):
    seen = [False] * w.n
    seen[start] = True
    dq = deque([start])
    occ, zoc, nb = w.occ, w.zoc, w.nb
    while dq:
        i = dq.popleft()
        if goal[i]:
            return True
        zi = (not probe) and zoc[i] > 0
        for j in nb[i]:
            if seen[j] or occ[j] or (zi and zoc[j] > 0):
                continue
            seen[j] = True
            dq.append(j)
    return False


def run(w, rng, start, goal, h, cap, probe):
    pos = start
    for t in range(1, cap + 1):
        pos = plan(w, pos, goal, h, probe)
        if goal[pos]:
            return t
        step_units(w, rng, pos)
    return None


# ---------------------------------------------------------------- scenarios

LAYOUTS = {
    # bases along a row every dx tiles, rows every dy tiles, every other row shifted
    'dense': (6, 3, 3),     # 18 tiles per base, nearest base 3 moves away
    'std': (5, 4, 2),       # 20 tiles per base, nearest base 4 moves away
}


def maze_world(rng, R, f, g, s, mode, k, jitter=False, layout='dense'):
    """R rows of bases. Per base: f formers, s standing units, g roaming units.
    mode 'cross': get to the far side. mode 'approach': get next to a base of row k (0 = frontier)."""
    bx, by, shift = LAYOUTS[layout]
    W, M = bx * (4 if bx == 6 else 5), 5
    H = M + by * R + M
    w = World(W, H, True, [True] * (W * H))
    rows = []
    for r in range(R):
        y = M + 1 + by * r
        for kx in range(W // bx):
            x = (shift * (r % 2) + bx * kx) % W
            b = y * W + x
            if jitter:
                for _ in range(10):
                    c = ((y + rng.randint(-1, 1)) * W + (x + rng.randint(-1, 1)) % W)
                    if all(w.cheb(c, o) >= 2 for o in w.bases):
                        b = c
                        break
            w.add_fixed(b, True)
            rows.append(r)
    goal = [False] * w.n
    if mode == 'cross':
        for x in range(W):
            goal[(H - 1) * W + x] = True
        empty = H - 1
    else:
        for b, r in zip(w.bases, rows):
            if r == k:
                for j in w.nb[b]:
                    if not w.occ[j]:
                        goal[j] = True
        empty = M + by * k
    h = static_h(w, goal)
    homes = []
    for b in w.bases:
        home = []
        for dy in range(-2, 3):
            for dx in range(-2, 3):
                if abs(dx) == 2 and abs(dy) == 2:
                    continue
                i = w.at(b, dx, dy)
                if i >= 0 and not w.occ[i]:
                    home.append(i)
        homes.append(home)
    interior = sorted(set(i for home in homes for i in home))
    for home in homes:
        for _ in range(int(s) + (1 if rng.random() < s - int(s) else 0)):
            free = [i for i in home if not w.occ[i]]
            if free:
                w.add_fixed(rng.choice(free), False)
    for home in homes:
        for _ in range(int(f) + (1 if rng.random() < f - int(f) else 0)):
            add_unit(w, rng, [home], [(4, 10)])
    gn = g * len(w.bases)
    for _ in range(int(gn) + (1 if rng.random() < gn - int(gn) else 0)):
        add_unit(w, rng, [interior], [(0, 2)])
    for _ in range(30):
        step_units(w, rng, -1)
    start = rng.choice([x for x in range(W) if not w.occ[x]])
    if s == 0 and not jitter:
        w.geo_key = ('maze', layout, R)
    band = range(M * W, (M + by * R) * W)
    zoc_share = sum(1 for i in band if w.zoc[i] > 0 or w.occ[i]) / len(band)
    return dict(w=w, goal=goal, h=h, start=start, empty=empty, zoc=zoc_share)


def passage_world(rng, wd, Lc, m, home_kind, use_zoc):
    """two open areas joined by a passage wd tiles wide and Lc long; m wandering unfriendly units
    that live in the passage ('in') or in and around it ('near')"""
    AW, AD = 11, 6
    W, H = AW, AD + Lc + AD
    x0 = (AW - wd) // 2
    passable = []
    for y in range(H):
        for x in range(W):
            passable.append(y < AD or y >= AD + Lc or x0 <= x < x0 + wd)
    w = World(W, H, False, passable, use_zoc)
    goal = [False] * w.n
    for x in range(W):
        goal[(H - 1) * W + x] = True
    h = static_h(w, goal)
    home = [y * W + x for y in range(AD, AD + Lc) for x in range(x0, x0 + wd)]
    if home_kind == 'near':
        for y in list(range(AD - 3, AD)) + list(range(AD + Lc, AD + Lc + 3)):
            for x in range(max(0, x0 - 2), min(W, x0 + wd + 2)):
                home.append(y * W + x)
    for _ in range(m):
        add_unit(w, rng, [home], [(4, 10)])
    for _ in range(30):
        step_units(w, rng, -1)
    start = rng.randrange(W)
    w.geo_key = ('passage', wd, Lc, use_zoc)
    return dict(w=w, goal=goal, h=h, start=start, empty=h[start], zoc=0.0)


def fork_world(rng, wd, m, home_kind):
    """two open areas joined by two passages: a short one wd wide where m unfriendly units live,
    and a free one 3 wide that costs 7 more moves. The trip starts above the short one and ends below it."""
    AW, AD, Lc = 19, 6, 6
    W, H = AW, AD + Lc + AD
    x0 = 3
    passable = []
    for y in range(H):
        for x in range(W):
            passable.append(y < AD or y >= AD + Lc or x0 <= x < x0 + wd or 13 <= x < 16)
    w = World(W, H, False, passable, True)
    goal = [False] * w.n
    for x in range(x0 - 1, x0 + wd + 1):
        goal[(H - 1) * W + x] = True
    h = static_h(w, goal)
    home = [y * W + x for y in range(AD, AD + Lc) for x in range(x0, x0 + wd)]
    if home_kind == 'near':
        for y in list(range(AD - 3, AD)) + list(range(AD + Lc, AD + Lc + 3)):
            for x in range(max(0, x0 - 2), x0 + wd + 2):
                home.append(y * W + x)
    for _ in range(m):
        add_unit(w, rng, [home], [(4, 10)])
    for _ in range(30):
        step_units(w, rng, -1)
    start = x0
    w.geo_key = ('fork', wd)
    return dict(w=w, goal=goal, h=h, start=start, empty=h[start], zoc=0.0)


def field_world(rng, land, mob, stand, use_zoc):
    """a field 20 rows deep with no bases. `land` is the share of the field the traveler can enter, the rest
    is scattered blobs it cannot. mob and stand are roaming and standing unfriendly units per 100 tiles."""
    W, M, D = 24, 3, 20
    H = M + D + M
    for _ in range(50):
        blocked = set()
        target = int((1.0 - land) * W * D)
        while len(blocked) < target:
            cur = (rng.randrange(W), rng.randrange(M, M + D))
            for _ in range(rng.randint(3, 9)):
                blocked.add(cur)
                dx, dy = rng.choice(N8)
                ny = cur[1] + dy
                if M <= ny < M + D:
                    cur = ((cur[0] + dx) % W, ny)
        w = World(W, H, True, [(x, y) not in blocked for y in range(H) for x in range(W)], use_zoc)
        goal = [False] * w.n
        for x in range(W):
            goal[(H - 1) * W + x] = True
        h = static_h(w, goal)
        start = rng.randrange(W)
        if h[start] < 10 ** 6:
            break
    area = [i for i in range(M * W, (M + D) * W) if w.passable[i]]
    n = stand * W * D / 100.0
    for _ in range(int(n) + (1 if rng.random() < n - int(n) else 0)):
        free = [i for i in area if not w.occ[i]]
        w.add_fixed(rng.choice(free), False)
    h = static_h(w, goal)
    n = mob * W * D / 100.0
    for _ in range(int(n) + (1 if rng.random() < n - int(n) else 0)):
        free = [i for i in area if not w.occ[i]]
        c = rng.choice(free)
        pool = [i for i in area if w.cheb(i, c) <= 5 and not w.fix_occ[i]]
        add_unit(w, rng, [pool], [(0, 2)])
    for _ in range(30):
        step_units(w, rng, -1)
    zoc_share = sum(1 for i in area if w.zoc[i] > 0 or w.occ[i]) / len(area)
    return dict(w=w, goal=goal, h=h, start=start, empty=H - 1, zoc=zoc_share)


def build(kind, rng, params):
    if kind == 'field':
        return field_world(rng, **params)
    if kind == 'maze':
        return maze_world(rng, **params)
    if kind == 'fork':
        return fork_world(rng, **params)
    return passage_world(rng, **params)


# ---------------------------------------------------------------- formulas

def to_goal(w, goal_list, add, zf, zpen, blocked, imp=None):
    """cost from every tile to the nearest goal tile, and the next tile on that way.
    A move s -> t costs 1 + add[t], plus zpen when both tiles are flagged in zf (None forbids the move),
    plus min(imp[s], imp[t]) when imp is given."""
    n = w.n
    dist = [INF] * n
    nxt = [-1] * n
    pq = []
    for i in goal_list:
        if not blocked[i]:
            dist[i] = 0.0
            pq.append((0.0, i))
    nb = w.nb
    while pq:
        d, t = heappop(pq)
        if d > dist[t]:
            continue
        zt = zf[t]
        base = d + 1.0 + add[t]
        for s in nb[t]:
            if blocked[s]:
                continue
            c = base
            if zt and zf[s]:
                if zpen is None:
                    continue
                c += zpen
            if imp is not None:
                c += min(imp[s], imp[t])
            if c < dist[s]:
                dist[s] = c
                nxt[s] = t
                heappush(pq, (c, s))
    return dist, nxt


def path_of(nxt, start):
    path = [start]
    i = start
    while nxt[i] >= 0 and len(path) < 2000:
        i = nxt[i]
        path.append(i)
    return path


def model_A(w, P):
    return [0.0] * w.n, [z > 0 for z in w.zoc], float(P), w.occ, None


def model_B(w):
    """the game's blur: a neutral land unit adds 5/(2*range+1) in hex cost units (flat move = 3),
    over range 1 for a garrison and 2 turns of movement for any other unit; nothing is blocked"""
    imp = [0.0] * w.n
    for b in w.bases:
        for dy in range(-1, 2):
            for dx in range(-1, 2):
                i = w.at(b, dx, dy)
                if i >= 0 and w.passable[i]:
                    imp[i] += 5.0 / 3.0 / 3.0
    for p in w.standing + [u.pos for u in w.units]:
        for dy in range(-2, 3):
            for dx in range(-2, 3):
                i = w.at(p, dx, dy)
                if i >= 0 and w.passable[i]:
                    imp[i] += 5.0 / 5.0 / 3.0
    if not w.use_zoc:
        imp = [0.0] * w.n
    return [0.0] * w.n, [False] * w.n, 0.0, [b > 0 for b in w.fix_occ], imp


def unit_weights(w, K, cone):
    """each field unit is a weight of one shared among the tiles it can reach in K turns"""
    o = [0.0] * w.n
    fo, nb = w.fix_occ, w.nb
    for u in w.units:
        seen = {u.pos: 0}
        frontier = [u.pos]
        for d in range(1, K + 1):
            nf = []
            for i in frontier:
                for j in nb[i]:
                    if j not in seen and not fo[j]:
                        seen[j] = d
                        nf.append(j)
            frontier = nf
        if cone:
            tot = sum(K + 1 - d for d in seen.values())
            for i, d in seen.items():
                o[i] += (K + 1 - d) / tot
        else:
            for i in seen:
                o[i] += 1.0 / len(seen)
    return o


def local_dist(w, a, b, stamp, bu, bz):
    """shortest legal way a -> b inside the marked window over fixed obstacles,
    optionally with one more blocker at bu whose ZOC is bz"""
    fo, fz, nb, mark = w.fix_occ, w.fix_zoc, w.nb, w.mark
    seen = {a}
    frontier = [a]
    d = 0
    while frontier:
        d += 1
        nf = []
        for i in frontier:
            zi = fz[i] > 0 or i in bz
            for j in nb[i]:
                if j in seen or fo[j] or j == bu or mark[j] != stamp:
                    continue
                if zi and (fz[j] > 0 or j in bz):
                    continue
                if j == b:
                    return d
                seen.add(j)
                nf.append(j)
        frontier = nf
    return None


def detours_at(w, u):
    """extra moves one blocker standing at u forces on a unit passing by, for each pair of opposite
    tiles two steps away from u; INF where the blocker cuts the way inside the window"""
    w.stamp += 1
    stamp = w.stamp
    for dy in range(-WINDOW, WINDOW + 1):
        for dx in range(-WINDOW, WINDOW + 1):
            i = w.at(u, dx, dy)
            if i >= 0:
                w.mark[i] = stamp
    bz = frozenset(w.nb[u]) if w.use_zoc else frozenset()
    none = frozenset()
    out = []
    for p, q in PAIRS:
        a, b = w.at(u, p[0], p[1]), w.at(u, q[0], q[1])
        if a < 0 or b < 0 or not w.passable[a] or not w.passable[b] or w.fix_occ[a] or w.fix_occ[b]:
            continue
        d0 = local_dist(w, a, b, stamp, -1, none)
        if d0 is None:
            continue
        d1 = local_dist(w, a, b, stamp, u, bz)
        out.append(INF if d1 is None else d1 - d0)
    return out


def blocker_price(w, u, P):
    cache = DET_CACHE.setdefault(w.geo_key, {}) if w.geo_key else w.det
    dl = cache.get(u)
    if dl is None:
        dl = cache[u] = detours_at(w, u)
    return sum(min(P, x) for x in dl) / len(dl) if dl else 0.0


def cut_share(w, u):
    """share of the ways past u that one blocker standing at u cuts"""
    cache = DET_CACHE.setdefault(w.geo_key, {}) if w.geo_key else w.det
    dl = cache.get(u)
    if dl is None:
        dl = cache[u] = detours_at(w, u)
    return sum(1 for x in dl if x == INF) / len(dl) if dl else 0.0


def model_C(w, P, K, cone, hyp):
    n = w.n
    o = unit_weights(w, K, cone)
    add = [0.0] * n
    cov = [0.0] * n
    if w.use_zoc:
        for u in range(n):
            if o[u] > 0.0:
                c = o[u] * blocker_price(w, u, P) / 3.0
                add[u] += c
                cov[u] += o[u]
                for t in w.nb[u]:
                    add[t] += c
                    cov[t] += o[u]
    else:
        for u in range(n):
            if o[u] > 0.0:
                add[u] = o[u] * blocker_price(w, u, P)
                cov[u] = o[u]
    if hyp:
        add = [a / (1.0 - min(0.9, c)) for a, c in zip(add, cov)]
    return add, [z > 0 for z in w.fix_zoc], P_FIXED, w.fix_occ, None


def model_G(w):
    return [0.0] * w.n, [z > 0 for z in w.fix_zoc], P_FIXED, w.fix_occ, None


# D: constants from tools/logistics_fit.py on the facts table
D_WS, D_WM, D_XC = 0.796, 0.233, 0.591
D_G, D_A, D_Q, D_E, D_H = 0.274, 6.305, 2.529, 0.036, 2.227
D_SEA_A, D_SEA_E = 8.687, 0.054
D_EPS, D_SMAX = 0.05, 30.0


def slowdown(k, p, ns, nm, moving_only=False, simple=False):
    """turns per tile of advance against the same ground without units.
    k: tiles one blocker covers (9 with ZOC, 1 without); p: passable share;
    ns, nm: standing blockers and moving units per passable tile"""
    ws, wm, a, e = (D_WS, D_WM, D_A, D_E) if k > 1.0 else (1.0, 1.0, D_SEA_A, D_SEA_E)
    cs = 1.0 - math.exp(-k * ns)
    cm = 1.0 - math.exp(-k * nm)
    X = (1.0 - p) + p * (1.0 - (1.0 - ws * cs) * (1.0 - wm * cm))
    if simple:
        if k > 1.0:
            X = (1.0 - p) + p * (1.0 - (1.0 - 0.8 * cs) * (1.0 - 0.25 * cm))
        D = max(D_EPS, 1.0 - X / 0.59)
        return min(D_SMAX, 1.0 + 2.0 * cm * cm / D + (0.0 if moving_only else 0.04 * cs / (D * D)))
    D = max(D_EPS, 1.0 - X / D_XC)
    if moving_only:
        return min(D_SMAX, 1.0 + a * cm ** D_Q / D ** D_G)
    return min(D_SMAX, 1.0 + a * cm ** D_Q / D ** D_G + e * cs / D ** D_H)


def model_D(w, r, K=3, hybrid_P=None, simple=False, density=True, erode=0):
    n = w.n
    cache = w.det.setdefault(('D', r), {})
    if not cache:
        side = (2 * r + 1) ** 2
        win, pas, stand = [], [], []
        for t in range(n):
            wl = []
            if w.passable[t]:
                for dy in range(-r, r + 1):
                    for dx in range(-r, r + 1):
                        i = w.at(t, dx, dy)
                        if i >= 0 and w.passable[i]:
                            wl.append(i)
            win.append(wl)
            pas.append(len(wl))
            stand.append(sum(1 for i in wl if w.fix_occ[i]))
        cache.update(win=win, pas=pas, stand=stand, side=side)
    win, pas, stand, side = cache['win'], cache['pas'], cache['stand'], cache['side']
    o = unit_weights(w, K, 1)
    mob = [0.0] * n
    for u in range(n):
        if o[u] > 0.0:
            for t in win[u]:
                mob[t] += o[u]
    k = 9.0 if w.use_zoc else 1.0
    add = [0.0] * n
    for t in range(n):
        if pas[t] and density:
            add[t] = slowdown(k, pas[t] / side, stand[t] / pas[t], mob[t] / pas[t], hybrid_P is not None, simple) - 1.0
    if erode:
        # the edge of a crowd costs little: a tile takes the lowest density among the open tiles within erode steps
        ew = w.det.setdefault(('E', erode), {})
        if not ew:
            for t in range(n):
                if w.passable[t]:
                    ew[t] = [i for dy in range(-erode, erode + 1) for dx in range(-erode, erode + 1)
                             for i in [w.at(t, dx, dy)] if i >= 0 and w.passable[i] and not w.fix_occ[i]]
        add = [min((add[i] for i in ew[t]), default=0.0) if add[t] > 0.0 else 0.0 for t in range(n)]
    if hybrid_P is None:
        return add, [False] * n, 0.0, w.fix_occ, None
    for u in range(n):
        if o[u] > 0.0:
            c = o[u] * cut_share(w, u) * hybrid_P
            if c > 0.0:
                if w.use_zoc:
                    c /= 3.0
                    for t in w.nb[u]:
                        add[t] += c
                add[u] += c
    return add, [z > 0 for z in w.fix_zoc], P_FIXED, w.fix_occ, None


def predict(w, goal_list, start, model):
    dist, nxt = to_goal(w, goal_list, *model)
    return dist[start], nxt


# ---------------------------------------------------------------- the traveler steered by a formula

def run_guided(w, rng, start, goal, goal_list, cap, make_model, tolerance=1.0):
    """each turn the traveler takes the legal move that is cheapest by the formula;
    it waits when every legal move loses more than `tolerance` turns against the formula's best"""
    pos = start
    for t in range(1, cap + 1):
        add, zf, zpen, blocked, imp = make_model(w)
        dist, _ = to_goal(w, goal_list, add, zf, zpen, blocked, imp)
        best, bestc = -1, tolerance + dist[pos]
        zi = w.zoc[pos] > 0
        for j in w.nb[pos]:
            if w.occ[j] or (zi and w.zoc[j] > 0):
                continue
            c = 1.0 + add[j] + dist[j]
            if zf[pos] and zf[j]:
                c += zpen
            if imp is not None:
                c += min(imp[pos], imp[j])
            if c < bestc:
                bestc, best = c, j
        if best >= 0:
            pos = best
        if goal[pos]:
            return t
        step_units(w, rng, pos)
    return None


# ---------------------------------------------------------------- tasks

def c_variants():
    return [('C K=3 cone=1 P=20 hyp=1', 20, 3, 1, 1)]


def task_survey(task):
    kind, name, params, trials, seed, cap = task
    rng = random.Random(seed)
    times, empties, zocs, opens = [], [], [], []
    for _ in range(trials):
        sc = build(kind, rng, params)
        w = sc['w']
        probe = params.get('probe', False)
        opens.append(path_exists(w, sc['start'], sc['goal'], False))
        t = run(w, rng, sc['start'], sc['goal'], sc['h'], cap, False)
        times.append(cap if t is None else t)
        empties.append(sc['empty'])
        zocs.append(sc['zoc'])
    n = trials
    return dict(name=name, kind=kind, params=params, empty=sum(empties) / n, zoc=sum(zocs) / n,
                open=sum(opens) / n, done=sum(1 for t in times if t < cap) / n, mean=sum(times) / n)


def task_accuracy(task):
    kind, name, params, trials, seed, cap = task
    rng = random.Random(seed)
    sums = {}
    acts, done = [], 0
    for _ in range(trials):
        sc = build(kind, rng, params)
        w, start, goal = sc['w'], sc['start'], sc['goal']
        gl = [i for i in range(w.n) if goal[i]]
        preds = {'E': float(sc['empty'])}
        for P in P_LIST:
            preds[f'A P={P}'] = predict(w, gl, start, model_A(w, P))[0]
        preds['B'] = predict(w, gl, start, model_B(w))[0]
        preds['G'] = predict(w, gl, start, model_G(w))[0]
        for r in [1, 2, 3]:
            preds[f'D r={r}'] = predict(w, gl, start, model_D(w, r))[0]
        for r in [1, 2]:
            for P in [20, 40]:
                preds[f'H r={r} P={P}'] = predict(w, gl, start, model_D(w, r, 3, P))[0]
                preds[f'S r={r} P={P}'] = predict(w, gl, start, model_D(w, r, 3, P, True))[0]
        for r in [1, 2]:
            for e in [1, 2]:
                preds[f'S r={r} e={e}'] = predict(w, gl, start, model_D(w, r, 3, 20, True, True, e))[0]
        for P in [20, 40]:
            preds[f'X P={P}'] = predict(w, gl, start, model_D(w, 1, 3, P, True, False))[0]
        for label, P, K, cone, hyp in c_variants():
            preds[label] = predict(w, gl, start, model_C(w, P, K, cone, hyp))[0]
        for key, v in preds.items():
            sums[key] = sums.get(key, 0.0) + min(v, cap)
        t = run(w, rng, start, goal, sc['h'], cap, False)
        done += t is not None
        acts.append(cap if t is None else t)
    return dict(name=name, kind=kind, params=params, done=done / trials, act=sum(acts) / trials,
                pred={k: v / trials for k, v in sums.items()})


MODELS = {
    'B': model_B,
    'C K3': lambda w: model_C(w, 20, 3, 1, 1),
    'S r1': lambda w: model_D(w, 1, 3, 20, True),
    'S r2': lambda w: model_D(w, 2, 3, 20, True),
    'S r2 e1': lambda w: model_D(w, 2, 3, 20, True, True, 1),
    'S r2 e2': lambda w: model_D(w, 2, 3, 20, True, True, 2),
    'S r1 e2': lambda w: model_D(w, 1, 3, 20, True, True, 2),
}
STEERING = [('B', 1.0), ('S r1', 1.0), ('S r2', 1.0), ('S r2 e1', 1.0), ('S r2 e2', 1.0), ('S r1 e2', 1.0)]
SWINGS = [1.5, 2.0, 5.0]


def task_stability(task):
    kind, name, params, trials, seed, cap = task
    out = dict(name=name, kind=kind, params=params, change={}, swing={}, time={}, done={})
    # turn-to-turn change of the prediction for a fixed trip
    rng = random.Random(seed)
    acc = {k: [0.0, 0.0, 0] for k in MODELS}
    # swing: turn pairs where the prediction changes by more than each factor of SWINGS, and the largest factor
    swing = {k: [0] * len(SWINGS) + [1.0] for k in MODELS}
    for _ in range(trials):
        sc = build(kind, rng, params)
        w, start, goal = sc['w'], sc['start'], sc['goal']
        gl = [i for i in range(w.n) if goal[i]]
        prev = {}
        for turn in range(40):
            for key, mk in MODELS.items():
                d = min(predict(w, gl, start, mk(w))[0], cap)
                a = acc[key]
                a[0] += d
                if key in prev:
                    a[1] += abs(d - prev[key])
                    a[2] += 1
                    f = max(d, prev[key]) / max(1.0, min(d, prev[key]))
                    sw = swing[key]
                    for i, lim in enumerate(SWINGS):
                        sw[i] += f > lim
                    sw[-1] = max(sw[-1], f)
                prev[key] = d
            step_units(w, rng, -1)
    for key, a in acc.items():
        out['change'][key] = a[1] / a[2] / (a[0] / (trials * 40))
        out['swing'][key] = [x / a[2] for x in swing[key][:-1]] + [swing[key][-1]]
    # time of a traveler steered by the formula, against the one replanning on exact positions
    for key, tol in [('exact', 0.0)] + STEERING:
        rng = random.Random(seed + 1000)
        times = []
        for _ in range(trials):
            sc = build(kind, rng, params)
            w, start, goal = sc['w'], sc['start'], sc['goal']
            if key == 'exact':
                t = run(w, rng, start, goal, sc['h'], cap, False)
            else:
                gl = [i for i in range(w.n) if goal[i]]
                t = run_guided(w, rng, start, goal, gl, cap, MODELS[key], tol)
            times.append(cap if t is None else t)
        label = key if key == 'exact' else f'{key} tol={tol:g}'
        out['time'][label] = sum(times) / trials
        out['done'][label] = sum(1 for t in times if t < cap) / trials
    return out


def fork_cells():
    return [('fork', f'fork home={home} m={m} w={wd}', dict(wd=wd, m=m, home_kind=home))
            for home in ['in', 'near'] for m in [1, 2] for wd in [1, 2]]


def maze_cells(densities, ks, mode='approach'):
    cells = []
    for f, s in densities:
        g = 0.2 if f > 0 else 0
        for k in ks:
            if mode == 'approach':
                cells.append(('maze', f'approach k={k} f={f} s={s}', dict(R=6, f=f, g=g, s=s, mode='approach', k=k)))
            else:
                cells.append(('maze', f'cross R={k} f={f} s={s}', dict(R=k, f=f, g=g, s=s, mode='cross', k=0)))
    return cells


def passage_cells(widths, homes=('in', 'near'), ms=(1, 2), zocs=(True, False)):
    cells = []
    for use_zoc in zocs:
        for home in homes:
            for m in ms:
                for wd in widths:
                    cells.append(('passage', f'passage zoc={int(use_zoc)} home={home} m={m} w={wd}',
                                  dict(wd=wd, Lc=6, m=m, home_kind=home, use_zoc=use_zoc)))
    return cells


def main():
    mode, out_path = sys.argv[1], sys.argv[2]
    opts = dict(a.split('=') for a in sys.argv[3:])
    trials = int(opts.get('trials', 100))
    t0 = time.time()
    if mode == 'survey':
        dens = [(f, s) for s in [0, 1, 2] for f in [0, 0.5, 1, 1.5, 2, 3]]
        cells = maze_cells(dens, [1, 2, 3, 4, 6], 'cross') + maze_cells(dens, [0, 1, 2, 3, 4]) \
            + passage_cells(range(1, 8))
        tasks = [(k, nm, p, trials, i + 1, 300 if k == 'maze' else 150) for i, (k, nm, p) in enumerate(cells)]
        fn = task_survey
    elif mode == 'facts':
        cells = []
        for layout in ['dense', 'std']:
            for f in [0, 0.5, 1, 1.5, 2]:
                for st in [0, 0.5, 1, 1.5, 2]:
                    base = dict(f=f, g=f / 2, s=st, layout=layout)
                    for R in [2, 4, 6]:
                        cells.append(('maze', f'{layout} cross R={R} f={f} s={st}', dict(base, R=R, mode='cross', k=0)))
                    for k in [0, 1, 2, 3, 4]:
                        cells.append(('maze', f'{layout} approach k={k} f={f} s={st}', dict(base, R=6, mode='approach', k=k)))
        for use_zoc in [True, False]:
            for land in [1.0, 0.8, 0.65, 0.5]:
                for mob in [0, 2, 5, 10]:
                    for st in [0, 2, 5, 10]:
                        cells.append(('field', f'field zoc={int(use_zoc)} land={land} mob={mob} stand={st}',
                                      dict(land=land, mob=mob, stand=st, use_zoc=use_zoc)))
        tasks = [(k, nm, p, trials, i + 1, 300) for i, (k, nm, p) in enumerate(cells)]
        fn = task_survey
    elif mode == 'accuracy':
        dens = [(f, s) for s in [0, 1] for f in [0.5, 1, 1.5, 2, 3]] + [(1, 2)]
        cells = maze_cells(dens, [0, 1, 2, 3, 4]) + passage_cells(range(1, 6)) + fork_cells()
        tasks = [(k, nm, p, trials, i + 1, 300 if k == 'maze' else 150) for i, (k, nm, p) in enumerate(cells)]
        fn = task_accuracy
    else:
        cells = maze_cells([(1, 0), (2, 0), (1, 1)], [1, 2, 3]) \
            + passage_cells([1, 2, 3], homes=('near',), ms=(1, 2)) + fork_cells()
        tasks = [(k, nm, p, trials, i + 1, 300 if k == 'maze' else 150) for i, (k, nm, p) in enumerate(cells)]
        fn = task_stability
    out = []
    with Pool(20) as pool:
        for res in pool.imap(fn, tasks):
            out.append(res)
            print(res['name'], flush=True)
    with open(out_path, 'w') as fh:
        json.dump(out, fh, indent=1)
    print(f'{len(out)} cells, {time.time() - t0:.0f} s')


if __name__ == '__main__':
    main()
