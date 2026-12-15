#!/usr/bin/env python3
"""worldgen/club_formations.py -- each club plays the formation it really plays (docs/WORLD_DATAGEN.md §18).

    python3 -I scripts/worldgen/club_formations.py [--world DIR] [--pages DIR] [--only FILE...] [--apply]
                                                   [--report FILE]

The owner's rule (2026-12-12): a club's tactic and first eleven come from its last real match -- its
Transfermarkt club page's "Most recent formation" (tmpages.final_formation), saved into the pages folder
(default bin/data_json/worldgen-cache/tm-pages/, a subfolder a league). For each club of the world's
teams/ (the national teams' files and the pools are not clubs) whose squad matches a saved club page
(by its players: the most names in common, at least MIN_MATCH and clearly more than any other page):

  tactic   the real formation's (nations.tactic_of: FORMATION_TACTIC, 4-2-3-1 -> 4-2-4 with wingers,
           else 4-5-1). A page saved without a formation (the site shows none for some clubs): one of
           FALLBACK, drawn by the team's uuid (the same on every run).
  XI       ONLY the tactic comes from the page (the owner, 2026-12-14), then the squad AS IT IS
           fits it: the XI is its 16's best (price) for each of the tactic's places (nobody moves
           between the 16 and 17-23, so the prices stay right), each place's own position first (best_for, FILL),
           never the last match's starters (Valverde, a midfielder who stood in at right-back, stays
           in midfield).
  bench    the strongest five left (rebalance.strongest_bench), goalkeeper, defenders, midfielders,
           forwards (rebalance.sort_bench).

Each starter TAKES HIS PLACE'S POSITION (the owner, 2026-12-14, as the national teams: a centre-back
on the right-back place becomes RB); his skills and price stay. 3-4-3 / 5-2-3 places: memory "club
tactic rules" (5-2-3 option A with three real strikers in the XI, else B; ROLES_523). A real 4-3-3 is
the game's 4-3-3 (the owner, 2026-12-14). The records are reordered (the XI in place order, the line-up
0..15) and the checksum made again. Clubs set by hand (rebalance_overrides.json 'clubs': Bayern) are
left alone; a club with NO saved page draws one of FALLBACK too (the owner, 2026-12-14), its best
for each place. Files: latin-1 in, written as they were (club_names._save_json).
Order now (2026-12-14): club_prices.py per continent, club_formations.py, then rebalance.py --only-caps
(the formations move players into the 16). Without --apply it only reports.
"""
import argparse
import collections
import glob
import json
import os
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(REPO, 'scripts'))
sys.path.insert(0, HERE)
import nations                                          # noqa: E402
import rebalance                                        # noqa: E402
import tmpages                                          # noqa: E402

POS = 'G RB LB D RW LW M A'.split()
FALLBACK = ['4-4-2', '4-2-4', '3-5-2', '4-3-3', '4-5-1', '5-2-3']     # (the owner, 2026-12-12)
MIN_MATCH = 8
# Transfermarkt's position -> its line (the upgrade's "same position" when no exact one starts)
TM_LINE = {'Goalkeeper': 'G', 'Centre-Back': 'D', 'Left-Back': 'D', 'Right-Back': 'D', 'Sweeper': 'D',
           'Defender': 'D', 'Defensive Midfield': 'M', 'Central Midfield': 'M', 'Attacking Midfield': 'M',
           'Left Midfield': 'M', 'Right Midfield': 'M', 'Midfield': 'M', 'Left Winger': 'F',
           'Right Winger': 'F', 'Centre-Forward': 'F', 'Second Striker': 'F', 'Attack': 'F'}
WIDE_TM = {'Left Winger', 'Right Winger', 'Left Midfield', 'Right Midfield'}
LINE_OF_POS = {'G': 'G', 'RB': 'D', 'LB': 'D', 'D': 'D', 'RW': 'M', 'LW': 'M', 'M': 'M', 'A': 'F'}
# a place's role -> the squad positions that may fill it, best first (no real line-up)
FILL = {'RB': ['RB', 'LB', 'D'], 'LB': ['LB', 'RB', 'D'], 'D': ['D', 'RB', 'LB', 'M'],
        'RW': ['RW', 'LW', 'M', 'A'], 'LW': ['LW', 'RW', 'M', 'A'], 'M': ['M', 'RW', 'LW', 'A', 'D'],
        'A': ['A', 'RW', 'LW', 'M']}
TACTIC_NO = {v: k for k, v in nations.TACTIC_NAMES.items()}


def key(name):
    return nations.tokens(name.replace('_', ' '))


def same_man(a, b):
    """Two name keys are one man: equal, or one inside the other with the same last word."""
    return a == b or (a and b and (a <= b or b <= a) and len(a & b) >= 2)


class Clubs:
    """The saved club pages: squads, formations, and which club a world team is (by its players)."""

    def __init__(self, folder):
        self.pages = tmpages.Pages(folder)
        self.squads = {i: s for i, s in self.pages.squads.items() if s}
        self.club_pages = {i: pg for (k, i, s), pg in self.pages.pages.items() if k == 'club'}
        self.index = collections.defaultdict(set)
        for cid, squad in self.squads.items():
            for p in squad:
                self.index[key(p['name'])].add(cid)

    def club_of(self, team):
        votes = collections.Counter()
        for r in team['players'] + team.get('extra_players', []):
            for cid in self.index.get(key(r['player_name']), ()):
                votes[cid] += 1
        best = votes.most_common(2)
        if not best or best[0][1] < MIN_MATCH or (len(best) > 1 and best[1][1] * 2 > best[0][1]):
            return None, best[0][1] if best else 0
        return best[0][0], best[0][1]

    def formation(self, cid):
        """(the formation or None, whether a club page was saved at all)."""
        f = self.pages.formations.get(cid)
        return f, cid in self.club_pages


def links(squad, tm):
    """{id(record): Transfermarkt squad row} and {Transfermarkt id: record}."""
    link, by_tm = {}, {}
    keys = [(p, key(p['name'])) for p in tm]
    for r in squad:
        rk = key(r['player_name'])
        hits = [p for p, k in keys if same_man(rk, k) and p['player_id'] not in by_tm]
        if len(hits) == 1:
            link[id(r)] = hits[0]
            by_tm[hits[0]['player_id']] = r
    return link, by_tm


def value_of(r, link):
    p = link.get(id(r))
    return p['value'] if p and p.get('value') else None


# 5-2-3's two options (the owner, 2026-12-12): A with three real strikers in the XI, else B
ROLES_523 = {'A': 'RB D D LB A D LW A RW A', 'B': 'RB D D LB RW D M LW M A'}


def roles_of(tactic, strikers):
    """The tactic's places 2..11 as roles (SWOS_ROLES; 5-2-3: option A with 3+ strikers, else B)."""
    if tactic == TACTIC_NO['5-2-3']:
        return ROLES_523['A' if strikers >= 3 else 'B'].split()
    return nations.SWOS_ROLES[tactic].split()


def best_for(tactic, squad, used):
    """The squad's best (price) for each of a tactic's places: the goalkeeper, then places 2..11 by
    FILL, every place's exact position first."""
    roles = ['G'] + roles_of(tactic, sum(1 for r in squad if POS[r['position']] == 'A'))
    pick = [None] * 11
    taken = set(used)
    for level in range(5):
        for slot, role in enumerate(roles):
            if pick[slot] is not None:
                continue
            want = ['G'] if role == 'G' else FILL[role]
            if level >= len(want):
                continue
            c = [r for r in squad if id(r) not in taken and POS[r['position']] == want[level]]
            if c:
                pick[slot] = max(c, key=lambda r: r['price'])
                taken.add(id(pick[slot]))
    for slot in range(11):                              # (a squad short of a position: anyone left)
        if pick[slot] is None:
            c = [r for r in squad if id(r) not in taken and (r['position'] == 0) == (slot == 0)] or \
                [r for r in squad if id(r) not in taken]
            pick[slot] = max(c, key=lambda r: r['price'])
            taken.add(id(pick[slot]))
    return pick, roles[1:]


def drawn(team):
    """No real formation: one of FALLBACK drawn by the team's uuid (the same on every run)."""
    name = FALLBACK[zlib.crc32(team['uuid'].encode()) % len(FALLBACK)]
    tactic = TACTIC_NO[name]
    xi, roles = best_for(tactic, team['players'][:16], ())
    return tactic, xi, roles, name


def plan(team, cid, clubs):
    """(tactic, the XI's records in place order, their roles, the report's words) of a matched club.
    ONLY the formation is taken from the page (the owner, 2026-12-14: "do not use the last starting
    formation, only the tactic they played"): the XI is the squad's best (price) for each of the
    tactic's places, each place's own position first (best_for) -- never the last match's starters,
    so a midfielder who stood in at right-back once is not made a right-back."""
    squad = team['players'] + team.get('extra_players', [])
    f, _ = clubs.formation(cid)
    if not f:
        tactic, xi, roles, name = drawn(team)
        return tactic, xi, roles, ['no formation on the page: %s drawn' % name]
    # a 4-2-3-1 is the game's 4-2-4 when the squad has wingers for both flanks, else 4-5-1
    link, _ = links(squad, clubs.squads[cid])
    side = {'R': 0, 'L': 0}
    for r in squad:
        tp = (link.get(id(r)) or {}).get('position') or ''
        if POS[r['position']] == 'RW' or tp in ('Right Winger', 'Right Midfield'):
            side['R'] += 1
        if POS[r['position']] == 'LW' or tp in ('Left Winger', 'Left Midfield'):
            side['L'] += 1
    tactic, fname, known = nations.tactic_of(dict(source='tm', formation=f['formation']),
                                             side['R'] > 0 and side['L'] > 0)
    xi, roles = best_for(tactic, team['players'][:16], ())     # (the squad as it is: its 16)
    notes = ['%s (%s)' % (f['formation'], f['date'])]
    if not known:
        notes.append('formation %s not in the table: %s' % (fname, nations.TACTIC_NAMES[tactic]))
    return tactic, xi, roles, notes


def apply_plan(team, tactic, xi, roles):
    """The XI in place order, each starter TAKING HIS PLACE'S POSITION (the owner, 2026-12-14: as the
    national teams do -- a centre-back on the right-back place becomes RB; skills and price stay)."""
    moved = 0
    for r, role in zip(xi[1:], roles):
        if r['position'] and POS[r['position']] != role:     # (a keeper on an outfield place: left)
            r['position'] = POS.index(role)
            moved += 1
    # the squad as it is (the owner, 2026-12-14): the 16 stay the 16, the extras untouched -- only the
    # XI in place order, the other five the bench (goalkeeper, defenders, midfielders, forwards)
    rest = [r for r in team['players'][:16] if all(r is not x for x in xi)]
    team['players'] = list(xi) + rest + team['players'][16:]
    team['team']['player_numbers'] = list(range(16))
    team['team']['tactics'] = tactic
    rebalance.sort_bench(team)
    team['checksum'] = rebalance.checksum(team['players'])
    return moved


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--world', default=os.path.join(REPO, 'bin', 'data_json', 'worlds', '2627'))
    ap.add_argument('--pages', default=tmpages.DEFAULT_DIR)
    ap.add_argument('--only', nargs='*', help="only these team files (names: USA, ENGLAND ...)")
    ap.add_argument('--apply', action='store_true', help='write the teams (else report only)')
    ap.add_argument('--report', help='write the report here too')
    a = ap.parse_args()
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    clubs = Clubs(a.pages)
    files = sorted(glob.glob(os.path.join(a.world, 'teams', '*.json')))
    files = [f for f in files if os.path.basename(f)[:-5] not in rebalance.NAT and not f.endswith('_POOL.json')]
    if a.only:
        files = [f for f in files if os.path.basename(f)[:-5] in a.only]
    out, lines, count = {}, [], collections.Counter()
    seen = {}
    raws = {}
    for f in files:
        raws[f] = open(f, 'rb').read().decode('latin-1')    # (the game's JSON: latin-1, as written)
        d = json.loads(raws[f])
        for t in d.get('teams', []):
            name = t['team']['team_name']
            cid, score = clubs.club_of(t)
            if cid is None and name not in rebalance.CLUBS:
                # no saved page (the owner, 2026-12-14): a formation drawn like a page without one
                old_t = t['team']['tactics']
                tactic, xi, roles, fname = drawn(t)
                count['positions taken'] += apply_plan(t, tactic, xi, roles)
                count['no saved page: drawn'] += 1
                count['tactic changed'] += tactic != old_t
                lines.append('%-22s %-24s %s -> %s | no saved page: %s drawn' % (
                    name, os.path.basename(f), nations.TACTIC_NAMES.get(old_t, old_t), fname, fname))
                out[f] = d
                continue
            if cid is None:
                count['by hand'] += 1
                continue
            if cid in seen:
                lines.append('%-22s %s: page %s already matched %s -- skipped' % (name, os.path.basename(f), cid, seen[cid]))
                count['page matched twice'] += 1
                continue
            seen[cid] = name
            if name in rebalance.CLUBS:
                lines.append('%-22s by hand (rebalance_overrides.json): left' % name)
                count['by hand'] += 1
                continue
            old = (t['team']['tactics'], [t['players'][i]['player_name'] for i in t['team']['player_numbers'][:11]])
            tactic, xi, roles, notes = plan(t, cid, clubs)
            count['positions taken'] += apply_plan(t, tactic, xi, roles)
            new = [p['player_name'] for p in t['players'][:11]]
            count['real formation' if not notes[0].startswith('no formation') else 'drawn'] += 1
            count['tactic changed'] += tactic != old[0]
            ins = [n for n in new if n not in old[1]]
            lines.append('%-22s %-24s %s -> %s | %s' % (name, os.path.basename(f), nations.TACTIC_NAMES.get(old[0], old[0]),
                                                     nations.TACTIC_NAMES[tactic], '; '.join(notes)))
            lines.append('%22s XI: %s' % ('', ', '.join('%s %s' % (r, n) for r, n in zip(['G'] + roles, new))))
            if ins:
                lines.append('%22s new in the XI: %s' % ('', ', '.join(ins)))
            out[f] = d
    print('\n'.join(lines))
    print('clubs: %s' % dict(count))
    if a.report:
        with open(a.report, 'w', encoding='utf-8') as fh:
            fh.write('\n'.join(lines) + '\nclubs: %s\n' % dict(count))
    if a.apply:
        import club_names
        for f, d in out.items():
            club_names._save_json(f, d, raws[f])
        print('written:', len(out), 'files')


if __name__ == '__main__':
    main()
