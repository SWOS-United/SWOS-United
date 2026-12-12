#!/usr/bin/env python3
"""World 2026-27 database browser: a static web site of every club and national team.

    scripts/world_browser/build.py [--world DIR] [--out DIR] [--art JSON] [--game EXE]

Reads the installed world (bin/data_json/worlds/2627, the package's data: NEVER committed -- its
squads are its authors') and this tree's src/world_data.c (the continents' countries, the leagues'
division names), and writes the site to --out (default dist/world-browser): the page, script and
style from this folder, Redhair's two backdrops and the logo from the tree, and the
data as one small index plus one script per team file, loaded as the browser asks (plain <script>
tags, so the site also runs from a folder on disk, file://, with no server). The game's own menu art --
the kit sprites, kit colours, palette, face icons and the menus' two fonts -- comes from the game
(--art, a SWOS_DUMP_KITS dump; else --game is run once to write one). The fonts become two colour
TrueType fonts (pixfont.py), so the site's text is the game's glyphs, shadow and all.

What it shows is what the game shows: the line-up order (player_numbers), the squad beyond 16
(extra_players), skills 0-7 (the low three bits, as FormTopSkillsString reads them), the three best
skills (FormTopSkillsString's tables, play_match_menu.c / player_data.c), the value and its stars
(GetDisplayedPlayerValue's table path, teams.c: avgTeamValues -> avgTeamValueBases) and the pitch
names (SetPlayerSurnamesOnSidePitch's _sidePitchPositions tables) -- those tables are in app.js.
"""
import argparse
import pixfont
import glob
import json
import os
import re
import shutil
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
XLSX = 'swos-database-2627.xlsx'
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))

# The regions' team files (world_data.c kWorld2627_regionNN) and the names the game gives them.
CONTINENTS = [(80, 'EUROPE'), (83, 'NORTH AMERICA'), (82, 'SOUTH AMERICA'), (81, 'AFRICA'),
              (84, 'ASIA'), (85, 'OCEANIA')]
# A confederation's guest clubs (clubs of countries without a league of their own, for its cups).
GUESTS = {81: 'GUESTS_CAF', 83: 'GUESTS_CONCACAF', 84: 'GUESTS_AFC', 85: 'GUESTS_OFC'}


def c_strings(text):
    """Every `char NAME[] = "..."` in a C source: {NAME: value}."""
    out = {}
    for m in re.finditer(r'char\s+(\w+)\[\]\s*=\s*((?:"(?:[^"\\]|\\.)*"\s*)+);', text):
        parts = re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(2))
        out[m.group(1)] = ''.join(parts)
    return out


def parse_world_data(path, strings_path):
    src = open(path, encoding='utf-8', errors='replace').read()
    names = c_strings(src)
    names.update(c_strings(open(strings_path, encoding='utf-8', errors='replace').read()))

    regions = {}
    for m in re.finditer(r'kWorld2627_region(\d+)\[\]\s*=\s*\{([^}]*)\}', src):
        regions[int(m.group(1))] = [int(x) for x in m.group(2).split(',') if x.strip() and int(x) != 255]

    leagues = {}
    pat = re.compile(r'static CompetitionLeague kWorld2627_(\w+) = \{\s*\{ \{ (\d+), \d+, (\d+),.*?\},'
                     r'\s*\{(.*?)\},\s*\d+,\s*\{(.*?)\}\s*\};', re.S)
    for m in pat.finditer(src):
        _, _, file_no, divs, labels = m.groups()
        sizes = [int(d.split(',')[0]) for d in re.findall(r'\{\s*([^{}]*)\}', divs)]
        labels = [x.strip() for x in labels.split(',') if x.strip()]
        long_names = []
        for i in range(len(sizes)):
            sym = labels[2 * i] if 2 * i < len(labels) else ''
            long_names.append(names.get(sym, '').strip() or 'DIVISION %d' % (i + 1))
        leagues[int(file_no)] = long_names

    # The nationalities' three-letter codes, and the world's changes to them.
    bulk = open(os.path.join(ROOT, 'src', 'swos_data_bulk_imports.c'), encoding='utf-8').read()
    m = re.search(r'_shortCountryNames\[NATIONALITY_CODES \* 3\]\s*=\s*((?:"[^"]*"\s*)+);', bulk)
    codes = ''.join(re.findall(r'"([^"]*)"', m.group(1)))
    codes = [codes[i:i + 3] for i in range(0, len(codes), 3)]
    for m in re.finditer(r"_shortCountryNames\[(\d+) \* 3\] = '(.)'; _shortCountryNames\[\d+ \* 3 \+ 1\] = '(.)';"
                         r" _shortCountryNames\[\d+ \* 3 \+ 2\] = '(.)';", src):
        codes[int(m.group(1))] = m.group(2) + m.group(3) + m.group(4)
    # The countries the world names itself (YUGOSLAVIA.json is SERBIA's), as the game shows them.
    own = {int(n): name for n, name in
           re.findall(r'kWorld2627_country(\d+)\[\]\s*=\s*"\\000"\s*"([^"]*)"', src)}
    return regions, leagues, codes, own


def skill(v):
    return int(v) & 7


def player_row(p):
    return [p['player_name'], p['nationality'], p['shirt_number'], p['position'], p['face'],
            skill(p['passing']), skill(p['velocity']), skill(p['heading']), skill(p['tackling']),
            skill(p['control']), skill(p['speed']), skill(p['finishing']), p['price']]


def team_record(t):
    tm = t['team']
    players = t['players']
    order = tm.get('player_numbers') or list(range(len(players)))
    squad = [player_row(players[i]) for i in order if i < len(players)]
    seen = set(i for i in order if i < len(players))
    squad += [player_row(p) for i, p in enumerate(players) if i not in seen]
    squad += [player_row(p) for p in t.get('extra_players', [])]
    def kit(side):
        # a part's colour byte as the game keeps it: the base colour low, its variant high (kit_sheet.py)
        def c(part):
            return (tm.get('%s_%s_color' % (side, part), 0) & 0x0F) | (tm.get('%s_%s_variant' % (side, part), 0) << 4)
        return [tm.get('%s_shirt_type' % side, 0), c('stripes'), c('basic'), c('shorts'), c('socks')]
    return {'n': tm['team_name'], 'co': tm.get('coach_name', ''), 'tc': tm.get('tactics', 0),
            'lg': tm.get('league', 0), 'kits': [kit('primary'), kit('secondary')], 'p': squad}


def game_art(path, game):
    """The game's menu art (src/kit_art.c's SWOS_DUMP_KITS): the kit sprites and the tables that colour
    them, the kit colours, the menu palette, the squad screens' face icons and a player's stars. Without a dump, the
    game is run once to write it (headless, a throwaway HOME)."""
    import subprocess
    import tempfile
    tmp = None
    if not path:
        if not game or not os.path.exists(game):
            return None
        tmp = tempfile.mkdtemp(prefix='wb-art-')
        path = os.path.join(tmp, 'kitart.json')
        env = dict(os.environ, SWOS_DUMP_KITS=path, SWOS_SKIP_INTRO='1', HOME=tmp, SDL_AUDIODRIVER='dummy', SDL_VIDEODRIVER='offscreen')
        try:
            subprocess.run([os.path.abspath(game), '--world=2627', '--no-intro', '--no-load-pause'], cwd=os.path.dirname(os.path.abspath(game)),
                           env=env, timeout=180, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        except subprocess.TimeoutExpired:
            pass                                # (the dump is written before the game ends)
    try:
        d = json.load(open(path))
    except (OSError, ValueError):
        d = None
    if tmp:
        shutil.rmtree(tmp, ignore_errors=True)
    if not d:
        return None
    if 'stars' not in d['sprites'] or 'fonts' not in d:
        sys.exit('%s has no stars or fonts: a game built before the world browser wrote it' % path)

    def hx(v):
        r, g, b = (v >> 8) & 15, (v >> 4) & 15, v & 15
        return '#%02x%02x%02x' % (r * 17, g * 17, b * 17)
    return {'pal': [hx(v) for v in d['palette']],
            'kitcol': {b: hx(v[1]) for b, v in d['kit_colours'].items()},
            'index': d['shirts_index'], 'types': d['shirt_types'],
            'shirt': d['sprites']['shirt'], 'shorts': d['sprites']['shorts'], 'socks': d['sprites']['socks'],
            'faces': d['sprites']['faces'], 'stars': d['sprites']['stars'], 'fonts': d['fonts'], 'shadow': d['palette'][8]}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--world', default=os.path.join(ROOT, 'bin', 'data_json', 'worlds', '2627'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'dist', 'world-browser'))
    ap.add_argument('--art', help="the game's SWOS_DUMP_KITS json (default: run --game to write it)")
    ap.add_argument('--game', default=os.path.join(ROOT, 'bin', 'SWOS.x86_64'))
    ap.add_argument('--xlsx', default=os.path.join(ROOT, 'dist', XLSX),
                    help="the workbook database_xlsx.py wrote: copied beside the page, the home page's DOWNLOAD EXCEL")
    a = ap.parse_args()

    teams_dir = os.path.join(a.world, 'teams')
    if not os.path.isdir(teams_dir):
        sys.exit('no world data in %s (install the World 2026-27 package, or --world)' % a.world)
    ini = open(os.path.join(a.world, 'WORLD.ini')).read()
    version = (re.search(r'^version\s*=\s*(.+)$', ini, re.M) or [None, ''])[1].strip()

    regions, leagues, codes, own = parse_world_data(os.path.join(ROOT, 'src', 'world_data.c'),
                                                    os.path.join(ROOT, 'src', 'strings_data.c'))

    files = {}
    for f in glob.glob(os.path.join(teams_dir, '*.json')):
        d = json.load(open(f, encoding='utf-8'))
        files[d['country']] = (os.path.splitext(os.path.basename(f))[0], d)

    ranking = {}
    rpath = os.path.join(a.world, 'competitions', 'national_ranking.json')
    if os.path.exists(rpath):
        for r in json.load(open(rpath))['teams']:
            ranking['%d-%d' % (r['country'], r['ordinal'])] = [r['rank'], r['code']]

    out = a.out
    os.makedirs(os.path.join(out, 'data'), exist_ok=True)
    os.makedirs(os.path.join(out, 'img'), exist_ok=True)
    os.makedirs(os.path.join(out, 'fonts'), exist_ok=True)
    for name in ('index.html', 'app.js', 'style.css'):
        shutil.copy(os.path.join(HERE, name), os.path.join(out, name))
    shutil.copy(os.path.join(ROOT, 'bin', 'data', 'backgrounds', 'amiga.png'), os.path.join(out, 'img', 'bg-purple.png'))
    shutil.copy(os.path.join(ROOT, 'bin', 'data', 'backgrounds', 'pc.png'), os.path.join(out, 'img', 'bg-blue.png'))
    shutil.copy(os.path.join(ROOT, 'bin', 'mods', 'menus2020', 'grafs_united', 'logo_hd.png'), os.path.join(out, 'img', 'logo.png'))
    # The workbook (database_xlsx.py, made from this site's data): offered for download when it is there.
    xlsx = None
    if a.xlsx and os.path.exists(a.xlsx):
        if os.path.abspath(a.xlsx) != os.path.abspath(os.path.join(out, XLSX)):
            shutil.copy(a.xlsx, os.path.join(out, XLSX))
        xlsx = XLSX
    elif os.path.exists(os.path.join(out, XLSX)):
        xlsx = XLSX
    else:
        print('note: no %s (--xlsx): the site has no DOWNLOAD EXCEL' % XLSX)
    for fn in ('SWOS.ttf', 'SWOS2.ttf'):          # (the TrueType copies an earlier build used)
        if os.path.exists(os.path.join(out, 'fonts', fn)):
            os.remove(os.path.join(out, 'fonts', fn))

    art = game_art(a.art, a.game)
    if not art:
        print("warning: no game art (--art / --game): no kits, faces drawn plainly, a plain font")
    else:
        sh = art.pop('shadow')
        rgb = tuple(((sh >> k) & 15) * 17 for k in (8, 4, 0))
        for key, fam in (('small', 'SWOS Small'), ('big', 'SWOS Big')):
            with open(os.path.join(out, 'fonts', 'swos-%s.ttf' % key), 'wb') as fh:
                fh.write(pixfont.build(art['fonts'][key], fam, rgb))
        del art['fonts']
    with open(os.path.join(out, 'data', 'art.js'), 'w', encoding='utf-8') as fh:
        fh.write('WB.art=%s;\n' % json.dumps(art, separators=(',', ':')))

    def country_name(file_no):
        name = own.get(file_no) or files[file_no][1].get('country_name') or files[file_no][0]
        return name.replace('_', ' ')

    def write_file(file_no):
        base, d = files[file_no]
        recs = {}
        for t in d['teams']:
            recs['%d-%d' % (file_no, t['team']['team_ordinal'])] = team_record(t)
        with open(os.path.join(out, 'data', 'f%d.js' % file_no), 'w', encoding='utf-8') as fh:
            fh.write('WB.loaded(%d,%s);\n' % (file_no, json.dumps(recs, separators=(',', ':'))))
        return d['teams']

    index = {'version': version, 'codes': codes, 'continents': [], 'countries': {}, 'nations': [], 'rank': ranking}
    nteams = nplayers = 0
    for region, cname in CONTINENTS:
        entry = {'name': cname, 'countries': []}
        for file_no in regions.get(region, []):
            if file_no not in files:
                continue
            teams = write_file(file_no)
            divnames = leagues.get(file_no, [])
            groups = []
            for i, dn in enumerate(divnames):
                ids = ['%d-%d' % (file_no, t['team']['team_ordinal']) for t in teams if t['team']['league'] == i]
                names = [t['team']['team_name'] for t in teams if t['team']['league'] == i]
                if ids:
                    groups.append({'name': dn, 'ids': ids, 'names': names})
            rest = [t for t in teams if t['team']['league'] >= len(divnames)]
            if rest:
                groups.append({'name': 'OTHER CLUBS', 'ids': ['%d-%d' % (file_no, t['team']['team_ordinal']) for t in rest],
                               'names': [t['team']['team_name'] for t in rest]})
            index['countries'][file_no] = {'name': country_name(file_no), 'groups': groups}
            entry['countries'].append(file_no)
            nteams += len(teams)
            nplayers += sum(len(t['players']) + len(t.get('extra_players', [])) for t in teams)
        gname = GUESTS.get(region)
        gfile = next((k for k, v in files.items() if v[0] == gname), None) if gname else None
        if gfile is not None:
            teams = write_file(gfile)
            index['countries'][gfile] = {'name': 'GUEST CLUBS', 'groups': [{
                'name': 'GUEST CLUBS', 'ids': ['%d-%d' % (gfile, t['team']['team_ordinal']) for t in teams],
                'names': [t['team']['team_name'] for t in teams]}]}
            entry['countries'].append(gfile)
            nteams += len(teams)
        index['continents'].append(entry)

        if region in files:
            teams = write_file(region)
            index['nations'].append({'name': cname, 'file': region,
                                     'ids': ['%d-%d' % (region, t['team']['team_ordinal']) for t in teams],
                                     'names': [t['team']['team_name'] for t in teams]})
            nteams += len(teams)

    with open(os.path.join(out, 'data', 'index.js'), 'w', encoding='utf-8') as fh:
        fh.write('WB.index=%s;\nWB.xlsx=%s;\n' % (json.dumps(index, separators=(',', ':')), json.dumps(xlsx)))

    # The search's index: every player of every team above, with his team and its league.
    leagues_list, league_at, teams_list, rows = [], {}, [], []

    def add_team(tid, rec, league):
        if league not in league_at:
            league_at[league] = len(leagues_list)
            leagues_list.append(league)
        ti = len(teams_list)
        teams_list.append([tid, rec['n'], league_at[league]])
        for p in rec['p']:
            rows.append([p[0], ti, p[3], p[1]] + p[5:12] + [p[12]])

    def records(file_no):
        base, d = files[file_no]
        return {'%d-%d' % (file_no, t['team']['team_ordinal']): t for t in d['teams']}

    for cont in index['continents']:
        for file_no in cont['countries']:
            c = index['countries'][file_no]
            recs = records(file_no)
            for g in c['groups']:
                league = c['name'] if c['name'] == 'GUEST CLUBS' else '%s - %s' % (c['name'], g['name'])
                if c['name'] == 'GUEST CLUBS':
                    league = 'GUEST CLUBS (%s)' % cont['name']
                for tid in g['ids']:
                    add_team(tid, team_record(recs[tid]), league)
    for nat in index['nations']:
        recs = records(nat['file'])
        for tid in nat['ids']:
            add_team(tid, team_record(recs[tid]), 'NATIONAL TEAMS - %s' % nat['name'])
    with open(os.path.join(out, 'data', 'players.js'), 'w', encoding='utf-8') as fh:
        fh.write('WB.players=%s;\n' % json.dumps({'leagues': leagues_list, 'teams': teams_list, 'rows': rows},
                                                  separators=(',', ':')))
    print('world browser: %d teams (%d club players) -> %s' % (nteams, nplayers, out))


if __name__ == '__main__':
    main()
