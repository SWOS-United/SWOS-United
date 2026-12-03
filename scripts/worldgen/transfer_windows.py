#!/usr/bin/env python3
"""transfer_windows.py -- World 2026-27's transfer windows (the owner, 2026-11-30): FIFA's registration
periods for men's professional football, each country's two, baked for the career (src/transfer_window.c
reads them; both targets).

    python3 -I scripts/worldgen/transfer_windows.py [FIFA.csv]   # writes src/transfer_window_data.c

The CSV is FIFA's "Transfer seasons" export (';'-separated: association, category, season, its
start and end, registration period 1 start/end, period 2 start/end); without an argument the copy
kept in scripts/worldgen/data/transfer_windows_2026.csv (its men's professional rows) is read, and
with one that copy is written again. A world country is matched by its team file's name (NAMES maps
the ones FIFA spells otherwise); one FIFA has no row for gets the windows of its league's calendar
(DEFAULTS: a spring-to-autumn league January to March and July, an autumn-to-spring one July to
1 September and January); Transfermarkt's dates where the owner chose them (TRANSFERMARKT). Dates
are month and day: the game puts them in its season's calendar.
"""
import csv
import glob
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
WORLD = os.path.join(REPO, 'bin', 'data_json', 'worlds', '2627')
KEPT = os.path.join(HERE, 'data', 'transfer_windows_2026.csv')
OUT = os.path.join(REPO, 'src', 'transfer_window_data.c')
CAT = "Men's professional"

NAMES = {                                   # team file -> FIFA's association
    'HOLLAND': 'Netherlands', 'TURKEY': 'Türkiye', 'CZECH_REPUBLIC': 'Czechia',
    'SOUTH_KOREA': 'Korea Republic', 'U_A_E': 'United Arab Emirates', 'IRAN': 'IR Iran',
    'YUGOSLAVIA': 'Serbia', 'CHINA': 'China PR', 'TAIWAN': 'Chinese Taipei',
    'BOSNIA_HERZ': 'Bosnia and Herzegovina', 'N_MACEDONIA': 'North Macedonia', 'SURINAM': 'Suriname',
}
SPRING = ((1, 1), (3, 31), (7, 1), (7, 31))     # a spring-to-autumn league
AUTUMN = ((7, 1), (9, 1), (1, 1), (2, 1))       # an autumn-to-spring one
DEFAULTS = {                                # no FIFA row (the owner: windows that fit the calendar)
    'ICELAND': SPRING, 'FAROE_ISLANDS': SPRING, 'LITHUANIA': SPRING, 'REPUBLIC_IRELAND': SPRING,
    'KOSOVO': AUTUMN,
}
# Transfermarkt's dates (its "Winter transfer window" overview, 2026-11-30) where the owner chose them
# over FIFA's or FIFA has no row (the owner, 2026-11-30): team file -> {window (1, 2): (start, end)}
TRANSFERMARKT = {
    'RUSSIA': {1: ((7, 18), (9, 10))}, 'BULGARIA': {1: ((7, 24), (9, 8))},
    'AUSTRIA': {1: ((6, 30), (9, 3))}, 'PORTUGAL': {1: ((6, 30), (9, 4))},
    'GUATEMALA': {1: ((6, 30), (9, 3))}, 'HONDURAS': {1: ((6, 30), (8, 11))},
    'YUGOSLAVIA': {1: ((6, 30), (9, 18))}, 'PANAMA': {2: ((7, 1), (9, 3))},
    'CHILE': {2: ((6, 15), (8, 14))}, 'SPAIN': {2: ((1, 1), (2, 2))},
    'NORTHERN_IRELAND': {2: ((12, 31), (1, 31))},
    'REPUBLIC_IRELAND': {1: ((12, 31), (2, 1))},     # (no FIFA row: the other window by the calendar)
    'ICELAND': {2: ((7, 15), (8, 12))}, 'LITHUANIA': {2: ((6, 15), (7, 15))},
    'FAROE_ISLANDS': {2: ((6, 14), (7, 14))},
}
SKIP = ('EUROPE', 'AFRICA', 'ASIA', 'SOUTH_AMERICA', 'NORTH_AMERICA', 'OCEANIA')


def md(s):
    y, m, d = s.split('-')
    return int(m), int(d)


def main():
    src = sys.argv[1] if len(sys.argv) > 1 else KEPT
    with open(src, encoding='utf-8-sig') as f:
        rows = [r for r in csv.DictReader(f, delimiter=';') if r['Category'] == CAT]
    if src != KEPT:
        with open(KEPT, 'w', encoding='utf-8', newline='') as f:
            w = csv.DictWriter(f, fieldnames=list(rows[0].keys()), delimiter=';')
            w.writeheader()
            w.writerows(rows)
    fifa = {r['Member associations'].upper(): r for r in rows}
    out, missing = [], []
    for path in sorted(glob.glob(os.path.join(WORLD, 'teams', '*.json'))):
        name = os.path.basename(path)[:-5]
        if name.endswith('_POOL') or name in SKIP or name.startswith('GUESTS_'):
            continue
        d = json.loads(open(path, 'rb').read().decode('latin-1'))
        if d.get('type') != 'team' or not d.get('teams'):
            continue
        country = d['teams'][0]['team']['country_number']
        key = NAMES.get(name, name.replace('_', ' ')).upper()
        r = fifa.get(key)
        if r:
            w = (md(r['Registration period 1 start']), md(r['Registration period 1 end']),
                 md(r['Registration period 2 start']), md(r['Registration period 2 end']))
            how = 'FIFA'
        elif name in DEFAULTS:
            w, how = DEFAULTS[name], 'its calendar'
        else:
            missing.append(name)
            continue
        if name in TRANSFERMARKT:
            w = list(w)
            for k, (a, b) in TRANSFERMARKT[name].items():
                w[2 * (k - 1)], w[2 * (k - 1) + 1] = a, b
            w = tuple(w)
            how += ', Transfermarkt'
        out.append((country, name, w, how))
    if missing:
        sys.exit('transfer_windows: no windows for %s (add to NAMES or DEFAULTS)' % ', '.join(missing))
    lines = ['    { %3d, %2d, %2d, %2d, %2d, %2d, %2d, %2d, %2d },   /* %s (%s) */'
             % (c, w[0][0], w[0][1], w[1][0], w[1][1], w[2][0], w[2][1], w[3][0], w[3][1], n, how)
             for c, n, w, how in sorted(out)]
    body = """/* transfer_window_data.c -- generated by scripts/worldgen/transfer_windows.py: do not edit.
 * World 2026-27's transfer windows (FIFA's registration periods, men's professional): a country's
 * team file number, then window 1's start and end and window 2's, each month and day. */
#include "transfer_window.h"

#if SWOS_WORLDS
const TransferWindowRow g_transferWindows[] = {
%s
};
const int32_t g_transferWindowsCount = (int32_t)(sizeof g_transferWindows / sizeof g_transferWindows[0]);
#else
const TransferWindowRow g_transferWindows[1];
const int32_t g_transferWindowsCount = 0;
#endif
""" % '\n'.join(lines)
    with open(OUT, 'w', encoding='utf-8') as f:
        f.write(body)
    print('transfer_windows: %d countries (%d by their calendar, %d with Transfermarkt\'s dates) -> %s'
          % (len(out), sum(1 for o in out if o[3].startswith('its calendar')),
             sum(1 for o in out if 'Transfermarkt' in o[3]), os.path.relpath(OUT, REPO)))


if __name__ == '__main__':
    main()
