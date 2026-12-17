#!/usr/bin/env python3
"""squad_prices.py -- World 2026-27's squad players (places 17-23) priced as a squad player would be
(the owner, 2026-11-30): they came from the import at a third of their positions' prices.

Each one of a club's places 17-23 is priced at 70-85% (random, the same on every run: his and his
club's uuid decide it) of the average price of the club's own players of his position in places 1-16
(a midfielder of its midfielders, a right back of its right backs, a goalkeeper of its goalkeepers).
A player already priced higher keeps his price and skills. An outfield player's price is his skill
total (the world's), so his skills are scaled up to the new price in his own shape: the same key
skills, each skill in proportion to his old one (the owner: a midfielder stays a DM, CM or AM), the
remainder to the largest fractions, keys first, none past 7 (nations.py order_skills only for one
with no skills at all); a goalkeeper has no skills, only his price changes.

He is paid by his new price (the owner, 2026-12-14: "wage_price" dropped from the team files after a
5-season finance test -- every club stays in profit when it does well): an own squad player 17.. is
paid 66% of a full wage while he is his club's (squad_extras.c, career_status.c); a JSON without
"wage_price" pays by the price. A position none of the 1-16 plays, or whose average is 0: the
player is left. Places 24-30 are left.

    python3 -I scripts/worldgen/squad_prices.py            # report
    python3 -I scripts/worldgen/squad_prices.py --apply    # write teams/*.json and the fingerprint

Run after rebalance.py (which rewrites teams/ from teams_before_rebalance/): a rerun gives the same
prices. The squad players are the JSON's alone (the Amiga's files hold 16), and a team's checksum is
its 16's, so neither the TEAM.nnn nor the server's team list change; the package must be rebuilt.
"""
import glob
import json
import os
import statistics
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(REPO, 'scripts'))
import club_names                           # noqa: E402  (the fingerprint, the JSON writer)
import nations                              # noqa: E402

WORLD = os.path.join(REPO, 'bin', 'data_json', 'worlds', '2627')
F = ('passing', 'velocity', 'heading', 'tackling', 'control', 'speed', 'finishing')
POS = 'G RB LB D RW LW M A'.split()
NAT = {'EUROPE', 'AFRICA', 'ASIA', 'SOUTH_AMERICA', 'NORTH_AMERICA', 'OCEANIA'}
PLACES = 7                                  # (places 17-23: the first seven squad players)
LOW, HIGH = 0.70, 0.85


def total(p):
    return sum(p[f] & 7 for f in F)


def scale(p, new):
    """His skills grown to the total `new` in his own shape: (7 values, key indices)."""
    s = [p[f] & 7 for f in F]
    keys = [i for i, f in enumerate(F) if p[f] & 8]
    old = sum(s)
    if old == 0:
        return nations.order_skills(new, POS[p['position']], None, None, p['player_name'])
    exact = [x * new / old for x in s]
    v = [min(7, int(e)) for e in exact]
    for _ in range(new - sum(v)):
        i = max((i for i in range(7) if v[i] < 7), key=lambda i: (exact[i] - v[i], i in keys, s[i], -i))
        v[i] += 1
    return v, keys


def share(team, p):
    h = zlib.crc32(('%s/%s' % (team.get('uuid', ''), p.get('uuid') or p['player_name'])).encode())
    return LOW + (HIGH - LOW) * (h % 10001) / 10000


def main():
    # Retired 2026-12-13 (the owner): places 17-23 are priced from Transfermarkt by club_prices.py, as
    # the 16 are; this rule (70-85% of the 16's average, raising only) would undo that.
    sys.exit('squad_prices.py is retired: scripts/worldgen/club_prices.py prices places 17-23 (2026-12-13)')
    apply = '--apply' in sys.argv
    raised = kept = left = 0
    before, after = [], []
    for path in sorted(glob.glob(os.path.join(WORLD, 'teams', '*.json'))):
        fname = os.path.basename(path)[:-5]
        if fname in NAT:
            continue
        raw = open(path, 'rb').read().decode('latin-1')
        d = json.loads(raw)
        if d.get('type') != 'team':
            continue
        n = 0
        for t in d['teams']:
            avg = {}
            for pos in range(8):
                same = [q['price'] for q in t['players'][:16] if q['position'] == pos]
                avg[pos] = statistics.mean(same) if same else 0
            for p in (t.get('extra_players') or [])[:PLACES]:
                a = avg[p['position']]
                if a <= 0:
                    left += 1
                    continue
                new = min(49, int(round(a * share(t, p))))
                if new <= p['price']:
                    kept += 1
                    continue
                before.append(p['price'] / a)
                if p['position'] == 0:
                    p['price'] = new
                else:
                    v, keys = scale(p, new)
                    for i, f in enumerate(F):
                        p[f] = v[i] | (8 if i in keys else 0)
                    assert total(p) == new, (p['player_name'], new, v)
                    p['price'] = new
                after.append(new / a)
                raised += 1
                n += 1
        if n and apply:
            club_names._save_json(path, d, raw)
    print('places 17-%d: %d raised, %d kept (already priced higher), %d left (no 1-16 price of the position)'
          % (16 + PLACES, raised, kept, left))
    if before:
        print('the raised: of their position\'s 1-16 average, median %.0f%% before, %.0f%% after'
              % (100 * statistics.median(before), 100 * statistics.median(after)))
    if apply:
        club_names.fingerprint()


if __name__ == '__main__':
    main()
