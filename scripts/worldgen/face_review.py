#!/usr/bin/env python3
"""face_review.py -- the face review pages' data (the owner, 2026-12-14: "HTML pages for each country
to confirm or change the player face, with the one from Transfermarkt displayed", for the database
testers).

For every club country of World 2026-27 (teams/*.json, national and pool files left out) it writes
OUT/data/<FILE>.json: one array, a record per line -- the club, the player's uuid, name, position,
nationality, today's face (0 white, 1 blond, 2 black, 3 black with blond hair) and his Transfermarkt
photo (base64 JPEG) when his club's saved page has one.

    python3 -I scripts/worldgen/face_review.py --fetch      # photos into the cache (stops at any refusal)
    python3 -I scripts/worldgen/face_review.py --out DIR    # the country files

The photos come from Transfermarkt's image server, one at a time a few a second, cached in
worldgen-cache/tm-photos/img/<file> (gitignored), so a rerun fetches only what is missing.
"""
import argparse
import base64
import glob
import shutil
import json
import os
import sys
import threading
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)
import club_formations as cf        # noqa: E402
import nations                      # noqa: E402
import rebalance                    # noqa: E402

WORLD = os.path.join(REPO, 'bin', 'data_json', 'worlds', '2627', 'teams')
PAGES = os.path.join(REPO, 'bin', 'data_json', 'worldgen-cache', 'tm-pages')
CACHE = os.path.join(REPO, 'bin', 'data_json', 'worldgen-cache', 'tm-photos', 'img')
POS = 'G RB LB D RW LW M A'.split()
NAT = {}
for row in nations.NATIONS:
    if row[4] is not None:
        NAT.setdefault(row[4], row[2])


def photo_file(url):
    return url.split('/')[-1].split('?')[0]


def countries():
    """[(file name, [(team, [(player record, tm player or None)])])]"""
    clubs = cf.Clubs(PAGES)
    out = []
    for f in sorted(glob.glob(os.path.join(WORLD, '*.json'))):
        b = os.path.basename(f)[:-5]
        if b in rebalance.NAT or b.endswith('_POOL'):
            continue
        teams = []
        for t in json.loads(open(f, 'rb').read().decode('latin-1')).get('teams', []):
            sq = t['players'] + t.get('extra_players', [])
            cid, _ = clubs.club_of(t)
            link = cf.links(sq, clubs.squads[cid])[0] if cid else {}
            teams.append((t, [(p, link.get(id(p))) for p in sq]))
        out.append((b, teams))
    return out


def fetch(data):
    os.makedirs(CACHE, exist_ok=True)
    todo = sorted({tp['photo'] for _, teams in data for _, sq in teams for _, tp in sq
                   if tp and tp.get('photo') and not os.path.exists(os.path.join(CACHE, photo_file(tp['photo'])))})
    print('photos to fetch:', len(todo), flush=True)
    lock, stop, done = threading.Lock(), [None], [0]

    def work():
        while True:
            with lock:
                if stop[0] or not todo:
                    return
                url = todo.pop()
            try:
                req = urllib.request.Request(url, headers={'User-Agent': 'Mozilla/5.0'})
                with urllib.request.urlopen(req, timeout=30) as r:
                    body, ctype = r.read(), r.headers.get('Content-Type', '')
                if not ctype.startswith('image/'):
                    raise RuntimeError('not an image: %s' % ctype)
                open(os.path.join(CACHE, photo_file(url)), 'wb').write(body)
            except Exception as e:          # (a refusal or a check page: stop everything)
                with lock:
                    stop[0] = '%s: %s' % (url, e)
                return
            with lock:
                done[0] += 1
                if done[0] % 500 == 0:
                    print('fetched', done[0], flush=True)
            time.sleep(0.4)
    th = [threading.Thread(target=work) for _ in range(3)]
    for x in th:
        x.start()
    for x in th:
        x.join()
    print('fetched', done[0], '| STOPPED: %s' % stop[0] if stop[0] else '| done', flush=True)


REVIEWS = os.path.join(REPO, 'bin', 'data_json', 'worldgen', '2627', 'face_reviews.json')


def write(data, out):
    os.makedirs(os.path.join(out, 'data'), exist_ok=True)
    rev = json.load(open(REVIEWS, encoding='utf-8')) if os.path.exists(REVIEWS) else {}
    index = []
    for b, teams in data:
        rows, photos = [], 0
        for t, sq in teams:
            for p, tp in sq:
                ph = None
                if tp and tp.get('photo'):
                    fn = os.path.join(CACHE, photo_file(tp['photo']))
                    th = os.path.join(os.path.dirname(CACHE), 'thumb', os.path.splitext(photo_file(tp['photo']))[0] + '.jpg')
                    if os.path.exists(th):      # (72x94 JPEG, made from the cache by Windows: ~2 KB, not ~6)
                        fn = th
                    if os.path.exists(fn):
                        ph = base64.b64encode(open(fn, 'rb').read()).decode()
                        photos += 1
                rows.append(dict(club=t['team']['team_name'], uuid=p['uuid'], name=p['player_name'],
                                 pos=POS[p['position']], nat=NAT.get(p['nationality'], ''), face=p.get('face', 0),
                                 tm=tp['name'] if tp else None, photo=ph))
                if p['uuid'] in rev:            # (already checked and applied: shown as checked, by whom)
                    rows[-1]['by'] = rev[p['uuid']].get('by') or 'a tester'
                    rows[-1]['was'] = rev[p['uuid']].get('was', rows[-1]['face'])
        with open(os.path.join(out, 'data', b + '.json'), 'w', encoding='utf-8') as fh:
            fh.write('[\n' + ',\n'.join(json.dumps(r, ensure_ascii=False) for r in rows) + '\n]\n')
        index.append(dict(file=b, clubs=len(teams), players=len(rows), photos=photos))
        done = [r['uuid'] for r in rows if 'by' in r]
        if done:                        # (the country list counts them with the server's choices)
            index[-1]['checked'] = done
    with open(os.path.join(out, 'data', 'index.json'), 'w', encoding='utf-8') as fh:
        fh.write('[\n' + ',\n'.join(json.dumps(r) for r in index) + '\n]\n')
    print('countries:', len(index), 'players:', sum(i['players'] for i in index),
          'photos:', sum(i['photos'] for i in index))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--fetch', action='store_true')
    ap.add_argument('--out')
    a = ap.parse_args()
    data = countries()
    if a.fetch:
        fetch(data)
    if a.out:
        write(data, a.out)
        for src, dst in (('face_review_page.html', 'index.html'), ('face_review_save.php', 'save.php')):
            shutil.copyfile(os.path.join(HERE, src), os.path.join(a.out, dst))


if __name__ == '__main__':
    main()
