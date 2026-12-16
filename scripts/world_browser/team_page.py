#!/usr/bin/env python3
"""One team of World 2026-27 as a single HTML page, drawn by the world browser itself.

    scripts/world_browser/team_page.py RAKOW [--file POLAND] [--site DIR] [--out FILE]

The team comes from the world's team files as they are NOW; the page, script and style are this folder's, and
the game's art, fonts and backdrops those of a site build.py has written (--site, default dist/world-browser).
Everything is inside the one file. Default --out: dist/<team>.html. Never committed (the world's data).
"""
import argparse
import base64
import glob
import json
import os
import re
import sys

import build

ROOT = build.ROOT


def data_uri(path, mime):
    return 'data:%s;base64,%s' % (mime, base64.b64encode(open(path, 'rb').read()).decode())


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('team')
    ap.add_argument('--file', help='its team file (POLAND), when two countries have a team of this name')
    ap.add_argument('--world', default=os.path.join(ROOT, 'bin', 'data_json', 'worlds', '2627'))
    ap.add_argument('--site', default=os.path.join(ROOT, 'dist', 'world-browser'))
    ap.add_argument('--out')
    a = ap.parse_args()

    found = []
    for f in sorted(glob.glob(os.path.join(a.world, 'teams', (a.file or '*') + '.json'))):
        d = json.loads(open(f, 'rb').read().decode('latin-1'))
        found += [(os.path.basename(f)[:-5], d, t) for t in d.get('teams', []) if t['team']['team_name'] == a.team.upper()]
    if len(found) != 1:
        sys.exit('%d teams called %s: %s' % (len(found), a.team, ', '.join(x[0] for x in found)))
    base, d, t = found[0]
    no = d['country']
    _, leagues, codes, own = build.parse_world_data(os.path.join(ROOT, 'src', 'world_data.c'),
                                                    os.path.join(ROOT, 'src', 'strings_data.c'))
    tid = '%d-%d' % (no, t['team']['team_ordinal'])
    divs = leagues.get(no, [])
    lg = t['team']['league']
    country = (own.get(no) or d.get('country_name') or base).replace('_', ' ')
    if country.startswith('COUNTRY '):
        country = base.replace('_', ' ')
    index = {'version': '', 'codes': codes, 'continents': [{'name': '', 'countries': [no]}], 'nations': [], 'rank': {},
             'countries': {no: {'name': country, 'groups': [{'name': divs[lg] if lg < len(divs) else country, 'ids': [tid],
                                                             'names': [t['team']['team_name']]}]}}}

    css = open(os.path.join(build.HERE, 'style.css'), encoding='utf-8').read()
    css = re.sub(r'url\("([^"]+)"\)', lambda m: 'url("%s")' % data_uri(
        os.path.join(a.site, m.group(1)), 'font/ttf' if m.group(1).endswith('.ttf') else 'image/png'), css)
    css += '\n.navrow { display: none; }\n'              # (no other team to go to)
    js = [open(os.path.join(a.site, 'data', 'art.js'), encoding='utf-8').read(),
          'WB.index=%s;' % json.dumps(index, separators=(',', ':')),
          "if (location.hash !== '#team/%s') location.replace('#team/%s');" % (tid, tid),
          open(os.path.join(build.HERE, 'app.js'), encoding='utf-8').read()]
    # the team's data before the page asks for it: need() then finds no file to load
    hook = '  // Where every team sits'
    assert js[3].count(hook) == 1
    js[3] = js[3].replace(hook, '  WB.loaded(%d,%s);\n%s' % (no, json.dumps({tid: build.team_record(t)}), hook))
    html = open(os.path.join(build.HERE, 'index.html'), encoding='utf-8').read()
    html = html.replace('<link rel="stylesheet" href="style.css">', '<style>\n%s</style>' % css)
    html = re.sub(r'<title>.*?</title>', '<title>%s - World 2026-27</title>' % t['team']['team_name'], html)
    html = re.sub(r'<script src="data/.*</script>\n', '', html)
    body = ''.join('<script>\n%s\n</script>\n' % s.replace('</script', '<\\/script') for s in js)
    html = html.replace('<script src="app.js"></script>\n', body)
    assert 'src="app.js"' not in html and 'src="data/' not in html
    out = a.out or os.path.join(ROOT, 'dist', re.sub(r'[^A-Za-z0-9]+', '-', t['team']['team_name']).strip('-').lower() + '.html')
    open(out, 'w', encoding='utf-8', newline='\n').write(html)
    print('%s (%s): %s, %d KB' % (t['team']['team_name'], country, out, os.path.getsize(out) // 1024))


if __name__ == '__main__':
    main()
