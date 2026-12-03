#!/usr/bin/env python3
"""fifa_names.py -- World 2026-27's nation names as FIFA's country list names them (the owner,
2026-11-30; https://en.wikipedia.org/wiki/List_of_FIFA_country_codes, with FIFA's own CZECHIA and
TURKIYE), shortened to the game's 17 letters where longer, in the game's style.

    python3 -I scripts/worldgen/fifa_names.py            # print what would change
    python3 -I scripts/worldgen/fifa_names.py --write    # change it

--write changes, in the world's folder (gitignored): the national teams' names (teams/EUROPE.json
...), the ranking's (competitions/national_ranking.json); in the repo:
scripts/worldgen/data/national_ranking_2627.json, scripts/worldgen/nations.py's table (so a new
nations.py run keeps them), src/nat_fifa_names.c (the league countries' names, put in when the world
is installed: world_baked.c), and the world's fingerprint (WORLD.ini and src/world_data.c's baked
one: the package must be rebuilt after -- scripts/make_world_package.sh).
"""
import hashlib
import json
import os
import re
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
WORLD = os.path.join(ROOT, 'bin', 'data_json', 'worlds', '2627')
NATIONAL_FILES = ('EUROPE', 'AFRICA', 'ASIA', 'OCEANIA', 'NORTH_AMERICA', 'SOUTH_AMERICA')

# FIFA code -> the national team's name
TEAM_NAMES = {
    'NED': 'NETHERLANDS', 'TPE': 'CHINESE TAIPEI', 'TUR': 'TURKIYE', 'FRO': 'FAROE ISLANDS',
    'EQG': 'EQUATORIAL GUINEA', 'LCA': 'SAINT LUCIA', 'SUR': 'SURINAME', 'IRL': 'REP. OF IRELAND',
    'CTA': 'CENTRAL AFR. REP.', 'STP': 'SAO TOME-PRINCIPE', 'TCA': 'TURKS-CAICOS IS.',
    'UAE': 'UNITED ARAB EMIR.', 'VIN': 'ST. VINCENT-GREN.', 'VIR': 'U.S. VIRGIN IS.',
}
# a league country's number -> (its name, its adjective or None: kept)
COUNTRY_NAMES = {
    6: ('CZECHIA', None), 18: ('REP. OF IRELAND', None), 25: ('NETHERLANDS', None), 38: ('TURKIYE', None),
    66: ('SURINAME', 'SURINAME'), 67: ('CHINESE TAIPEI', None), 98: ('UNITED ARAB EMIR.', None),
}


def load(path):
    with open(path, 'rb') as f:
        return json.loads(f.read().decode('latin-1'))


def save(path, data, like):
    """Written as the file was (its indent, its encoding: latin-1 as the game's JSON)."""
    indent = 1 if '\n "' in like[:200] else 2 if '\n  "' in like[:200] else None
    text = json.dumps(data, indent=indent, ensure_ascii=False)
    if like.endswith('\n'):
        text += '\n'
    with open(path, 'wb') as f:
        f.write(text.encode('latin-1'))


def main():
    write = '--write' in sys.argv
    assert all(len(n) <= 17 for n in TEAM_NAMES.values()) and all(len(n) <= 17 for n, _ in COUNTRY_NAMES.values())
    rank_path = os.path.join(WORLD, 'competitions', 'national_ranking.json')
    rank = load(rank_path)
    by_pos = {(t['country'], t['ordinal']): t['code'] for t in rank['teams']}
    changed = []

    # the national teams' names
    for nf in NATIONAL_FILES:
        path = os.path.join(WORLD, 'teams', nf + '.json')
        raw = open(path, 'rb').read().decode('latin-1')
        data = json.loads(raw)
        n = 0
        for t in data['teams']:
            code = by_pos.get((t['team']['country_number'], t['team']['team_ordinal']))
            if code in TEAM_NAMES and t['team']['team_name'] != TEAM_NAMES[code]:
                changed.append('team %s: %s -> %s' % (code, t['team']['team_name'], TEAM_NAMES[code]))
                t['team']['team_name'] = TEAM_NAMES[code]
                n += 1
        if write and n:
            save(path, data, raw)

    # the rankings (the world's and the repo's source)
    for path in (rank_path, os.path.join(ROOT, 'scripts', 'worldgen', 'data', 'national_ranking_2627.json')):
        raw = open(path, 'rb').read().decode('latin-1' if path == rank_path else 'utf-8')
        data = json.loads(raw)
        n = 0
        for t in data['teams']:
            if t['code'] in TEAM_NAMES and t['name'] != TEAM_NAMES[t['code']]:
                t['name'] = TEAM_NAMES[t['code']]
                n += 1
        changed.append('%s: %d names' % (os.path.relpath(path, ROOT), n))
        if write and n:
            if path == rank_path:
                save(path, data, raw)
            else:
                with open(path, 'w', encoding='utf-8', newline='\n') as f:
                    f.write(json.dumps(data, indent=1 if '\n "' in raw[:200] else 2, ensure_ascii=False)
                            + ('\n' if raw.endswith('\n') else ''))

    # (the club files' country_name is left: team_packs.c / world_packs.c match files by it --
    #  CZECH_REPUBLIC, REPUBLIC_IRELAND --, the game's lists show _countriesTable's: below)

    # nations.py's table: the game name (4th) of each renamed nation
    np_path = os.path.join(ROOT, 'scripts', 'worldgen', 'nations.py')
    src = open(np_path, encoding='utf-8').read()
    for code, name in TEAM_NAMES.items():
        src2 = re.sub(r"\('%s', '([A-Z]+)', '([^']*)', '[^']*'," % code,
                      lambda m: "('%s', '%s', '%s', '%s'," % (code, m.group(1), m.group(2), name), src, count=1)
        if src2 == src and ("'%s'" % name) not in src:
            print('nations.py: %s not found' % code)
        src = src2
    if write:
        with open(np_path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(src)

    # the league countries' names (runtime: src/nat_fifa_names.c)
    rows = []
    for num, (name, adj) in sorted(COUNTRY_NAMES.items()):
        rows.append('    { %3d, "%s", %s },' % (num, name, '"%s"' % adj if adj else '0'))
    c_src = '''/*
 * nat_fifa_names.c -- GENERATED by scripts/worldgen/fifa_names.py (do not edit by hand).
 *
 * World 2026-27's league countries named as FIFA's list names them (the owner, 2026-11-30): put in
 * _countriesTable when the world is installed (world_baked.c, beside nat_fifa_codes.c), each a copy
 * of its entry -- the first byte (its region) and, unless given, its adjective kept. 96/97 and
 * Europe 1984-85 keep the game's.
 */
#include <stdint.h>
#include <string.h>
#include "world.h"                      /* (SWOS_WORLDS) */

#if SWOS_WORLDS
static const struct { uint8_t country; const char *name, *adjective; } kNames[] = {
%s
};

void NatNames_InstallFifa(void)
{
    extern void *_countriesTable[262];
    static char buf[sizeof kNames / sizeof kNames[0]][64];
    for (uint32_t i = 0; i < sizeof kNames / sizeof kNames[0]; i++) {
        const char *old = (const char *)_countriesTable[kNames[i].country];
        char *b = buf[i];
        size_t k = 0;
        if (!old)
            continue;
        const char *adj = kNames[i].adjective ? kNames[i].adjective : old + 1 + strlen(old + 1) + 1;
        if (1 + strlen(kNames[i].name) + 1 + strlen(adj) + 1 > sizeof buf[i])
            continue;
        b[k++] = old[0];
        strcpy(b + k, kNames[i].name);
        k += strlen(kNames[i].name) + 1;
        strcpy(b + k, adj);
        _countriesTable[kNames[i].country] = b;
    }
}
#endif
''' % '\n'.join(rows)
    if write:
        with open(os.path.join(ROOT, 'src', 'nat_fifa_names.c'), 'w', newline='\n') as f:
            f.write(c_src)

    for c in changed:
        print(c)
    if not write:
        return

    # the fingerprint (world_import.py world_fingerprint's): WORLD.ini and the baked one
    h = hashlib.sha1()
    for sub in ('teams', 'competitions', 'data'):
        folder = os.path.join(WORLD, sub)
        for f in sorted(os.listdir(folder)):
            path = os.path.join(folder, f)
            if os.path.isfile(path):
                h.update(('%s/%s\0' % (sub, f)).encode())
                h.update(open(path, 'rb').read())
    fp = h.hexdigest()[:16]
    ini = os.path.join(WORLD, 'WORLD.ini')
    text = open(ini, encoding='utf-8').read()
    old = re.search(r'fingerprint = (\w+)', text).group(1)
    open(ini, 'w', encoding='utf-8', newline='\n').write(text.replace(old, fp))
    dc = os.path.join(ROOT, 'src', 'world_data.c')
    c = open(dc, encoding='latin-1').read()
    assert c.count('"%s"' % old) == 1, 'the baked fingerprint'
    open(dc, 'w', encoding='latin-1', newline='\n').write(c.replace('"%s"' % old, '"%s"' % fp))
    print('fingerprint %s -> %s (WORLD.ini, src/world_data.c): rebuild the package (make_world_package.sh)'
          % (old, fp))


if __name__ == '__main__':
    main()
