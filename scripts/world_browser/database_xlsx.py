#!/usr/bin/env python3
"""World 2026-27 as xflea's SWOS 96/97 DATABASE workbook: the same four tabs (menu, players, teams,
stats), the same columns, colours and links -- the 96/97 workbook itself is the template, its cells'
styles copied onto the new data.

    python database_xlsx.py --template swos-database-9697.xlsx [--site DIR] [--out FILE]

--site is the world browser's build (build.py, default dist/world-browser): its data/ holds every
team the browser shows, in the order it shows them. Needs openpyxl.

The columns mean what they meant in 96/97, which World 2026-27 makes exact: a player's price IS his
skill total (every outfield player of the world, checked), so TOT = price for everyone -- a
goalkeeper's GK is his price, as the 96/97 sheet derived it "from the player's value" -- and the value
and stars come from TOT through the game's own tables (GetDisplayedPlayerValue: avgTeamValues ->
avgTeamValueBases, teams.c; the same tables app.js uses).
"""
import argparse
import copy
import datetime
import json
import os

import openpyxl

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))

AVG_TEAM_VALUES = [5, 5, 6, 8, 10, 13, 15, 17, 20, 21, 23, 25, 26, 28, 30, 32, 34, 35, 37, 38, 39, 40,
                   41, 42, 43, 44, 45, 47, 48, 49, 51, 53, 54, 56, 57, 58, 59, 61, 62, 63, 65, 66, 67, 68,
                   69, 70, 71, 73, 76, 76]
VALUE_BASES = [0, 5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100, 110, 120,
               130, 140, 150, 160, 170, 180, 190, 200, 225, 250, 275, 300, 350, 400, 450, 500, 550, 600, 650,
               700, 750, 800, 850, 900, 950, 1000, 1100, 1200, 1300, 1400, 1500, 1600, 1700, 1800, 1900,
               2000, 2250, 2500, 2750, 3000, 3500, 4000, 4500, 5000, 6000, 7000, 8000, 9000, 10000, 11000,
               12000, 13000, 14000, 15000, 16000, 17000, 18000, 19000, 20000, 21000, 22000, 23000, 24000,
               25000, 26000, 27000, 28000, 29000, 30000]
POS = ['G', 'RB', 'LB', 'D', 'RW', 'LW', 'M', 'A']


def displayed(tot):
    v = AVG_TEAM_VALUES[tot] if 0 <= tot < len(AVG_TEAM_VALUES) else 1
    return max(1, min(80, v))


def value(tot):
    return VALUE_BASES[displayed(tot)] * 1000


def stars(tot):
    return (((displayed(tot) - 1) >> 3) + 1) / 2


def norm(x):
    return int(x) if isinstance(x, float) and x == int(x) else x


def load_js(path):
    """The JSON in one of the site's scripts: WB.index=<json>; or WB.loaded(<file>,<json>);"""
    s = open(path, encoding='utf-8').read()
    if s.startswith('WB.loaded('):
        return json.loads(s[s.index(',') + 1:s.rindex(')')])
    line = s.split('\n', 1)[0]                          # (index.js: WB.index=...; then WB.xlsx=...;)
    return json.loads(line[line.index('=') + 1:line.rindex(';')])


def read_site(site):
    data = os.path.join(site, 'data')
    index = load_js(os.path.join(data, 'index.js'))
    files = {}

    def recs(file_no):
        if file_no not in files:
            files[file_no] = load_js(os.path.join(data, 'f%s.js' % file_no))
        return files[file_no]

    codes = index['codes']
    teams = []          # (name, league, type, players, country)
    for cont in index['continents']:
        for file_no in cont['countries']:
            c = index['countries'][str(file_no)]
            guest = c['name'] == 'GUEST CLUBS'
            for g in c['groups']:
                for tid in g['ids']:
                    r = recs(file_no)[tid]
                    teams.append({'name': r['n'], 'league': 'GUEST CLUBS (%s)' % cont['name'] if guest else c['name'],
                                  'type': 'CLUB', 'p': r['p'], 'country': None if guest else c['name']})
    for nat in index['nations']:
        for tid in nat['ids']:
            r = recs(nat['file'])[tid]
            teams.append({'name': r['n'], 'league': nat['name'], 'type': 'NATIONAL', 'p': r['p'], 'country': None})

    # A club's country code (for telling two clubs of one name apart, as 96/97's BARCELONA (ESP)/(ECU)):
    # the commonest nationality among its country's clubs.
    tally = {}
    for t in teams:
        if t['country']:
            for p in t['p']:
                tally.setdefault(t['country'], {}).setdefault(p[1], 0)
                tally[t['country']][p[1]] += 1
    ccode = {c: codes[max(v, key=v.get)] if max(v, key=v.get) < len(codes) else c[:3] for c, v in tally.items()}
    count = {}
    for t in teams:
        count[t['name']] = count.get(t['name'], 0) + 1
    for t in teams:
        t['shown'] = t['name']
        if count[t['name']] > 1:
            t['shown'] = '%s (%s)' % (t['name'], ccode.get(t['country'], 'NAT') if t['type'] == 'CLUB' else 'NAT')
    seen = {}
    for t in teams:                          # (still one name for two -- a suffix of the league)
        seen.setdefault(t['shown'], []).append(t)
    for name, ts in seen.items():
        if len(ts) > 1:
            for t in ts:
                t['shown'] = '%s (%s)' % (t['name'], t['league'])
    return index, codes, teams


def player_rows(teams, codes):
    """[no, name, stars, pos, nat, PA..FI, GK, TOT, value, stars, team, league, type, isGK] per player."""
    out = []
    for t in teams:
        for p in t['p']:
            name, nat, shirt, pos, face = p[:5]
            sk = [v & 7 for v in p[5:12]]
            price = p[12]
            gk = pos == 0
            tot = price
            out.append([shirt, name, stars(tot), POS[pos] if 0 <= pos < 8 else '', codes[nat] if 0 <= nat < len(codes) else '',
                        *sk, price if gk else 0, tot, value(tot), stars(tot), t['shown'], t['league'], t['type'], gk])
    return out


def team_rows(teams):
    """A team's 16 (the game's squad; reserves beyond are in the players tab only): skill totals over its
    outfield players and their averages per outfield player, GK over its goalkeepers, TOT over the 16."""
    out = []
    for t in teams:
        squad = t['p'][:16]
        field = [p for p in squad if p[3] != 0]
        keep = [p for p in squad if p[3] == 0]
        row = [t['shown'], t['league'], t['type']]
        for k in range(7):
            s = sum(p[5 + k] & 7 for p in field)
            row += [s, round(s / len(field), 2) if field else 0]
        g = sum(p[12] for p in keep)
        row += [g, round(g / len(keep), 2) if keep else 0]
        tot = sum(p[12] for p in squad)
        row += [tot, round(tot / len(squad), 2) if squad else 0]
        row += [sum(value(p[12]) for p in squad), sum(stars(p[12]) for p in squad)]
        out.append(row)
    out.sort(key=lambda r: (-r[19], -r[21], r[0]))
    return out


def styles_by(ws, first, keyfn):
    """{key: (style, value)} from the template's rows: the first cell seen for each key."""
    got = {}
    wide = ws.max_column                     # (openpyxl counts it over every cell, each time)
    for r in range(first, ws.max_row + 1):
        cells = [ws.cell(r, c) for c in range(1, wide + 1)]
        for c, cell in enumerate(cells, 1):
            k = keyfn(c, cells)
            if k is not None and k not in got:
                got[k] = (copy.copy(cell._style), cell.value)
    return got


def fill_players(ws, rows):
    def key(c, cells):
        st = norm(cells[15].value)
        if not isinstance(st, (int, float)):
            return None
        gk = cells[3].value == 'G'
        if 6 <= c <= 13:
            return (c, gk, norm(cells[c - 1].value))
        if c in (3, 14, 15, 16):
            return (c, gk, st)
        return (c, gk, None)
    tpl = styles_by(ws, 3, key)
    stv = {k[2]: v[1] for k, v in tpl.items() if k[0] == 3}       # the stars' rich text, per stars
    # skills coloured by their value; GK, TOT, value and stars by the stars (96/97's one palette)
    def style(c, gk, kv):
        for g in (gk, not gk):
            if (c, g, kv) in tpl:
                return tpl[(c, g, kv)][0]
        cands = [k for k in tpl if k[0] == c and k[1] == gk and isinstance(k[2], (int, float))]
        if cands:
            return tpl[min(cands, key=lambda k: abs(k[2] - kv))][0]
        return tpl[(c, gk, None)][0]

    for r, row in enumerate(rows, 3):
        gk = row[-1]
        st = row[2]
        for c, v in enumerate(row[:-1], 1):
            cell = ws.cell(r, c)
            if c == 3:
                v = copy.deepcopy(stv[st])
                cell._style = copy.copy(style(3, gk, st))
            elif 6 <= c <= 12:
                cell._style = copy.copy(style(c, gk, v))
            elif c == 13:                        # (a keeper's GK: the colour of his stars, as TOT's)
                cell._style = copy.copy(style(14, gk, st) if gk else style(13, gk, 0))
            elif c in (14, 15, 16):
                cell._style = copy.copy(style(c, gk, st))
            else:
                cell._style = copy.copy(style(c, gk, None))
            cell.value = v
    last = 2 + len(rows)
    wide = ws.max_column
    for r in range(last + 1, ws.max_row + 1):
        for c in range(1, wide + 1):
            ws.cell(r, c).value = None
    ws.auto_filter.ref = 'D2:S%d' % last


def fill_teams(ws, rows):
    tpl = styles_by(ws, 3, lambda c, cells: (c, cells[2].value))
    for r, row in enumerate(rows, 3):
        for c, v in enumerate(row, 1):
            cell = ws.cell(r, c)
            k = (c, row[2])
            cell._style = copy.copy((tpl.get(k) or tpl[(c, 'CLUB')])[0])
            cell.value = v
    last = 2 + len(rows)
    wide = ws.max_column
    for r in range(last + 1, ws.max_row + 1):
        for c in range(1, wide + 1):
            ws.cell(r, c).value = None
    ws.auto_filter.ref = 'B2:W%d' % last


def fill_stats(ws, prows):
    club, nat = {}, {}
    for p in prows:
        d = nat if p[18] == 'NATIONAL' else club
        d[p[13]] = d.get(p[13], 0) + 1
    total = len(prows)
    for c0 in (1, 10):                              # the two blocks: TOT in A or J, counts in E-H or N-Q
        run = [0, 0]
        for r in range(3, ws.max_row + 1):
            lab = ws.cell(r, c0).value
            if isinstance(lab, (int, float)):
                t = int(lab)
                a, b = club.get(t, 0), nat.get(t, 0)
                run[0] += a
                run[1] += b
                for k, v in enumerate((a, b, a + b, round((a + b) / total, 4))):
                    ws.cell(r, c0 + 4 + k).value = v
            elif lab == 'SUB-TOTAL':
                for k, v in enumerate((run[0], run[1], sum(run), sum(run) / total)):
                    ws.cell(r, c0 + 4 + k).value = v
                run = [0, 0]
            elif lab == 'GRAND TOTAL':
                a, b = sum(club.values()), sum(nat.values())
                for k, v in enumerate((a, b, a + b, 1)):
                    ws.cell(r, c0 + 4 + k).value = v
    over = [t for t in list(club) + list(nat) if t > 49]
    if over:
        raise SystemExit('stats: TOT %s past the template\'s rows' % over)


def fill_menu(ws, version, example):
    today = datetime.date.today().isoformat()
    for row in ws.iter_rows():
        for cell in row:
            v = cell.value
            if not isinstance(v, str):
                continue
            new = {
                'SWOS 96/97 DATABASE': 'SWOS WORLD 26/27 DATABASE',
                'original database by Whiteulver': 'World 2026-27 of the SWOS 96/97 Mod',
                'http://database.swoes.info/': 'https://github.com/aminta/swos-9697-mod',
                'v.1.1 (updated 2017-03-18)': 'data version %s (made %s)' % (version, today),
                'by xflea': "in xflea's SWOS 96/97 database layout",
                'database by GazChap': 'updated for SWOS United by Playaveli',
                'http://swos.gazchap.com/': 'https://github.com/SWOS-United',
                'xflea@poczta.onet.pl': None,
                "some teams names are altered just to make a difference in the database (eg. BARCELONA (ESP) and (ECU))":
                    'some teams names are altered just to make a difference in the database (eg. %s)' % example,
                'skills team averages are calculated for 14 players except for goalkeeping which is calculated for 2 players':
                    "team totals are for the team's 16 (the match squad): skills per outfield player, goalkeeping per "
                    'goalkeeper; the reserves beyond 16 are in the players section only',
                'differences in total value for some teams is caused by 15M players (eg. AC Milan - 2 players)':
                    "a player's value is the game's: his price, which in World 26/27 is his skill total",
                'thanks to Whiteulver for his database - the data in this elaboration are exported from it':
                    "thanks to xflea for the SWOS 96/97 database - this one is made in its layout",
            }.get(v, v)
            if new != v:
                cell.value = new
                if v in ('http://database.swoes.info/', 'http://swos.gazchap.com/'):
                    cell.hyperlink = new
                    cell.hyperlink.location = None
                if new is None:
                    cell.hyperlink = None


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--template', required=True, help="xflea's swos-database-9697.xlsx")
    ap.add_argument('--site', default=os.path.join(ROOT, 'dist', 'world-browser'))
    ap.add_argument('--out', default=os.path.join(ROOT, 'dist', 'swos-database-2627.xlsx'))
    a = ap.parse_args()

    index, codes, teams = read_site(a.site)
    prows = player_rows(teams, codes)
    trows = team_rows(teams)
    dup = next((t['shown'] for t in teams if t['shown'] != t['name']), 'none')
    wb = openpyxl.load_workbook(a.template, rich_text=True)
    fill_menu(wb['menu'], index['version'], dup)
    fill_players(wb['players'], prows)
    fill_teams(wb['teams'], trows)
    fill_stats(wb['stats'], prows)
    wb.properties.title = 'SWOS WORLD 26/27 DATABASE'
    wb.save(a.out)
    print('%s: %d players, %d teams' % (a.out, len(prows), len(trows)))


if __name__ == '__main__':
    main()
