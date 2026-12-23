"""
Fit a slowdown formula to the facts table of tools/logistics_sim.py:
  python tools/logistics_sim.py facts facts.json trials=200
  python tools/logistics_fit.py facts.json [all]

slowdown S = turns per tile of advance, against the same trip without units.
Per passable tile: n_s standing blockers (bases included), n_m moving units; p = passable share.
  c_s = 1 - exp(-k n_s), c_m = 1 - exp(-k n_m)        share of tiles they cover; k = 9 on land (ZOC), 1 at sea
  X   = (1 - p) + p (1 - (1 - w_s c_s)(1 - w_m c_m))   closed share of the area
  D   = max(eps, 1 - X / Xc)                           what is left before the area closes
  S   = 1 + a c_m^q / D^g + e c_s / D^h
"""
import sys
import json
import math
import random

S_CAP = 15.0


def features(c):
    p = c['params']
    if c['kind'] == 'field':
        land = p['land']
        return dict(k=9.0 if p['use_zoc'] else 1.0, p=land, ns=p['stand'] / 100.0 / land, nm=p['mob'] / 100.0 / land)
    tpb = 18.0 if p['layout'] == 'dense' else 20.0
    return dict(k=9.0, p=1.0, ns=(1.0 + p['s']) / tpb, nm=1.5 * p['f'] / tpb)


def slowdown(ft, th, sea_th=None):
    ws, wm, xc, g, a, q, e, h, eps = th
    if ft['k'] == 1.0:
        ws = wm = 1.0
        if sea_th is not None:
            a, e = sea_th
    cs = 1.0 - math.exp(-ft['k'] * ft['ns'])
    cm = 1.0 - math.exp(-ft['k'] * ft['nm'])
    X = (1.0 - ft['p']) + ft['p'] * (1.0 - (1.0 - ws * cs) * (1.0 - wm * cm))
    D = max(eps, 1.0 - X / xc)
    return 1.0 + a * cm ** q / D ** g + e * cs / D ** h


def load(path):
    d = json.load(open(path))
    rows = []
    # open field: slowdown inside the 20 rows of the field, against the same field without units
    base = {}
    for c in d:
        if c['kind'] == 'field' and c['params']['mob'] == 0 and c['params']['stand'] == 0:
            base[(c['params']['land'], c['params']['use_zoc'])] = c['mean']
    for c in d:
        if c['kind'] != 'field':
            continue
        t0 = base[(c['params']['land'], c['params']['use_zoc'])]
        rows.append(dict(name=c['name'], ft=features(c), S=(c['mean'] - 5.0) / (t0 - 5.0), cens=c['done'] < 0.95,
                         group='field land' if c['params']['use_zoc'] else 'field sea'))
    # base territory: slowdown of the interior rows, from the difference between deep and shallow crossings
    cross = {}
    for c in d:
        if c['kind'] == 'maze' and c['params']['mode'] == 'cross':
            p = c['params']
            cross[(p['layout'], p['f'], p['s'], p['R'])] = c
    for (layout, f, s, R), c2 in cross.items():
        if R != 2:
            continue
        c6, c4 = cross[(layout, f, s, 6)], cross[(layout, f, s, 4)]
        hi = c6 if c6['done'] >= 0.95 else c4
        S = (hi['mean'] - c2['mean']) / (hi['empty'] - c2['empty'])
        rows.append(dict(name=f'{layout} f={f} s={s}', ft=features(c2), S=max(S, 1.0),
                         cens=hi['done'] < 0.95 or c2['done'] < 0.95, group='bases ' + layout))
    return rows


def loss(th, rows, sea_th=None):
    if min(th) <= 0 or th[2] > 1.0 or th[8] > 0.9 or th[0] > 1.0 or th[1] > 1.0:
        return 1e9
    tot = 0.0
    for r in rows:
        pred = min(S_CAP, slowdown(r['ft'], th, sea_th))
        obs = min(S_CAP, r['S'])
        dlt = math.log(pred) - math.log(obs)
        if r['cens']:
            dlt = min(0.0, dlt)
        tot += dlt * dlt
    return tot / len(rows)


def nelder_mead(f, x0, step=0.2, iters=4000):
    n = len(x0)
    sim = [list(x0)] + [[x0[j] * (1 + step) if j == i else x0[j] for j in range(n)] for i in range(n)]
    val = [f(x) for x in sim]
    for _ in range(iters):
        order = sorted(range(n + 1), key=lambda i: val[i])
        sim = [sim[i] for i in order]
        val = [val[i] for i in order]
        cen = [sum(sim[i][j] for i in range(n)) / n for j in range(n)]
        refl = [cen[j] + (cen[j] - sim[n][j]) for j in range(n)]
        fr = f(refl)
        if fr < val[0]:
            exp = [cen[j] + 2 * (cen[j] - sim[n][j]) for j in range(n)]
            fe = f(exp)
            sim[n], val[n] = (exp, fe) if fe < fr else (refl, fr)
        elif fr < val[n - 1]:
            sim[n], val[n] = refl, fr
        else:
            con = [cen[j] + 0.5 * (sim[n][j] - cen[j]) for j in range(n)]
            fc = f(con)
            if fc < val[n]:
                sim[n], val[n] = con, fc
            else:
                for i in range(1, n + 1):
                    sim[i] = [sim[0][j] + 0.5 * (sim[i][j] - sim[0][j]) for j in range(n)]
                    val[i] = f(sim[i])
    i = min(range(n + 1), key=lambda i: val[i])
    return sim[i], val[i]


def main():
    rows = load(sys.argv[1])
    rng = random.Random(1)
    best = None
    for trial in range(40):
        x0 = [rng.uniform(0.3, 1.0), rng.uniform(0.2, 0.9), rng.uniform(0.45, 0.9), rng.uniform(0.5, 2.0),
              rng.uniform(0.05, 2.0), rng.uniform(1.0, 3.0), rng.uniform(0.005, 0.3), rng.uniform(1.0, 4.0),
              rng.uniform(0.03, 0.3)]
        x, v = nelder_mead(lambda th: loss(th, rows), x0)
        if best is None or v < best[1]:
            best = (x, v)
    th, v = best
    print('ws wm Xc g a q e h eps =', ' '.join(f'{x:.3f}' for x in th), ' loss', f'{v:.4f}')
    # separate a, e for sea
    sea_rows = [r for r in rows if r['ft']['k'] == 1.0]
    sb = None
    for trial in range(20):
        x0 = [rng.uniform(0.05, 3.0), rng.uniform(0.01, 3.0)]
        x, v2 = nelder_mead(lambda s: loss(th, sea_rows, s) if min(s) > 0 else 1e9, x0, iters=600)
        if sb is None or v2 < sb[1]:
            sb = (x, v2)
    print('sea a e =', ' '.join(f'{x:.3f}' for x in sb[0]), ' loss', f'{sb[1]:.4f}', ' (shared a e loss', f'{loss(th, sea_rows):.4f})')
    for group in ['field land', 'field sea', 'bases dense', 'bases std']:
        rs = [r for r in rows if r['group'] == group]
        unc = [r for r in rs if not r['cens']]
        sea = sb[0] if group == 'field sea' else None
        err = [abs(math.log(min(S_CAP, slowdown(r['ft'], th, sea)) / r['S'])) for r in unc]
        low = sum(1 for r in rs if r['cens'] and slowdown(r['ft'], th, sea) < min(S_CAP, r['S']) * 0.7)
        print(f"{group:12s} cells {len(rs):3d}  uncensored {len(unc):3d} typical factor x{math.exp(sum(err)/len(err)):.2f} "
              f"worst x{math.exp(max(err)):.2f}   sealed cells {len(rs)-len(unc)}, predicted too passable in {low}")
    if len(sys.argv) > 2:
        for r in rows:
            sea = sb[0] if r['group'] == 'field sea' else None
            print(f"{r['group']:12s} {r['name']:44s} obs {'>=' if r['cens'] else '  '}{r['S']:6.2f}  pred {min(99, slowdown(r['ft'], th, sea)):6.2f}")


if __name__ == '__main__':
    main()
