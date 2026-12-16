#!/usr/bin/env python3
"""worldgen/add_divisions.py -- a country's lower divisions added to World 2026-27 from Transfermarkt
pages we saved ourselves (the owner, 2026-12-14: "We will not use his mod or his work anymore. We are
building on our own from here on." First use: Poland's 1. Liga and 2. Liga).

    python3 -I scripts/worldgen/add_divisions.py --country POLAND --league PL2:1 --league PL2L:2 [--apply]

Each <CODE>:<division> is a league folder of tm-pages/ (its <CODE>.clubs.txt, in the league page's
order) and the division its clubs play in. For every club not yet in the country's team file:
  - its squad from its saved page: names (the game's: upper-case ASCII), Transfermarkt's position
    (model.TM_POS), shirt numbers (model.free_numbers), nationality (the first of the page's the
    game knows, else the country's), the face most common among the world's players of that
    nationality; the 16 and up to 14 more by value (model.pick_sixteen);
  - a value for a player the page shows none for (the 2. Liga's: most of its clubs show EUR 0): the
    club's median of those it shows, else the league's, else EUR 50,000 -- kept in "tm_value" so
    club_prices.py prices him like the rest (its IMPUTED leagues), the owner's "scale them down to
    their level" coming from the league part of the price (club_prices.py, a new league matched by
    its Transfermarkt strength);
  - a team record like the file's others: its ordinal after the last, "league" its division, the
    coach from the page's last line-up, kits and tactic as the file's first team's (kits.py and
    club_formations.py set them after), uuids uuid5 of "2627/team/tm.<club id>" and
    ".../player/<player id>" (canonical: docs/TEAM_IDS.md), skills empty and price 0 until
    club_prices.py prices them (an outfield player's price is his skill total).
Without --apply it only reports. Then: club_prices.py --only <COUNTRY> --apply, club_formations.py
--only <COUNTRY> --apply, rebalance.py --only-caps --apply, kits.py, and the league's shape in
competitions/leagues.json and src/world_data.c (by hand), seal.py.
"""
import argparse
import collections
import glob
import json
import os
import statistics
import sys
import uuid

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(REPO, 'scripts'))
import club_names                                       # noqa: E402
import model                                            # noqa: E402
import modport                                          # noqa: E402
import nations                                          # noqa: E402
from reserve_tm_fill import ALIAS, nat_table            # noqa: E402

WORLD = os.path.join(REPO, 'bin', 'data_json', 'worlds', '2627', 'teams')
PAGES = os.path.join(REPO, 'bin', 'data_json', 'worldgen-cache', 'tm-pages')
NAMESPACE = uuid.UUID("af19cc5a-6529-537b-935b-407bd73b75fb")   # (world_import.py / assign_team_uuids.py)
POS = 'G RB LB D RW LW M A'.split()
FLOOR_VALUE = 50000
# the game's 16 letters: names model.club_name cuts badly, by Transfermarkt club id (the owner may change them)
NAMES = {'15906': 'TERMALICA NIEC.', '30753': 'UNIA SKIERNIEW.', '28893': 'PUSZCZA NIEPOL.', '8984': 'SANDECJA N. SACZ',
         '8641': 'STAL ST. WOLA', '50162': 'PODHALE N. TARG', '26564': 'OLIMPIA GRUDZ.', '31568': 'REKORD B-B',
         '18565': 'LECHIA Z. GORA', '7153': 'ZAWISZA BYDG.', '30998': 'POGON GRODZISK',
         '6361': 'PODBESKIDZIE B-B', '10704': 'RESOVIA', '6628': 'LEGIA WA-WA II'}
SKILLS = ('passing', 'velocity', 'heading', 'tackling', 'control', 'speed', 'finishing')


def mode_faces():
    faces = collections.defaultdict(collections.Counter)
    for f in glob.glob(os.path.join(WORLD, '*.json')):
        for t in json.loads(open(f, 'rb').read().decode('latin-1')).get('teams', []):
            for p in t['players'] + t.get('extra_players', []):
                faces[p['nationality']][p['face']] += 1
    return {n: c.most_common(1)[0][0] for n, c in faces.items()}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--country', required=True, help='the team file (POLAND)')
    ap.add_argument('--league', action='append', required=True, help='<tm folder>:<division>')
    ap.add_argument('--apply', action='store_true')
    a = ap.parse_args()
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    path = os.path.join(WORLD, a.country + '.json')
    raw = open(path, 'rb').read().decode('latin-1')
    d = json.loads(raw)
    teams = d['teams']
    country = teams[0]['team']['country_number']
    home = collections.Counter(p['nationality'] for t in teams for p in t['players']).most_common(1)[0][0]
    NAT, FACE = nat_table(), mode_faces()
    have = {t['uuid'] for t in teams}
    names = {t['team']['team_name'] for t in teams}
    template = teams[0]['team']
    ordinal = max(t['team']['team_ordinal'] for t in teams) + 1
    added = []
    for spec in a.league:
        code, div = spec.split(':')
        div = int(div)
        clubs = [l.rstrip('\n').split('|') for l in open(os.path.join(PAGES, code + '.clubs.txt'), encoding='utf-8') if l.strip()]
        pages = {}
        for f in glob.glob(os.path.join(PAGES, code, '*.tm.json')):
            pg = json.load(open(f, encoding='utf-8'))
            if pg.get('kind') == 'club':
                pages[pg['id']] = pg
        known = [p['value'] for pg in pages.values() for p in pg['players'] if p.get('value')]
        league_med = statistics.median(known) if known else FLOOR_VALUE
        for cid, slug, tmname in clubs:
            tu = str(uuid.uuid5(NAMESPACE, '2627/team/tm.%s' % cid))
            if tu in have:
                print('%s: already in the file' % tmname)
                continue
            pg = pages[cid]
            vals = [p['value'] for p in pg['players'] if p.get('value')]
            med = statistics.median(vals) if len(vals) >= 3 else league_med
            rows = []
            for i, q in enumerate(pg['players']):
                pos = model.TM_POS.get(q.get('position') or '')
                if not pos:
                    continue
                nat = home
                for n, _ in q.get('nat') or []:
                    v = NAT.get(nations.fold(ALIAS.get(n, n)))
                    if v is not None:
                        nat = v
                        break
                value = q.get('value') or max(FLOOR_VALUE, int(med))
                rows.append(dict(pos=pos, value=value, order=i, q=q, nat=nat, imputed=not q.get('value'),
                                 number=q.get('number')))
            sixteen, extras = model.pick_sixteen(rows)
            squad = sixteen + extras[:14]
            model.free_numbers(squad)

            def player(r):
                q = r['q']
                p = dict(uuid=str(uuid.uuid5(NAMESPACE, '2627/team/tm.%s/player/%s' % (cid, q['player_id']))),
                         nationality=r['nat'], cached_match_value=0, shirt_number=r['number'],
                         player_name=modport.swos_name(q['name']), position=POS.index(r['position']),
                         face=FACE.get(r['nat'], 0), flags=0, cards=0, injury=0, status_bucket=0)
                p.update({k: 0 for k in SKILLS})
                p.update(price=0, goal_stats=[0, 0, 0, 0], form=0)
                if r['imputed']:
                    p['tm_value'] = r['value']
                return p
            name = NAMES.get(cid) or model.club_name(tmname)
            if name in names:
                name = model.club_name(pg.get('club') or tmname)
            names.add(name)
            coach = ((pg.get('formation') or {}).get('coach') or '')
            hdr = dict(template)
            hdr.update(team_ordinal=ordinal, global_team_number=0, team_name=name, league=div,
                       coach_name=modport.swos_name(coach, 24) if isinstance(coach, str) else '',
                       player_numbers=list(range(16)))
            t = dict(uuid=tu, checksum='', team=hdr, players=[player(r) for r in sixteen],
                     extra_players=[player(r) for r in extras[:14]])
            assert t['team']['country_number'] == country
            teams.append(t)
            added.append((code, div, ordinal, name, len(t['players']) + len(t['extra_players']),
                          sum(r['imputed'] for r in squad)))
            ordinal += 1
    for x in added:
        print('%s div %d #%d %-18s players %d (values imputed %d)' % x)
    d['count'] = len(teams)
    print('teams in %s: %d' % (a.country, len(teams)))
    if a.apply:
        club_names._save_json(path, d, raw)
        print('written', path)


if __name__ == '__main__':
    main()
