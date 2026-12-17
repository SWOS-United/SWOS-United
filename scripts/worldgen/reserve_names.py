#!/usr/bin/env python3
"""Names for the world's "RESERVE n" players that Transfermarkt cannot fill.

The Mod's data has placeholder players named RESERVE 1..16. reserve_tm_fill.py fills what the
club's saved TM page (or its own extra_players 17-23) can; EVERY RESERVE place left after it gets a
made-up name here, the way the game makes a trialist's ("TRAIL"/"RES",
pickRandomTrialistOriginValue in src/transfer_market.c):
  the FIRST word of a random player of the same nationality + the LAST word of another one.
The face (skin/hair) is the nationality's AVERAGE one -- the most common face among its players --
and only players with that face give names (so a naturalised player's name is not drawn). A
hyphenated first word (a Chinese given name) never takes a hyphenated last word (another given name).
Only the name and the face change: no position, skill or value (the team's checksum stays).
Seeded by the player's uuid, so a run always gives the same names.

  reserve_names.py            report what it would do
  reserve_names.py --apply    write teams/*.json
"""
import collections
import glob
import json
import os
import random
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import club_formations as cf                            # noqa: E402
import club_names                                       # noqa: E402

REPO = os.path.normpath(os.path.join(HERE, '..', '..'))
WORLD = os.path.join(REPO, 'bin', 'data_json', 'worlds', '2627', 'teams')
PAGES = os.path.join(REPO, 'bin', 'data_json', 'worldgen-cache', 'tm-pages')
NAME_MAX = 22                       # the game's player name (23 bytes with its 0)


def is_reserve(p):
    return (p.get('player_name') or '').upper().startswith('RESERVE')


def latin1(s):
    try:
        s.encode('latin-1')
        return True
    except UnicodeEncodeError:
        return False


def main():
    apply = '--apply' in sys.argv
    files = sorted(glob.glob(os.path.join(WORLD, '*.json')))
    docs = {f: open(f, 'rb').read().decode('latin-1') for f in files}
    data = {f: json.loads(raw) for f, raw in docs.items()}

    # every real player of the world, by nationality: (name, face)
    pool = collections.defaultdict(list)
    taken = set()
    for d in data.values():
        for t in d.get('teams', []):
            for p in t['players'] + t.get('extra_players', []):
                n = p.get('player_name') or ''
                if not n or is_reserve(p) or n.startswith('*'):
                    continue
                taken.add(n)
                pool[p['nationality']].append((n, p['face']))

    mode = {nat: collections.Counter(fc for _, fc in v).most_common(1)[0][0] for nat, v in pool.items()}
    pool = {nat: [x for x in v if x[1] == mode[nat]] for nat, v in pool.items()}
    changed, made, left = set(), [], collections.Counter()
    for f in files:
        for t in data[f].get('teams', []):
            res = [p for p in t['players'] if is_reserve(p)]
            if not res:
                continue
            todo = res                  # (reserve_tm_fill.py has taken what TM gives: run it first)
            for p in todo:
                src = pool.get(p['nationality'])
                if not src or len(src) < 2:
                    left['no players of the nationality'] += 1
                    continue
                rng = random.Random(p['uuid'])
                for _ in range(1000):
                    a, _ = rng.choice(src)
                    b, _ = rng.choice(src)
                    if a == b or ' ' not in b:
                        continue
                    first, last = a.split(' ')[0], b.split(' ')[-1]
                    if '-' in first and '-' in last:
                        continue
                    face = mode[p['nationality']]
                    name = first + ' ' + last
                    if len(name) <= NAME_MAX and name not in taken and latin1(name):
                        break
                else:
                    left['no name found'] += 1
                    continue
                taken.add(name)
                made.append((os.path.basename(f)[:-5], t['team']['team_name'], p['player_name'], name,
                             p['nationality'], p['face'], face))
                p['player_name'], p['face'] = name, face
                changed.add(f)

    for m in made:
        print('%s|%s|%s -> %s|nat %d|face %d -> %d' % m)
    print('named: %d players in %d files; %s' % (len(made), len(changed), dict(left)))
    if apply:
        for f in changed:
            club_names._save_json(f, data[f], docs[f])
        print('written')


if __name__ == '__main__':
    main()
