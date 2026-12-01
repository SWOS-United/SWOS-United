#!/usr/bin/env python3
"""club_names.py -- World 2026-27's club names in 96/97's way (the owner, 2026-11-30).

A club 96/97 has keeps its 96/97 name (Kaiserslautern, not 1.FC K'LAUTERN) -- unless it is today
another identity than 96/97's name says (CROATIA ZAGREB is DINAMO ZAGREB now): then today's name,
written 96/97's way. A club new to the world gets 96/97's pattern: a clean name, the city in English
(COLOGNE, not KOLN), no FC / 1.FC / SV ... unless two clubs of one country would then be called
alike. A club's 96/97 twin is found by its country, its name's words (abbreviations and cities
read alike) and its kit; a doubtful one is flagged.

    python3 -I scripts/worldgen/club_names.py --propose OUT.json   # every club: now, proposed, why
    python3 -I scripts/worldgen/club_names.py --check     # what --apply would change
    python3 -I scripts/worldgen/club_names.py --apply     # the reviewed list into the world

The reviewed list is scripts/worldgen/data/club_names_2627.json (the owner went through every
proposal, 2026-11-30): rerun --apply after world_import.py rebuilds the world. It writes the names
into teams/*.json (and teams_before_rebalance/), the PC's and the Amiga's TEAM.nnn, POOLPLYR.DAT's
club names and the fingerprint (WORLD.ini, src/world_data.c's baked one): the package must be
rebuilt after (scripts/make_world_package.sh). scripts/world_club_ids_2627.csv keeps the names the
clubs had when their ids were made (an id never changes).
"""
import glob
import json
import os
import re
import sys
import unicodedata

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
BASE = os.path.join(ROOT, 'bin', 'data_json', 'teams')
WORLD = os.path.join(ROOT, 'bin', 'data_json', 'worlds', '2627')
MAXLEN = 16                                 # (96/97's longest club name)

# words that only say what kind of club it is (dropped from a new club's name)
GENERIC = set('''FC 1FC 1 AC SC CF CD SV VFB VFL TSV FK NK SK KS AS US SS RC CA CR SE EC AFC CLUB
    SPVGG SG BV TUS SSV KV KVC KRC RSC SL GD CS CSD UD SD RCD AD ACF SSC FBC IF IK BK FF FCI OFK SFC
    PFC GKS MKS FSC CFR SCR WSG ACSC FKS NFC SFK HNK GNK PFK FCSB MSK MFK TJ SKS AFK BSC SKN
    BOLDKLUB BOLDKLUBBEN SPORTING_PREFIX'''.split())
# words read as the same word when matching (local -> English; abbreviation -> word)
ENGLISH = {
    'KOLN': 'COLOGNE', 'KOELN': 'COLOGNE', 'MUNCHEN': 'MUNICH', 'MUENCHEN': 'MUNICH',
    'NURNBERG': 'NUREMBERG', 'PRAHA': 'PRAGUE', 'WARSZAWA': 'WARSAW', 'LISBOA': 'LISBON',
    'BUCURESTI': 'BUCHAREST', 'BEOGRAD': 'BELGRADE', 'WIEN': 'VIENNA', 'BRUGGE': 'BRUGES',
    'ATHINA': 'ATHENS', 'MOSKVA': 'MOSCOW', 'KYIV': 'KIEV', 'KOBENHAVN': 'COPENHAGEN',
    'GOTEBORG': 'GOTHENBURG', 'ANTWERPEN': 'ANTWERP', 'GENEVE': 'GENEVA', 'MILANO': 'MILAN',
    'SEVILLA': 'SEVILLE', 'THESSALONIKI': 'SALONIKA', 'BRUXELLES': 'BRUSSELS', 'BRUSSEL': 'BRUSSELS',
    'LUIK': 'LIEGE', 'HANNOVER': 'HANNOVER', 'BRAUNSCHWEIG': 'BRUNSWICK_KEEP',
    'KRAKOW': 'CRACOW_KEEP', 'TORINO': 'TORINO', 'NAPOLI': 'NAPOLI', 'ROMA': 'ROMA',
}
ABBREV = {'BOR': 'BORUSSIA', 'EINTR': 'EINTRACHT', 'ARM': 'ARMINIA', 'KLAUTERN': 'KAISERSLAUTERN',
          'MGLADBACH': 'MONCHENGLADBACH', 'FORT': 'FORTUNA', 'ATH': 'ATHLETIC', 'ATL': 'ATLETICO',
          'DEP': 'DEPORTIVO', 'UTD': 'UNITED', 'MAN': 'MANCHESTER', 'LOK': 'LOKOMOTIV',
          'LOKO': 'LOKOMOTIV', 'DIN': 'DINAMO', 'DYNAMO': 'DINAMO', 'VIT': 'VITORIA',
          'UNIV': 'UNIVERSITATEA', 'SHEFF': 'SHEFFIELD', 'WED': 'WEDNESDAY', 'OLYMPIACOS': 'OLYMPIAKOS',
          'SPORT': 'SPORTING', 'ST': 'SAINT', 'STE': 'SAINTE', 'HAMBURGER': 'HAMBURG',
          'KARLSRUHER': 'KARLSRUHE', 'BRAUNSCHW': 'BRAUNSCHWEIG', 'WURZB': 'WURZBURG'}
# clubs whose 96/97 name is another identity today (the owner, 2026-11-30: today's name, 96/97's
# way) or that a look-alike 96/97 club is not: file -> {today's name: why}
KEEP_TODAY = {
    'HOLLAND': {'ADO DEN HAAG': "ADO's name of 1996 (FC DEN HAAG)"},
    'GERMANY': {'LEIPZIG': 'another club (RB LEIPZIG, not VFB LEIPZIG)'},
    'FRANCE': {'PARIS FC': 'another club (PARIS FC, not PARIS ST-GERMAIN)'},
    'CROATIA': {'DINAMO ZAGREB': "Dinamo's name of 1996 (CROATIA ZAGREB)"},
}
NATIONAL_FILES = ('EUROPE', 'AFRICA', 'ASIA', 'OCEANIA', 'NORTH_AMERICA', 'SOUTH_AMERICA')


def load(path):
    with open(path, 'rb') as f:
        return json.loads(f.read().decode('latin-1'))


def ascii_upper(s):
    return unicodedata.normalize('NFKD', s).encode('ascii', 'ignore').decode().upper()


def words(name):
    """A name's words for matching, each (word, abbreviated): apostrophes out, abbreviations and
    cities read alike; a word written with a dot is an abbreviation (BOR., EINTR.)."""
    n = ascii_upper(name).replace("'", '').replace('-', ' ').replace('/', ' ')
    out = []
    for w in n.split():
        abbr = w.endswith('.') or '.' in w[:-1]
        for part in [x for x in re.split(r'[^A-Z0-9]+', w) if x]:
            part = ABBREV.get(part, part)
            part = ENGLISH.get(part, part)
            out.append((part, abbr))
    return out


def key_words(name):
    return [w for w in words(name) if w[0] not in GENERIC and not re.fullmatch(r'\d', w[0])]


# words many clubs share: they count less (REAL SOCIEDAD B is not REAL MADRID B)
WEAK = set("""REAL UNITED CITY TOWN ATHLETIC ATLETICO SPORTING ROVERS WANDERERS ALBION COUNTY B II U23
    U21 DEPORTIVO RACING UNION OLYMPIQUE STADE SAINT SPORT CLUB JUNIORS""".split())
# a reserve side's marks: both names have one or neither (AJAX U21 is not AJAX)
RESERVE = {'B', 'II', 'U21', 'U23', 'U19', 'RES', 'RESERVES'}


def weight(w):
    return 0.3 if w in WEAK else 1.0


def similarity(a, b):
    """0..1: how much of the shorter name's key words are in the other's -- a word alike, or an
    abbreviation (written with a dot) the start of the other; a one-letter abbreviation only beside
    a word alike (F. DUSSELDORF, not Q.P.R. for PRESTON); shared words (REAL, UNITED) count less.
    The shorter name's words all in the longer counts most (BAYERN / BAYERN MUNICH); one word of
    two alike stays at half (SPARTAK VARNA / SPARTAK PLOVDIV)."""
    if not a or not b:
        return 0.0
    if bool(RESERVE & {x for x, _ in a}) != bool(RESERVE & {y for y, _ in b}):
        return 0.0
    hit, word_hit = 0.0, False
    for x, xa in a:
        best = 0.0
        for y, ya in b:
            if x == y:
                best = max(best, weight(x))
                word_hit = word_hit or weight(x) == 1.0
            elif (xa and y.startswith(x) and (len(x) > 1)) or (ya and x.startswith(y) and len(y) > 1):
                best = max(best, 0.8)
                word_hit = True
            elif (xa and len(x) == 1 and y.startswith(x)) or (ya and len(y) == 1 and x.startswith(y)):
                best = max(best, 0.5)
        hit += best
    if not word_hit:
        return 0.0
    wa, wb = sum(weight(x) for x, _ in a), sum(weight(y) for y, _ in b)
    return min(1.0, 0.8 * hit / min(wa, wb) + 0.2 * hit / max(wa, wb))


def kit(t):
    """(the kits are coded apart in the two databases: only the main colour is compared)"""
    return t['team'].get('primary_basic_color')


def club_files(folder):
    out = {}
    for path in sorted(glob.glob(os.path.join(folder, '*.json'))):
        name = os.path.basename(path)[:-5]
        if name in NATIONAL_FILES:
            continue
        d = load(path)
        if d.get('type') != 'team':
            continue
        out[name] = d
    return out


def clean_new(name):
    """A new club's name, 96/97's way: no kind-of-club words, the city in English, 16 letters."""
    raw = ascii_upper(name).strip()
    toks = raw.replace('/', ' ').split()
    keep = []
    for t in toks:
        bare = t.replace('.', '').replace("'", '')
        if bare in GENERIC or re.fullmatch(r'1\.?FC', t) or re.fullmatch(r'\d\.', t):
            continue
        city = ENGLISH.get(bare)
        if city and not city.endswith('_KEEP') and city != bare:
            t = city
        keep.append(t)
    out = ' '.join(keep) if keep else raw
    if len(keep) == 1 and keep[0] in WEAK_CLEAN:
        return raw                          # (UNION SG stays: UNION alone says nothing)
    return out


WEAK_CLEAN = {'UNION', 'REAL', 'SPORTING', 'RACING', 'ATLETICO', 'ATHLETIC', 'UNITED', 'CITY', 'TOWN',
              'DEPORTIVO', 'OLYMPIQUE', 'STADE', 'SPORT', 'CLUB', 'INTER', 'JUNIORS'}


def propose():
    base = club_files(BASE)
    by_country_old = {}
    for d in base.values():
        for t in d['teams']:
            by_country_old.setdefault(t['team']['country_number'], []).append(t)
    rows = []
    world = club_files(os.path.join(WORLD, 'teams'))
    for fname, d in world.items():
        old = by_country_old.get(d['teams'][0]['team']['country_number'] if d['teams'] else -1, [])
        cand = []
        for j, t in enumerate(d['teams']):
            kw = key_words(t['team']['team_name'])
            for i, o in enumerate(old):
                s = similarity(kw, key_words(o['team']['team_name']))
                if s <= 0:
                    continue
                k = kit(o) == kit(t)
                same = ascii_upper(o['team']['team_name']) == ascii_upper(t['team']['team_name'])
                cand.append((s + (0.3 if k else 0) + (1.0 if same else 0), s, k, j, i))
        cand.sort(key=lambda c: -c[0])
        used_i, used_j, match = set(), set(), {}
        for score, s, k, j, i in cand:
            if i in used_i or j in used_j or s < 0.6:
                continue
            used_i.add(i)
            used_j.add(j)
            match[j] = (old[i], s, k)
        for j, t in enumerate(d['teams']):
            now = t['team']['team_name']
            row = {'file': fname, 'country': t['team']['country_number'], 'ordinal': t['team']['team_ordinal'],
                   'now': now, 'proposed': now, 'why': '', 'flag': ''}
            if j in match:
                o, s, k = match[j]
                oldname = o['team']['team_name']
                ow, nw = key_words(oldname), key_words(now)
                if ascii_upper(oldname) == ascii_upper(now):
                    row.update(proposed=oldname, why='96/97 name (the same)')
                elif (now_upper := ascii_upper(now)) in KEEP_TODAY.get(fname, ()):
                    row.update(proposed=clean_new(now), why='today\'s identity (96/97\'s %s is %s)' %
                               (oldname, KEEP_TODAY[fname][now_upper]))
                elif len(ow) == 1 or len(nw) == 1:
                    # a city alike, a word more on one side, another colour: maybe another club of the
                    # city (VFB / RB LEIPZIG, FSV / EINTRACHT FRANKFURT)
                    row.update(proposed=oldname, why='96/97 name? (%s: one name a word of the other%s)' %
                               (oldname, '' if k else ', another colour'), flag='check')
                else:
                    row.update(proposed=oldname, why='96/97 name')
            else:
                row.update(proposed=clean_new(now), why='new club: 96/97 style')
            if len(row['proposed']) > MAXLEN:
                row['flag'] = 'long'
            rows.append(row)
    # two clubs of one country called alike: the one whose name lost a word keeps it (AC ESCALDES /
    # ESCALDES); still alike: flagged
    seen = {}
    for r in rows:
        seen.setdefault((r['country'], r['proposed']), []).append(r)
    for (c, p), rs in seen.items():
        if len(rs) > 1:
            for r in rs:
                if r['proposed'] != ascii_upper(r['now']) and r['why'].startswith('new club'):
                    r['proposed'] = ascii_upper(r['now'])
                    r['why'] = 'new club: its name kept (another club would be %s)' % p
    seen = {}
    for r in rows:
        seen.setdefault((r['country'], r['proposed']), []).append(r)
    for (c, p), rs in seen.items():
        if len(rs) > 1:
            for r in rs:
                r['flag'] = 'duplicate'
    return rows


NAMES = os.path.join(ROOT, 'scripts', 'worldgen', 'data', 'club_names_2627.json')
TEAM_REC, NAME_OFF, NAME_LEN = 684, 5, 17


def _save_json(path, data, raw):
    indent = 1 if '\n "' in raw[:200] else 2 if '\n  "' in raw[:200] else None
    text = json.dumps(data, indent=indent, ensure_ascii=False) + ('\n' if raw.endswith('\n') else '')
    with open(path, 'wb') as f:
        f.write(text.encode('latin-1'))


def _put_name(rec, off, ln, name):
    rec[off:off + ln] = bytes(ln)
    enc = name.encode('latin-1')[:ln]
    rec[off:off + len(enc)] = enc


def apply(write):
    """The owner's reviewed names (NAMES, 2026-11-30) into the world: its teams/*.json (and
    teams_before_rebalance/, the rebalance's input), the PC and Amiga TEAM.nnn, POOLPLYR.DAT's club
    names; then the fingerprint (WORLD.ini, src/world_data.c)."""
    sys.path.insert(0, os.path.join(ROOT, 'scripts'))
    import swos_team_file as stf
    names = json.load(open(NAMES, encoding='utf-8'))
    want = {(r['file'], r['ordinal']): r for r in names}
    by_num = {}                          # (country_number, ordinal) -> (was, name)
    done = set()
    renamed_from = {}                    # a club's old name -> its new ones (POOLPLYR)
    for folder in ('teams', 'teams_before_rebalance'):
        for path in sorted(glob.glob(os.path.join(WORLD, folder, '*.json'))):
            fname = os.path.basename(path)[:-5]
            raw = open(path, 'rb').read().decode('latin-1')
            d = json.loads(raw)
            if d.get('type') != 'team' or fname in NATIONAL_FILES:
                continue
            n = 0
            for t in d['teams']:
                r = want.get((fname, t['team']['team_ordinal']))
                if not r:
                    continue
                if t['team']['team_name'] not in (r['was'], r['name']):
                    sys.exit('%s/%s %d: %s, the list says %s' % (folder, fname, t['team']['team_ordinal'],
                                                               t['team']['team_name'], r['was']))
                if folder == 'teams':
                    by_num[(t['team']['country_number'], t['team']['team_ordinal'])] = (r['was'], r['name'])
                    renamed_from.setdefault(r['was'], set()).add(r['name'])
                    done.add((fname, t['team']['team_ordinal']))
                if t['team']['team_name'] != r['name']:
                    t['team']['team_name'] = r['name']
                    n += 1
            if n and write:
                _save_json(path, d, raw)
            if n:
                print('%s/%s: %d' % (folder, fname, n))
    missing = set(want) - done
    if missing:
        sys.exit('not in the world: %s' % sorted(missing)[:10])

    # the binary team files, PC (data/) and Amiga (amiga/data/)
    for sub in ('data', os.path.join('amiga', 'data')):
        for path in sorted(glob.glob(os.path.join(WORLD, sub, 'TEAM.*'))):
            packed = open(path, 'rb').read()
            raw = bytearray(stf.rnc_unpack(packed) if packed[:3] == b'RNC' else packed)
            cnt = int.from_bytes(raw[:2], 'big')
            n = 0
            for i in range(cnt):
                o = 2 + i * TEAM_REC
                key = (raw[o], raw[o + 1])
                if key not in by_num:
                    continue
                was, name = by_num[key]
                cur = bytes(raw[o + NAME_OFF:o + NAME_OFF + NAME_LEN]).split(b'\0')[0].decode('latin-1')
                if cur == name:
                    continue
                if cur != was:
                    sys.exit('%s: club %d is %s, the list says %s' % (path, i, cur, was))
                _put_name(raw, o + NAME_OFF, NAME_LEN, name)
                n += 1
            if n:
                print('%s: %d' % (os.path.relpath(path, WORLD), n))
                if write:
                    out = stf.rnc_pack(bytes(raw), 1) if packed[:3] == b'RNC' else bytes(raw)
                    assert stf.rnc_unpack(out) == bytes(raw) if packed[:3] == b'RNC' else True
                    open(path, 'wb').write(out)

    # the pool players' clubs: an old name every club of which became one new name
    path = os.path.join(WORLD, 'data', 'POOLPLYR.DAT')
    packed = open(path, 'rb').read()
    blob = stf.rnc_unpack(packed) if packed[:3] == b'RNC' else packed
    players = stf.parse_poolplyr_blob(blob)
    n = 0
    for p in players:
        new = renamed_from.get(p['team_name'])
        if new and len(new) == 1:
            p['team_name'] = next(iter(new))
            n += 1
    print('POOLPLYR.DAT: %d players' % n)
    if n and write:
        out = stf.encode_poolplyr_blob(players)
        assert len(out) == len(blob)
        open(path, 'wb').write(stf.rnc_pack(out, packed[3] & 3) if packed[:3] == b'RNC' else out)
    if write:
        fingerprint()


def fingerprint():
    import hashlib
    import re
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
    print('fingerprint %s -> %s (WORLD.ini, src/world_data.c): rebuild the package' % (old, fp))


def main():
    if '--apply' in sys.argv or '--check' in sys.argv:
        apply('--apply' in sys.argv)
        return
    if '--propose' in sys.argv:
        out = sys.argv[sys.argv.index('--propose') + 1]
        rows = propose()
        json.dump(rows, open(out, 'w'), indent=1)
        n = len(rows)
        ch = sum(1 for r in rows if r['proposed'] != r['now'])
        print('%d clubs, %d renamed; flagged: %d check, %d duplicate, %d long' % (
            n, ch, sum(r['flag'] == 'check' for r in rows), sum(r['flag'] == 'duplicate' for r in rows),
            sum(r['flag'] == 'long' for r in rows)))
        return
    sys.exit(__doc__)


if __name__ == '__main__':
    main()
