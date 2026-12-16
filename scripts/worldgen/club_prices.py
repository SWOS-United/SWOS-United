#!/usr/bin/env python3
"""worldgen/club_prices.py -- a continent's clubs priced by the owner's price table (2026-12-12/13).

    python3 -I scripts/worldgen/club_prices.py [--continent europe|south-america] [--world DIR]
                                               [--pages DIR] [--table FILE] [--apply] [--out FILE]

The owner's rules (memory "price conversion rules"; the table and its fit:
bin/data_json/worldgen-cache/work-2026-12-12/prices/):
  table   each player of a club's 16 linked to its saved Transfermarkt page (club_formations.Clubs: the
          club by its players, the player by his name) -> the table's price for his position group at
          his age-corrected value: +15% a year over 27 (at most 7 years), -10% a year under 25 (at
          most 4), on the value's log;
  league  his rank among his league's linked players of his group -> the price at that rank in the
          96/97 league of the same strength rank (leagues ranked by the average price of their 16s:
          26/27 before rebalance.py, 96/97 as it is -- the trial's match);
  price   the mean of the two, the league part moving him at most one price step from the table, then
          the position's cap (G 4.5M, RB/LB 3.5M, D/RW/LW/M 9M, A 15M).
A continent = the clubs matched to a page in its folders (CONTINENTS; Europe: every folder no other
continent has, but MLS1). One continent a run: the others' clubs are not touched. An outfield player's price is his skill
total, so his skills are scaled to it (rebalance.set_total: in proportion, none over 7, key marks
kept; one with no skills at all: squad_prices.scale, i.e. nations.order_skills); a goalkeeper's price
alone changes. Left as they are: a player with no page or no value, the
players set by hand (rebalance_overrides.json pins and skills), places 24 on, clubs without a page.
Places 17-23 (the owner, 2026-12-13, in place of squad_prices.py's 70-85% rule): the same table, age
and cap, the league part ranking him among the league's 16s at his value (their ranks unchanged) --
his Transfermarkt value, as a starter of that value would cost. (No wage_price any more: dropped 2026-12-14.)
--apply writes teams/*.json (each changed team's checksum made again) and, for compare runs,
<out>_<continent>.json (Europe: <out>.json): the continent's clubs and the league match. Run after rebalance.py --apply (it writes teams/
again from teams_before_rebalance/), then seal.py (squad_prices.py is retired). Without --apply it only reports.
"""
import argparse
import collections
import glob
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, 'scripts'))
sys.path.insert(0, HERE)
import club_formations as cf                            # noqa: E402
import club_names                                       # noqa: E402
import rebalance                                        # noqa: E402
import squad_prices                                     # noqa: E402

WORK = os.path.join(REPO, 'bin', 'data_json', 'worldgen-cache', 'work-2026-12-12')
NOT_EUROPE = {'MLS1', 'GUESTS'}       # (GUESTS: the guest clubs' pages -- their files are never priced)
# the Transfermarkt folders of each continent but Europe (tm-pages/<code>/)
CONTINENTS = {
    # RESERVES: the pages saved for clubs with RESERVE players (2026-12-14) -- its league clubs are
    # Brazil's; its pool clubs are never priced; Riteriai and the two Taiwanese clubs match no page
    'south-america': {'BRA1', 'BRA2', 'BRAS', 'ARG1', 'ARG2', 'URU1', 'URU2', 'COLP', 'TDeA', 'BO1A', 'CLPD',
                      'EC1N', 'VZ1A', 'PR1A', 'SUR', 'RESERVES'},
    'north-america': {'MLS1', 'CDN1', 'MEXA', 'MEX2', 'CRPD', 'GU1A', 'HO1A', 'PN1A', 'SL1A'},
    'africa': {'EGY1', 'SFA1', 'MAR1', 'ALG1', 'TUN1', 'GHPL'},
    'asia': {'SA1', 'UAE1', 'QSL', 'CSL', 'JAP1', 'JAP2', 'IRN1', 'RSK1', 'IND1', 'INIL', 'TFPL', 'TFL2'},
    'oceania': {'AUS1', 'A2SW', 'A2VI', 'NNL1', 'NCL1', 'NSL1'},
}
POS = 'G RB LB D RW LW M A'.split()
GRP = {'G': 'G', 'RB': 'FB', 'LB': 'FB', 'D': 'D', 'RW': 'W', 'LW': 'W', 'M': 'M', 'A': 'A'}
CAP = {'G': 40, 'RB': 39, 'LB': 39, 'D': 45, 'RW': 45, 'LW': 45, 'M': 45, 'A': 49}
OLD_FROM, OLD_STEP, OLD_MAX = 27, 0.15, 7
YOUNG_TO, YOUNG_STEP, YOUNG_MAX = 25, 0.10, 4
SQUAD = 7                                               # places 17-23
LEAGUE_WEIGHT = 0.5                                     # (the trial's 50/50: not yet confirmed)
SKIP96 = {'AFRICA', 'ASIA', 'EUROPE', 'NORTH_AMERICA', 'OCEANIA', 'SOUTH_AMERICA', 'CUSTOM', 'POOLPLYR',
          'EUROCUP', 'EUROCWC', 'UEFACUP'}


def adjusted(v, age):
    if not v or age is None:
        return v or 0
    k = OLD_STEP * min(OLD_MAX, max(0, age - OLD_FROM)) - YOUNG_STEP * min(YOUNG_MAX, max(0, YOUNG_TO - age))
    return v * math.exp(k)


def club_files(folder):
    out = []
    for f in sorted(glob.glob(os.path.join(folder, '*.json'))):
        b = os.path.basename(f)[:-5]
        if b in rebalance.NAT or b in SKIP96 or b.endswith('_POOL') or b.startswith('GUESTS'):
            continue
        out.append(f)
    return out


def leagues(files):
    """{(file name, league): [prices of the 16s]}"""
    out = collections.defaultdict(list)
    for f in files:
        for t in json.load(open(f, encoding='latin-1')).get('teams', []):
            out[(os.path.basename(f)[:-5], t['team']['league'])] += [p['price'] for p in t['players'][:16]]
    return out


def league_match(world):
    """each 26/27 league -> the 96/97 league of the same strength rank."""
    old = leagues(club_files(os.path.join(REPO, 'bin', 'data_json', 'teams')))
    new = leagues(club_files(os.path.join(world, 'teams_before_rebalance')))
    avg = lambda ps: sum(ps) / len(ps)
    ro = sorted(old, key=lambda k: -avg(old[k]))
    rn = sorted(new, key=lambda k: -avg(new[k]))
    return {k: ro[min(len(ro) - 1, int(i * len(ro) / len(rn)))] for i, k in enumerate(rn)}, rn


def tm_strength(squad):
    """A club's Transfermarkt strength: the mean of its page's 16 best values, a player shown at 0 at
    the club's median (3 or more shown), else EUR 50,000 (add_divisions.py's rule)."""
    vals = [q.get('value') or 0 for q in squad]
    known = sorted(v for v in vals if v)
    med = known[len(known) // 2] if len(known) >= 3 else 50000
    top = sorted((v or med for v in vals), reverse=True)[:16]
    return sum(top) / len(top) if top else 0


def new_leagues(match, world, clubs, in_continent, comp_of):
    """A league teams_before_rebalance/ has not (one we added: add_divisions.py, 2026-12-14) -> the
    96/97 league of the existing league nearest below it by Transfermarkt strength (its clubs' mean
    tm_strength), the weakest when none is below; the existing leagues' matches unchanged."""
    st = collections.defaultdict(list)
    for f in club_files(os.path.join(world, 'teams')):
        b = os.path.basename(f)[:-5]
        for t in json.load(open(f, encoding='latin-1')).get('teams', []):
            cid, _ = clubs.club_of(t)
            if cid is not None and in_continent(comp_of.get(cid)):
                st[(b, t['team']['league'])].append(tm_strength(clubs.squads[cid]))
    mean = {k: sum(v) / len(v) for k, v in st.items()}
    old = [k for k in match if k in mean]
    for k in mean:
        if k in match:
            continue
        below = [o for o in old if mean[o] <= mean[k]]
        o = max(below, key=lambda o: mean[o]) if below else min(old, key=lambda o: mean[o])
        match[k] = match[o]
        print('new league %s/%d (TM %.0fk) -> as %s/%d (TM %.0fk) -> 96/97 %s/%d'
              % (k + (mean[k] / 1000,) + o + (mean[o] / 1000,) + match[o]))


def old_groups(key):
    f, lg = key
    o = collections.defaultdict(list)
    for t in json.load(open(os.path.join(REPO, 'bin', 'data_json', 'teams', f + '.json'), encoding='latin-1'))['teams']:
        if t['team']['league'] == lg:
            for p in t['players']:
                o[GRP[POS[p['position']]]].append(p['price'])
    return {g: sorted(v, reverse=True) for g, v in o.items()}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--continent', default='europe', choices=['europe'] + sorted(CONTINENTS))
    ap.add_argument('--world', default=os.path.join(REPO, 'bin', 'data_json', 'worlds', '2627'))
    ap.add_argument('--pages', default=cf.tmpages.DEFAULT_DIR)
    ap.add_argument('--table', default=os.path.join(WORK, 'prices', 'price_table_9697.json'))
    ap.add_argument('--apply', action='store_true')
    ap.add_argument('--only', nargs='*', help='only these team files (POLAND ...): the others are not touched')
    ap.add_argument('--out', default=os.path.join(WORK, 'prices', 'club_prices'))
    a = ap.parse_args()
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    table = {g: sorted(((int(k), v) for k, v in t.items()), reverse=True)
             for g, t in json.load(open(a.table)).items()}

    def conv(g, v):
        return next((i for i, frm in table[g] if v >= frm), table[g][-1][0])

    comp_of = {}
    for txt in glob.glob(os.path.join(a.pages, '*.clubs.txt')):
        code = os.path.basename(txt)[:-len('.clubs.txt')]
        for line in open(txt, encoding='utf-8'):
            if line.strip():
                comp_of[line.split('|')[0]] = code
    others = set().union(*[v for k, v in CONTINENTS.items() if k != a.continent])

    def in_continent(code):
        if code is None:
            return False
        if a.continent == 'europe':
            return code not in NOT_EUROPE and code not in others
        return code in CONTINENTS[a.continent]

    clubs = cf.Clubs(a.pages)
    match, rank_new = league_match(a.world)
    new_leagues(match, a.world, clubs, in_continent, comp_of)
    hand = set(rebalance.PINS) | set(rebalance.SKILLS)

    docs, rows, europe, seen = {}, collections.defaultdict(list), collections.defaultdict(list), set()
    extra = collections.defaultdict(list)          # (places 17-23)
    count = collections.Counter()
    for f in club_files(os.path.join(a.world, 'teams')):
        b = os.path.basename(f)[:-5]
        if a.only and b not in a.only:
            continue
        raw = open(f, 'rb').read().decode('latin-1')
        d = json.loads(raw)
        for ti, t in enumerate(d.get('teams', [])):
            cid, _ = clubs.club_of(t)
            if cid is None or not in_continent(comp_of.get(cid)):
                continue
            if cid in seen:
                count['page matched twice: left'] += 1
                continue
            seen.add(cid)
            docs[f] = (d, raw)
            europe[b].append(ti)
            lkey = (b, t['team']['league'])
            link, _ = cf.links(t['players'] + t.get('extra_players', []), clubs.squads[cid])
            for p in t['players'][:16]:
                q = link.get(id(p))
                if p['player_name'] in hand:
                    count['set by hand: left'] += 1
                elif not q or not (q.get('value') or p.get('tm_value')):
                    count['no page or value: left'] += 1
                else:
                    rows[lkey].append([p, adjusted(q.get('value') or p['tm_value'], q.get('age')), t])
            for p in (t.get('extra_players') or [])[:SQUAD]:
                q = link.get(id(p))
                if p['player_name'] in hand:
                    count['17-23 set by hand: left'] += 1
                elif not q or not (q.get('value') or p.get('tm_value')):
                    count['17-23 no page or value: left'] += 1
                else:
                    extra[lkey].append([p, adjusted(q.get('value') or p['tm_value'], q.get('age')), t])
    changed_teams, moves = set(), collections.Counter()

    def put(p, x, t, what):
        count[what] += 1
        if x == p['price']:
            return
        moves[what + (' up' if x > p['price'] else ' down')] += 1
        if p['position'] == 0:
            p['price'] = x
        else:
            if rebalance.total(p):
                rebalance.set_total(p, x)
            else:                                   # (no skills to scale: squad_prices.py's rule)
                v, keys = squad_prices.scale(p, x)
                for i, s in enumerate(rebalance.F):
                    p[s] = v[i] | (8 if i in keys else 0)
                count['skill-less, skills made (nations.order_skills)'] += 1
            assert rebalance.total(p) == x, (p['player_name'], x)
            p['price'] = x
        changed_teams.add(id(t))

    def price(g, pos, val, share, tl):
        cap = CAP[POS[pos]]
        w = min(conv(g, val), cap)
        if not tl:
            return w
        lp = tl[min(len(tl) - 1, int(share * len(tl)))]
        x = int((1 - LEAGUE_WEIGHT) * w + LEAGUE_WEIGHT * lp + 0.5)
        return min(cap, max(w - 1, min(w + 1, x)))

    for lkey in set(rows) | set(extra):
        rs = rows.get(lkey, [])
        ol = old_groups(match[lkey])
        grp = collections.defaultdict(list)
        for r in rs:
            grp[GRP[POS[r[0]['position']]]].append(r)
        vals = {}
        for g, ps in grp.items():
            ps.sort(key=lambda r: -r[1])
            vals[g] = [r[1] for r in ps]
            tl = ol.get(g) or sorted(sum(ol.values(), []), reverse=True)
            for k, (p, val, t) in enumerate(ps):
                put(p, price(g, p['position'], val, (k + 0.5) / len(ps), tl), t, 'priced 1-16')
        # a squad player: ranked among the league's 16s as one of them would be at his value (the
        # 16s' ranks do not move), so he costs what a starter of his value costs
        for p, val, t in extra.get(lkey, []):
            g = GRP[POS[p['position']]]
            vs = vals.get(g)
            tl = (ol.get(g) or sorted(sum(ol.values(), []), reverse=True)) if vs else None
            share = (sum(1 for v in vs if v > val) + 0.5) / len(vs) if vs else 0
            put(p, price(g, p['position'], val, share, tl), t, 'priced 17-23')
    print('%s clubs matched: %d (in %d files); players: %s; prices moved: %s'
          % (a.continent, len(seen), len(europe), dict(count), dict(moves)))
    info = {'europe': europe, 'match': {'%s/%d' % k: '%s/%d' % v for k, v in match.items()},
            'rank_new': ['%s/%d' % k for k in rank_new]}
    if a.apply:
        n = 0
        for f, (d, raw) in docs.items():
            for t in d['teams']:
                if id(t) in changed_teams:
                    t['checksum'] = rebalance.checksum(t['players'])
            club_names._save_json(f, d, raw)
            n += 1
        out = a.out + ('' if a.continent == 'europe' else '_' + a.continent.replace('-', '_')) + '.json'
        json.dump(info, open(out, 'w', encoding='utf-8'), indent=1)
        print('written: %d files, %d teams' % (n, len(changed_teams)))


if __name__ == '__main__':
    main()
