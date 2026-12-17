#!/usr/bin/env python3
"""worldgen/kits_added.py -- kits for clubs add_divisions.py added (they have no Mod club id, so kits.py's
map does not see them): each found among its country's clubs on Wikidata (kits.py's search and score),
its kits read from its article as kits.py does, written into the team file; the map entries merged into
kits_map.json so a later kits.py --apply keeps them.

    python3 -I scripts/worldgen/kits_added.py --country POLAND --code pol --from-division 1 [--apply]
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import club_names               # noqa: E402
import kits                     # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--country', required=True)
    ap.add_argument('--code', required=True, help="kits.COUNTRY's code (pol)")
    ap.add_argument('--from-division', type=int, default=1)
    ap.add_argument('--apply', action='store_true')
    a = ap.parse_args()
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    path = os.path.join(kits.WORLD, 'teams', a.country + '.json')
    raw = open(path, 'rb').read().decode('latin-1')
    d = json.loads(raw)
    qid, lang = kits.COUNTRY[a.code]
    pool = kits.clubs_of('?item wdt:P17 wd:%s .' % qid, [lang])
    m = json.load(open(kits.MAP, encoding='utf-8')) if os.path.exists(kits.MAP) else {}
    sub = {}
    for t in d['teams']:
        if t['team']['league'] < a.from_division:
            continue
        name = t['team']['team_name']
        ranked = sorted(((kits.score(name, it), it['sitelinks'], q) for q, it in pool.items()), reverse=True)
        if not ranked or ranked[0][0] < 70:
            print('NOT FOUND', name)
            continue
        s, _, q = ranked[0]
        it = pool[q]
        sub[t['uuid']] = {'club': t['uuid'], 'name': name, 'item': q, 'score': s, 'titles': it['titles'], 'lang': lang}
        print('%-16s -> %s (%d)' % (name, it['titles'].get(lang) or it['titles'].get('en'), s))
    arts = kits.articles(sub)
    pal = kits.Palette()
    import collections
    counts = collections.Counter()
    for t in d['teams']:
        art = arts.get(t['uuid'])
        if not art:
            if t['uuid'] in sub:
                print('no kit in the article:', t['team']['team_name'])
            continue
        home, away, how = kits.team_kits(pal, art[1])
        kits.write_kits(pal, t['team'], home, away, counts)
        print('%-16s home %s | away %s' % (t['team']['team_name'], kits.describe(pal, home) if home else '-',
                                         kits.describe(pal, away) if away else '-'))
    print(dict(counts))
    if a.apply:
        m.update(sub)
        json.dump(m, open(kits.MAP, 'w', encoding='utf-8'), ensure_ascii=False, indent=1)
        club_names._save_json(path, d, raw)
        print('written')


if __name__ == '__main__':
    main()
