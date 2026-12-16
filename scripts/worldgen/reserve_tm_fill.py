#!/usr/bin/env python3
"""Fill the world's "RESERVE n" places with real players from the club's saved Transfermarkt page.

A RESERVE place takes, in this order:
  1. a player of the club's TM squad the world squad does not have yet, the place's own position
     first (then the same line, then anyone; a keeper's place only a keeper), the most valuable
     first: his name (modport.swos_name), his nationality (his first on TM) and his nationality's
     most common face. The place keeps its position, skills and value -- club_prices prices him
     from his TM value afterwards, as every player linked to a page;
  2. else one of the team's own extra_players (17-23) -- a keeper for a keeper's place, an outfield
     player for an outfield one, the same position or line first: he moves into the place whole (his uuid,
     position, skills, value; the place's shirt number), and the team's checksum is made again.
What neither can fill (often the second keeper: no keeper left on the page or in 17-23) is
reserve_names.py's (a made-up name). Run this first, then reserve_names.py.

  reserve_tm_fill.py            report what it would do
  reserve_tm_fill.py --apply    write teams/*.json
"""
import collections
import glob
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import club_formations as cf                            # noqa: E402
import club_names                                       # noqa: E402
import model                                            # noqa: E402
import modport                                          # noqa: E402
import nations                                          # noqa: E402
import rebalance                                        # noqa: E402
from reserve_names import WORLD, PAGES, is_reserve      # noqa: E402

ALIAS = {'Korea, South': 'South Korea', 'Korea, North': 'North Korea', "Cote d'Ivoire": 'Ivory Coast',
         'Türkiye': 'Turkey', 'United States': 'USA', 'Chinese Taipei': 'Taiwan', 'Curacao': 'Curaçao',
         'Cookinseln': 'Cook Islands', 'Hongkong': 'Hong Kong', 'Bosnia-Herzegovina': 'Bosnia and Herzegovina',
         'Southern Sudan': 'South Sudan', 'The Gambia': 'Gambia', 'DR Congo': 'Congo DR'}


def nat_table():
    by = {}
    for row in nations.NATIONS:
        fifa, _, eng, swos, num = row[:5]
        for k in (eng, swos, fifa):
            if k:
                by[nations.fold(k)] = num
    return by


def main():
    apply = '--apply' in sys.argv
    NAT = nat_table()
    files = sorted(glob.glob(os.path.join(WORLD, '*.json')))
    docs = {f: open(f, 'rb').read().decode('latin-1') for f in files}
    data = {f: json.loads(raw) for f, raw in docs.items()}

    faces = collections.defaultdict(collections.Counter)
    taken = set()
    for d in data.values():
        for t in d.get('teams', []):
            for p in t['players'] + t.get('extra_players', []):
                if not is_reserve(p):
                    faces[p['nationality']][p['face']] += 1
                    taken.add(p['player_name'])

    def nat_of(q, home):
        for n, _ in q.get('nat') or []:
            n = ALIAS.get(n, n)
            v = NAT.get(nations.fold(n))
            if v is not None:
                return v, n
        return home, None

    clubs = cf.Clubs(PAGES)
    changed, log, count, missing_nat = set(), [], collections.Counter(), collections.Counter()
    for f in files:
        for t in data[f].get('teams', []):
            res = [p for p in t['players'] if is_reserve(p)]
            if not res:
                continue
            real = [p for p in t['players'] if not is_reserve(p)]
            home = collections.Counter(p['nationality'] for p in real).most_common(1)[0][0] if real else res[0]['nationality']
            cid, _ = clubs.club_of(t)
            spare = []
            if cid is not None:
                keys = [cf.key(p['player_name']) for p in t['players'] + t.get('extra_players', [])]
                spare = [q for q in clubs.squads[cid]
                         if not any(cf.same_man(cf.key(q['name']), k) for k in keys)
                         and modport.swos_name(q['name']) not in taken]
            extras = t.get('extra_players') or []
            team_changed = False
            for p in res:
                want = nations.CODE_POS[p['position']]
                line = nations.GROUP.get(want)

                def rank(q):
                    tp = model.TM_POS.get(q.get('position') or '', '')
                    exact = tp == want
                    same = nations.GROUP.get(tp) == line
                    return (exact, same, q.get('value') or 0)
                cands = [q for q in spare if (model.TM_POS.get(q.get('position') or '') == 'G') == (want == 'G')]
                if cands:
                    q = max(cands, key=rank)
                    spare.remove(q)
                    name = modport.swos_name(q['name'])
                    nat, nname = nat_of(q, home)
                    if nname is None:
                        missing_nat[str(q.get('nat'))] += 1
                    face = faces[nat].most_common(1)[0][0] if faces[nat] else p['face']
                    log.append('%s|%s|%s -> %s (TM %s, %s)|nat %d -> %d|face %d -> %d'
                               % (os.path.basename(f)[:-5], t['team']['team_name'], p['player_name'], name,
                                  q.get('position'), nname or 'nat?', p['nationality'], nat, p['face'], face))
                    taken.add(name)
                    p['player_name'], p['nationality'], p['face'] = name, nat, face
                    count['from the TM page'] += 1
                    team_changed = True
                elif any((x['position'] == 0) == (p['position'] == 0) for x in extras):
                    same = [x for x in extras if (x['position'] == 0) == (p['position'] == 0)]
                    x = max(same, key=lambda x: (x['position'] == p['position'],
                                                 nations.GROUP.get(nations.CODE_POS[x['position']]) == line,
                                                 x.get('price', 0)))
                    extras.remove(x)
                    i = t['players'].index(p)
                    x = dict(x, shirt_number=p['shirt_number'])
                    log.append('%s|%s|%s -> %s (promoted from 17-23, pos %d into pos %d)'
                               % (os.path.basename(f)[:-5], t['team']['team_name'], p['player_name'],
                                  x['player_name'], x['position'], p['position']))
                    t['players'][i] = x
                    t['checksum'] = rebalance.checksum(t['players'])
                    count['promoted from 17-23'] += 1
                    team_changed = True
                else:
                    count['left (nothing on TM)'] += 1
            if team_changed:
                changed.add(f)

    for line in log:
        print(line)
    print('RESERVE places: %s; files: %d' % (dict(count), len(changed)))
    if missing_nat:
        print('TM nationalities not found (the club\'s country used):', dict(missing_nat))
    if apply:
        for f in changed:
            club_names._save_json(f, data[f], docs[f])
        print('written')


if __name__ == '__main__':
    main()
