#!/usr/bin/env python3
"""worldgen/test_tmpages.py -- the saved-page parser's tests (docs/WORLD_DATAGEN.md).

Two sets:
  tests/worldgen/tm_*.html   our own small pages in Transfermarkt's markup with INVENTED players
                             (committed): every field of a detailed squad (English and German, a
                             browser "saved from url" mark, absolute and relative links), a staff
                             page with an assistant and a youth coach before the manager, a table.
  --wayback DIR              real pages: Wayback Machine copies of transfermarkt.com (fetched by
                             fetch.py from web.archive.org, never from Transfermarkt; kept in the
                             ignored cache, not in git: they are Transfermarkt's pages). Checks that
                             every page is recognised and how many players have each field.

    python3 -I scripts/worldgen/test_tmpages.py [--wayback bin/data_json/worldgen-cache/tm-pages-wayback]
"""
import argparse
import os
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import tmpages                                          # noqa: E402

FIX = os.path.join(os.path.dirname(os.path.dirname(HERE)), 'tests', 'worldgen')
FAILS = []


def check(what, got, want):
    if got != want:
        FAILS.append(f'{what}: {got!r} != {want!r}')


def synthetic():
    for lang in ('en', 'de'):
        pg = tmpages.parse(os.path.join(FIX, f'tm_squad_{lang}.html'))
        check(f'{lang} kind', (pg['kind'], pg['id'], pg['season'], pg['host']),
              ('squad', '900000', '2026', 'com' if lang == 'en' else 'de'))
        ps = pg['players']
        check(f'{lang} players', len(ps), 3)
        k, b, c = ps
        check(f'{lang} keeper', (k['player_id'], k['name'], k['position'], k['number'], k['birth'], k['age'],
                                 k['height'], k['foot'], k['joined'], k['contract'], k['value'], k['signed_from']),
              ('900001', 'Aldo Keeperson', 'Goalkeeper', 1, '1995-09-15', 31, 191, 'right', '2024-07-01',
               '2028-06-30', 30000000, 'Example Town'))
        check(f'{lang} back', (b['position'], b['value'], b['foot'], b['captain'], [i for _, i in b['nat']]),
              ('Centre-Back', 800000, 'left', True, ['50', '31']))
        check(f'{lang} striker', (c['position'], c['number'], c['value'], c['height'], c['contract'],
                                  bool(c['injury'])), ('Centre-Forward', None, None, None, None, True))
    en = tmpages.parse(os.path.join(FIX, 'tm_squad_en.html'))
    check('en nationality names', en['players'][1]['nat'], [('France', '50'), ('Cameroon', '31')])
    st = tmpages.parse(os.path.join(FIX, 'tm_staff_en.html'))
    check('staff', (st['kind'], st['id'], st['coach'], len(st['staff'])), ('staff', '900000', 'Manu Manager', 3))
    tb = tmpages.parse(os.path.join(FIX, 'tm_table_en.html'))
    check('table', (tb['kind'], tb['id'], tb['season'], [(r['place'], r['club_id'], r['points']) for r in tb['table']]),
          ('table', 'XX1', '2025', [(1, '900000', 10), (2, '900100', 6), (3, '900101', 1)]))
    check('table row', {k: tb['table'][0][k] for k in ('played', 'won', 'drawn', 'lost', 'goals_for', 'goals_against')},
          dict(played=4, won=3, drawn=1, lost=0, goals_for=9, goals_against=2))
    # the club page's last line-up ("Most recent formation"), and the same page saved before it loaded
    cl = tmpages.parse(os.path.join(FIX, 'tm_club_en.html'))
    ff = cl.get('formation') or {}
    check('formation', {k: ff.get(k) for k in ('loaded', 'formation', 'competition_id', 'matchday', 'date', 'match_id',
                                               'score', 'home', 'opponent_id', 'coach')},
          dict(loaded=True, formation='4-3-3 Attacking', competition_id='XX1', matchday=12, date='2026-10-03',
               match_id='9000001', score='2:1', home=False, opponent_id='900100', coach='Manu Manager'))
    xi = ff.get('xi') or []
    check('formation xi', [(p['player_id'], p['number'], p['top'], p['left']) for p in xi][:2],
          [('900001', 1, 80.0, 40.0), ('900002', 4, 63.0, 28.0)])
    check('formation xi count', len(xi), 11)
    s = xi[-1] if xi else {}
    check('formation striker', (s.get('player_id'), s.get('captain'), s.get('yellow'), s.get('subbed_off')),
          ('900003', True, True, True))
    check('formation bench', [(p['player_id'], p['number'], p['position'], p['subbed_on']) for p in ff.get('subs', ())],
          [('900012', 12, 'GK', False), ('900013', 14, 'CM', True)])
    check('formation coach not staff', cl.get('staff'), None)
    un = tmpages.parse(os.path.join(FIX, 'tm_club_unloaded_en.html'))
    check('formation not loaded', (un['kind'], un.get('formation')), ('club', {'loaded': False}))
    # drawn, but the site has no line-up for that match: loaded, no formation (saving again gives the same)
    html = open(os.path.join(FIX, 'tm_club_en.html'), encoding='utf-8').read()
    html = html.replace('Starting Line-up: 4-3-3 Attacking', '')
    with tempfile.TemporaryDirectory() as tmp:
        p = os.path.join(tmp, 'club.html')
        with open(p, 'w', encoding='utf-8') as f:
            f.write(html)
        nl = tmpages.parse(p).get('formation') or {}
    check('formation no line-up', {k: nl.get(k) for k in ('loaded', 'formation', 'competition_id', 'date', 'coach')},
          dict(loaded=True, formation=None, competition_id='XX1', date='2026-10-03', coach='Manu Manager'))
    # the folder view: the German page's countries named through the English page's flag ids
    pg = tmpages.parse(os.path.join(FIX, 'tm_club_en.html'))
    check('club stadium', (pg['stadium'], pg['seats']), ('Example Park', 12345))
    pg = tmpages.parse(os.path.join(FIX, 'tm_squad_en.html'))
    check('squad photos', [p['photo'] for p in pg['players']],
          ['https://img.a.transfermarkt.technology/portrait/medium/900001-1.jpg?lm=1', None, None])
    pages = tmpages.Pages(FIX, 2026)
    check('folder squads', sorted(pages.squads), ['900000', '900200'])
    check('folder formation', (sorted(pages.formations), pages.formations.get('900200', {}).get('formation')),
          (['900200'], '4-3-3 Attacking'))
    check('folder coach', pages.coaches.get('900000'), 'Manu Manager')
    pages.country['50'] = 'France'
    de = tmpages.parse(os.path.join(FIX, 'tm_squad_de.html'))
    check('de names via ids', pages.nat_names(de['players'][1])[0], 'France')
    rec = pages.records('900000')
    check('record', {k: rec[1][k] for k in ('player_id', 'sub_position', 'position', 'country_of_citizenship',
                                             'second_citizenship', 'height_in_cm', 'market_value_in_eur')},
          dict(player_id='900002', sub_position='Centre-Back', position='Defender', country_of_citizenship='France',
               second_citizenship='Cameroon', height_in_cm='193', market_value_in_eur='800000'))
    check('keeper record', (rec[0]['sub_position'], rec[0]['position']), ('Goalkeeper', 'Goalkeeper'))
    for s, want in (('€1.34bn', 1340000000), ('€500k', 500000), ('€30.00m', 30000000), ('30,00 Mio. €', 30000000),
                    ('800 Tsd. €', 800000), ('-', None), ('£2.5m', 2500000)):
        check(f'value {s}', tmpages.read_value(s), want)
    for s, want in (('15/09/1995 (30)', '1995-09-15'), ('15.09.1995', '1995-09-15'), ('Sep 15, 1995', '1995-09-15'),
                    ('15. Sep. 1995', '1995-09-15'), ('Last update: Oct 2, 2026', '2026-10-02')):
        check(f'date {s}', tmpages.read_date(s), want)


def extracted():
    """extract: a copy of the fixtures, each page's data beside it and the HTML gone, reads the same."""
    import json, shutil, tempfile
    tmp = tempfile.mkdtemp()
    try:
        for fn in os.listdir(FIX):
            if fn.endswith('.html'):
                shutil.copy2(os.path.join(FIX, fn), tmp)
        want = tmpages.Pages(tmp, 2026)
        r = tmpages.extract(tmp)
        check('extract kept', sorted(os.path.basename(p) for p in r['kept']), ['tm_club_unloaded_en.html'])
        check('extract failed', r['failed'], [])
        check('extract html left', sorted(f for f in os.listdir(tmp) if f.endswith('.html')), ['tm_club_unloaded_en.html'])
        got = tmpages.Pages(tmp, 2026)
        norm = lambda x: json.loads(json.dumps(x))           # (tuples read back as lists)
        # what extract keeps (tmpages.KEEP_*): the rest of a player reads back as PLAYER_DEFAULTS
        slim_p = lambda p: dict(tmpages.PLAYER_DEFAULTS, **{k: p[k] for k in tmpages.KEEP_PLAYER})
        check('extract squads', norm(got.squads),
              norm({i: [slim_p(p) for p in ps] for i, ps in want.squads.items()}))
        check('extract formations', norm(got.formations),
              norm({i: tmpages.slim(dict(kind='club', formation=f))['formation'] for i, f in want.formations.items()}))
        check('extract drops', [k for p in sum(got.squads.values(), []) for k in ('height', 'contract', 'joined')
                                if p[k] is not None], [])
        check('extract coach kept', norm(got.coaches), norm(want.coaches))
        check('extract coaches', got.coaches, want.coaches)
        check('extract dates', got.dates, want.dates)
    finally:
        shutil.rmtree(tmp)


def wayback(folder):
    pages = tmpages.scan(folder)
    fields = ('name', 'position', 'number', 'birth', 'age', 'nat', 'height', 'foot', 'joined', 'contract', 'value')
    count, total = {f: 0 for f in fields}, 0
    second = 0
    for (k, i, s), pg in sorted(pages.items(), key=lambda x: str(x[0])):
        n = len(pg.get('players') or pg.get('table') or pg.get('clubs') or pg.get('staff') or ())
        print(f"  {k:8} {str(i):8} {str(s):5} {tmpages.stamp(pg)}  {n:3} rows  {os.path.basename(pg['file'])}")
        if k == 'unknown':
            FAILS.append(f"not recognised: {pg['file']}")
        for p in pg.get('players', ()):
            total += 1
            second += len(p['nat']) > 1
            for f in fields:
                count[f] += p[f] not in (None, '', [])
        if k in ('squad', 'club') and n < 18:
            FAILS.append(f"{pg['file']}: only {n} players")
    if total:
        print(f'  {total} players; ' + ', '.join(f'{f} {100 * count[f] / total:.0f}%' for f in fields)
              + f', second nationality {100 * second / total:.0f}%')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--wayback', help='a folder of Wayback copies of Transfermarkt pages')
    a = ap.parse_args()
    synthetic()
    extracted()
    if a.wayback:
        wayback(a.wayback)
    for f in FAILS:
        print('FAIL', f)
    print('tmpages: ' + ('PASS' if not FAILS else f'{len(FAILS)} FAILED'))
    sys.exit(1 if FAILS else 0)


if __name__ == '__main__':
    main()
