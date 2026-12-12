#!/usr/bin/env python3
"""make_originals_package.py -- SWOS's own team databases, as released, in one package.

    python3 -I scripts/make_originals_package.py [--data DIR] [--teams DIR] [--out FILE]
    python3 -I scripts/make_originals_package.py --fetch [--out FILE]

OPTIONS -> WORLD's ORIGINAL is what SWOS itself shipped: V0.9, V1.0, V1.1, 95/96, 95/96 ECE, 96/97,
XBLA and MOON (Amiga Action 65's demo, 1994) -- swos.eu's list, the tactics editor's. This makes them, each from
the release's data folder (DIR/<folder>: TEAM.NNN, the cups' TMDs, POOLPLYR.DAT, as on the disks):

    originals/orig-9697/           96/97's own: not a season but the game's data, read before the
                                   setup's copy (src/swos_io.c swos_data_path): data/ the release's
                                   files, data_json/teams/ the setup's JSON of them, byte for byte
    originals/orig-<release>/      the others, converted the way tools/dlc-manager/scripts/
                                   dlc2020_to_mods.py converts a team database: laid over 96/97 when
                                   chosen; mod.json "season_label" (the list's text), "season_sort"
                                   (its place), "season_title" (its years, PRESET COMPETITION)

The classic seasons' package (make_seasons_package.py) is another thing and stays as it is: SWOS
2020's catalogue has its own copies of some releases, edited, and they stay among the SEASONS.

Each original keeps its uuid for ever (kOriginals): its teams' ids derive from it. A team the same
as 96/97's at its place keeps 96/97's ids, as in any team database; 96/97's teams are the release's
own (the folder 9697), or --teams, the game's 96/97 team JSON. Without --data the releases are read
from swos.eu (SWOS_EU_DATA, https://swos.eu/data/amiga: the tactics editor's), the same files.
The zip is the same bytes for the same data (fixed dates, sorted).

--fetch: for the build scripts. Keeps --out when it is a whole package and the server's is the
same file (its ETag, noted beside the package in <out>.etag on the download), or when --out was made
here and is newer than the server's (not uploaded yet); else downloads it (SWOS_ORIGINALS_URL,
default the DLC server's), else makes it from swos.eu. A package uploaded again so reaches every
builder's next build; with the server unreachable a whole package is kept.

The installer (scripts/build_installer.sh) unpacks it into the game's folder beside the seasons.
The teams are Sensible Software's: the package is never committed.
"""
import argparse
import json
import os
import re
import shutil
import sys
import tempfile
import zipfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONVERTER = os.path.join(REPO, "tools", "dlc-manager", "scripts")

# (folder in --data, slug, uuid, label, sort, title (its years), catalogue-style title (the
#  converter's: its first year is the career's), SWOS 2020's career.opt fixes for the release
#  (docs/MODS.md §10.4 "fixes"), what the readme says)
kOriginals = [
    ("v0.9",    "orig-v09",     "6f1c2a50-94d1-4c3e-9a01-5305a0000009", "V0.9",      "1994-09",
     "1994/95 V0.9",  "1994_95 - SWOS V0.9",      "1111100", "Amiga, December 1994"),
    ("v1.0",    "orig-v10",     "6f1c2a50-94d1-4c3e-9a01-5305a0000010", "V1.0",      "1994-10",
     "1994/95 V1.0",  "1994_95 - SWOS V1.0",      "1111000", "Amiga, January 1995"),
    ("v1.1",    "orig-v11",     "6f1c2a50-94d1-4c3e-9a01-5305a0000011", "V1.1",      "1994-11",
     "1994/95 V1.1",  "1994_95 - SWOS V1.1",      "1111100", "Amiga, March 1995"),
    ("9596",    "orig-9596",    "6f1c2a50-94d1-4c3e-9a01-5305a0009596", "95/96",     "1995-00",
     "1995/96",       "1995_96 - SWOS 95_96",     "1111100", "Amiga, 1995"),
    ("9596ece", "orig-9596ece", "6f1c2a50-94d1-4c3e-9a01-5305a0959600", "95/96 ECE", "1995-01",
     "1995/96 ECE",   "1995_96 - SWOS 95_96 European Championship Edition", "1111100",
     "European Championship Edition, Amiga, 1996"),
    ("xbla",    "orig-xbla",    "6f1c2a50-94d1-4c3e-9a01-5305a0002008", "XBLA",      "1996-50",
     "1996/97 XBLA",  "1996_97 - SWOS XBLA",      "1111111",
     "Xbox Live Arcade, 2008: 96/97's teams under made-up names"),
    ("moon",    "orig-moon",    "6f1c2a50-94d1-4c3e-9a01-5305a000600e", "MOON",      "2001-00",
     "2001 AD MOON",  "1994_95 - SWOS MOON",      "1111100",
     "Sensible World of Moon Soccer, the demo on Amiga Action's cover disk, issue 65, 1994: "
     "England, Italy and Scotland, their names as the demo had them"),
]


# The demo's own club: MOON's file holds it scrambled (GRRH XQCNHG, England's 24th, MOON LEAGUE),
# the demo names it MOON UNITED when the player takes it over -- its squad screen and its
# welcome say so. The package names it so.
kMoonUnited = ("data_json/teams/ENGLAND.json", 23, "GRRH XQCNHG", "MOON UNITED")


def moon_united(body):
    """MOON's England file with the demo's club named MOON UNITED (kMoonUnited)."""
    d = json.loads(body)
    for t in d["teams"]:
        if t["team"]["team_ordinal"] == kMoonUnited[1] and t["team"]["team_name"] == kMoonUnited[2]:
            t["team"]["team_name"] = kMoonUnited[3]
            return json.dumps(d, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    sys.exit("make_originals_package: no %s in MOON's %s" % (kMoonUnited[2], kMoonUnited[0]))


def release_name(label):
    """The readme's first line: the release's full name -- MOON's is the demo's own."""
    return "Sensible World of Moon Soccer" if label == "MOON" else "Sensible World of Soccer %s" % label


def long_label(label):
    """An original's long name, for the lists that have room (OPTIONS -> WORLD): the release's
    name. The short one, "season_label", stays where it is tight (the WORLD row, SEASON START's
    field): "V0.9" there, "SWOS V0.9" here."""
    return {"MOON": "MOON SOCCER", "XBLA": "SWOS (XBLA)"}.get(label, "SWOS %s" % label)


BASE = ("9697", "orig-9697", "96/97", "1996-00", "1996/97", "Amiga and PC DOS, 1996")


SWOS_EU = os.environ.get("SWOS_EU_DATA", "https://swos.eu/data/amiga")
ORIGINALS_URL = os.environ.get("SWOS_ORIGINALS_URL",
                               "http://www.sensiblesoccer.de/swos2020/dlc/swosutd/vanilla/SWOS-United-Originals.zip")
REFERENCE = "9697"                  # 96/97: which teams of the others are 96/97's own

# ---- MOON: the demo's names (Sensible World of Moon Soccer, Amiga Action 65's cover disk, 1994) ----
#
# The demo kept 96/97's world and renamed three of its countries planets -- England MOON, Italy
# MERCURY, Scotland VENUS --, Europe the MILKY WAY and the world the UNIVERSE; every other country
# and continent it showed scrambled (each letter seven on, A never shown: ALBANIA HSIHUPH) and
# would not open. Its names are the moon's translations (data_json/translations/<lang>.json, a team
# database's renames: src/translations.c), the same in every language but the transfer market's
# sentences, English as the demo had them. The scrambled names are made here; which countries open
# is the game's (src/moon_world.c).
kMoonCountries = {                      # (symbol: name, adjective)
    "_aEngland": ("MOON", "MOON"), "_aEngland_0": ("MOON", "MOON"),
    "_aItaly": ("MERCURY", "MERCURY"), "_aScotland": ("VENUS", "VENUS"),
    "_aEurope": ("MILKY WAY", "EUROPEAN"),
}
kMoonStrings = {                        # (the leagues and cups of the three, the world's)
    "_aPremierLeague": "MOON PREMIER", "_aPremier": "MOON PREMIER",
    "_aDivisionOne": "MOON LEAGUE", "_aDivisionTwo": "PLUTO LEAGUE",
    "_aDivisionThree": "SATURN LEAGUE",
    "_aCup_4": "SUN CUP", "_aCup_5": "SUN CUP", "_aLeagueCup": "JUPITER CUP",
    "_aLeagueCup_0": "JUPITER CUP",
    "_aSerieA": "MERCURY A", "_aSerieB": "MERCURY B", "_aCoppaItalia": "MERCURY CUP",
    "_aCoppa": "MERCURY CUP",
    "_aCup_6": "VENUS CUP", "_aCup_7": "VENUS CUP",
    "_aEuropeanChampi_1": "MILKY WAY CUP", "_aEuropeanCup": "GALAXY CUP",
    "_aLeagueCup_1": "NEPTUNE CUP", "_aLeagueCup_2": "NEPTUNE CUP",
    "_aEuropeanCupWin": "SATURN CUP", "_aEuroCwCup": "SATURN CUP",
    "_aEufaCup": "MARS CUP", "_aEufaCup_0": "MARS CUP",
    "_aDiv1Playoffs": "MOON PLAYOFFS",
    "_aWorldCup": "UNIVERSE CHAMPIONSHIP",
    "_aWorld": "UNIVERSE", "_aWorld_0": "UNIVERSE", "_aWorld_1": "\u00ffUNIVERSE",
}
kMoonMarket = {                         # (English only: the other languages keep their sentences)
    "_aPlayersOnDomes": "PLAYERS ON MOON MARKET", "_aPlayersOnForei": "PLAYERS ON UNIVERSE MARKET",
    "_aViewDomesticPl": "VIEW MOON TRANSFER MARKET", "_aViewForeignPla": "VIEW UNIVERSE PLAYER MARKET",
    "_aBuyOtherDomest": "BUY MOON PLAYER", "_aBuyOtherForeig": "BUY ALIEN PLAYER",
}
kLanguages = ("en", "de", "es", "fr", "it", "nl")


def moon_scramble(text):
    """The demo's cipher: each letter seven on, past Z from B (A is never shown)."""
    out = []
    for ch in text:
        if "A" <= ch <= "Z":
            n = ord(ch) - 65 + 7
            out.append(chr(65 + (n if n < 26 else n - 25)))
        else:
            out.append(ch)
    return "".join(out)


def moon_codes():
    """The game's nationality codes (src/swos_data_bulk_imports.c _shortCountryNames), in order."""
    import re
    src = open(os.path.join(REPO, "src", "swos_data_bulk_imports.c"), encoding="latin-1").read()
    body = src[src.index("_shortCountryNames[NATIONALITY_CODES * 3] ="):]
    body = body[:body.index(";")]
    return "".join(re.findall(r'"([^"]*)"', body))


def moon_teamdb(body):
    """MOON's teamdb.json with the demo's nationality codes: each one scrambled (ENG LUN, SCO ZJV)."""
    m = json.loads(body)
    codes = moon_codes()
    m["nationality_codes"] = {str(i): moon_scramble(codes[i * 3:i * 3 + 3])
                              for i in range(len(codes) // 3)}
    return (json.dumps(m, indent=1, ensure_ascii=False) + "\n").encode("utf-8")


def moon_translations(game_translations):
    """{lang: json bytes}: the planets, the demo's names, every other country scrambled."""
    files = {}
    for lang in kLanguages:
        with open(os.path.join(game_translations, lang + ".json"), encoding="utf-8") as f:
            game = json.load(f)
        countries = {}
        for sym, pair in sorted(game.get("countries", {}).items()):
            if sym in kMoonCountries:
                countries[sym] = list(kMoonCountries[sym])
            elif isinstance(pair, list) and len(pair) == 2 and len(pair[0]) > 1 and \
                    "LOSE" not in pair[0] and sym not in ("_aCustom", "_aEditedCustoms"):
                countries[sym] = [moon_scramble(pair[0]), moon_scramble(pair[1])]
        strings = {k: v.replace("\\u00ff", "\u00ff") for k, v in kMoonStrings.items()}
        if lang == "en":
            strings.update(kMoonMarket)
        files[lang] = (json.dumps({"strings": strings, "countries": countries}, indent=1,
                                  ensure_ascii=False) + "\n").encode("utf-8")
    return files


# MOON's data is 1994/95's (its clubs: V0.9's names scrambled, in V0.9's order, eleven of Italy's
# squads V0.9's to the player; a state from before V0.9's release, the rest re-rated): every file
# the demo did not have is made from V0.9's (kMoonBase), as are the season's rules (kOriginals:
# 1994_95, V0.9's fixes).
kMoonBase = "originals/orig-v09/"

# MOON's national teams: the demo had none, and a world without its own national files plays
# 96/97's (src/save_format_json.c world_national_count) -- real squads among the moon's scrambled
# clubs. MOON's are V0.9's, each planet's (England MOON, Italy MERCURY, Scotland VENUS) picked
# from its own clubs: for each place of V0.9's squad, its position, the best of the planet's
# players of that nationality not picked yet (by price, then skills; any position when none is
# left); every other country's names scrambled as the demo scrambled its countries
# (moon_scramble), the coaches too. Kits, tactics and the squads' shape are V0.9's.
kMoonNationals = {"ENGLAND": ("MOON", "ENGLAND.json"), "ITALY": ("MERCURY", "ITALY.json"),
                  "SCOTLAND": ("VENUS", "SCOTLAND.json")}
kNationalFiles = ("EUROPE", "AFRICA", "SOUTH_AMERICA", "NORTH_AMERICA", "ASIA", "OCEANIA")


# V0.9 numbers the nationalities its own way from the Americas on (every release after it as 96/97,
# whose list the game shows): its Brazilians showed as BOL. Each of V0.9's players is given 96/97's
# number (v09_nationalities) -- in its team files, its cups' .TMD and its pool, so MOON's copies of
# them too. Found by the national squads (a squad's usual number, V0.9's and 96/97's), the rest by
# who the players are; the numbers not listed are the same in both.
kV09Nationalities = {
     67:  68,   # ARG: ARGENTINA's squad
     68:  69,   # BOL: BOLIVIA's squad
     69:  70,   # BRA: BRAZIL's squad
     70:  71,   # CHL: CHILE's squad
     71:  72,   # COL: COLOMBIA's squad
     72:  73,   # ECU: ECUADOR's squad
     73:  74,   # PAR: PARAGUAY's squad
     74:  75,   # SUR: SURINAM's squad
     75:  76,   # URU: PAZ, BARBAT (Uruguayans)
     76:  77,   # VNZ: the Venezuelan clubs
     77:  78,   # GUY: GUYANA's squad
     78:  79,   # PER: PERU's squad
     79:  80,   # ALG: ALGERIA's squad
     80:  81,   # SAF: SOUTH AFRICA's squad
     81:  82,   # BOT: BOTSWANA's squad
     82:  83,   # BFS: BURKINA FASO's squad
     83:  84,   # BUR: BURUNDI's squad
     84:  85,   # LES: LESOTHO's squad
     85:  86,   # ZAI: BULAYIMA, KAMBALE (Zaire)
     86:  87,   # ZAM: ZAMBIA's squad
     87:  88,   # GHA: GHANA's squad
     88:  89,   # SEN: SENEGAL's squad
     89:  90,   # CIV: IVORY COAST's squad
     90:  91,   # TUN: TUNISIA's squad
     91:  92,   # MLI: MALI's squad
     93:  94,   # CMR: CAMEROON's squad
     94:  95,   # CHD: N'DORAM (Chad)
     95:  96,   # UGA: UGANDA's squad
     96:  97,   # LIB: LIBERIA's squad
     97:  98,   # MOZ: MOZAMBIQUE's squad
     98:  99,   # KEN: KENYA's squad
     99: 100,   # SUD: SUDAN's squad
    100: 101,   # SWA: SWAZILAND's squad
    101: 102,   # ANG: ANGOLA's squad
    102: 103,   # TOG: TOGO's squad
    103: 104,   # ZIM: ZIMBABWE's squad
    104: 105,   # EGY: EGYPT's squad
    105: 106,   # TAN: TANZANIA's squad
    106: 107,   # NIG: NIGERIA's squad
    107: 108,   # ETH: ETHIOPIA's squad
    108: 109,   # GAB: GABON's squad
    109: 110,   # SIE: SIERRA LEONE's squad
    110: 111,   # BEN: BENIN's squad
    111: 112,   # CON: CONGO's squad
    112: 113,   # GUI: GUINEA's squad
    113: 110,   # SIE: WURIE, KANU (Sierra Leone)
    114: 115,   # MAR: MOROCCO's squad
    115: 116,   # GAM: CORR (Gambia)
    116: 118,   # JAP: JAPAN's squad
    117: 119,   # TAI: TAIWAN's squad
    118: 120,   # IND: INDONESIA's squad
    119: 121,   # BAN: BANGLADESH's squad
    120: 122,   # BRU: BRUNEI's squad
    121: 123,   # IRA: IRAQ's squad
    122: 124,   # JOR: JORDAN's squad
    123: 125,   # SRI: SRI LANKA's squad
    124: 126,   # SYR: SYRIA's squad
    125: 127,   # KOR: SOUTH KOREA's squad
    126: 128,   # IRN: JANFARA (Iran)
    127: 129,   # VIE: VIETNAM's squad
    128: 130,   # MLY: MALAYSIA's squad
    129: 131,   # SAU: SAUDI ARABIA's squad
    130: 132,   # YEM: YEMEN's squad
    131: 133,   # KUW: KUWAIT's squad
    132: 134,   # LAO: LAOS's squad
    133: 135,   # NKR: NORTH KOREA's squad
    134: 136,   # OMA: OMAN's squad
    135: 137,   # PAK: PAKISTAN's squad
    136: 138,   # PHI: PHILIPPINES's squad
    137: 139,   # CHI: CHINA's squad
    138: 140,   # SGP: SINGAPORE's squad
    139: 141,   # MAU: MAURITIUS's squad
    140: 142,   # MYA: MYANMAR's squad
    141: 143,   # PAP: PAPUA NEW GUINEA's squad
    142: 144,   # TAD: SHIRINBEKOV, MANDREKO (Tajiks)
    143: 145,   # UZB: SHKVYRIN (Uzbek)
    144: 148,   # AUS: AUSTRALIA's squad
    145: 149,   # NZL: NEW ZEALAND's squad
    146: 150,   # FIJ: FIJI's squad
    147: 151,   # SOL: SOLOMON ISLANDS's squad
    148: 113,   # GUI: SIDIBE, in GUINEA's squad
    149: 117,   # MLW: MALAWI's squad
    150:  81,   # SAF: SITHOLE, at a South African club
    151: 118,   # JAP: MIURA (Japan)
    152:  51,   # CRC: COSTA RICA's squad
    153: 146,   # QAT: QATAR's squad
    155:  67,   # SVC: ST. VINCENT's squad
    156:  77,   # VNZ: VENEZUELA's squad
    157: 147,   # UAE: UNITED ARAB EMIS's squad
    158:  39,   # SVK: MOLNAR, in SLOVAKIA's squad
}


def v09_nationalities(entries):
    """{zip name: bytes}: V0.9's files with its players' nationalities as 96/97 numbers them."""
    def nat(v):                                 # (the JSON's int8, as the game's byte)
        to = kV09Nationalities.get(v & 255, v & 255)
        return to - 256 if v < 0 and to > 127 else to
    out = {}
    base = "originals/orig-v09/"
    for name, body in entries.items():
        if not name.startswith(base):
            continue
        rel = name[len(base):]
        if rel.startswith("data_json/teams/") and rel.endswith(".json"):
            doc = json.loads(body)
            for t in doc.get("teams", []):
                for pl in t.get("players", []):
                    pl["nationality"] = nat(pl["nationality"])
            for pl in doc.get("players", []):
                pl["nationality"] = nat(pl["nationality"])
            out[name] = json.dumps(doc, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
        elif rel.startswith("data/") and (rel.endswith(".TMD") or rel == "data/POOLPLYR.DAT"):
            b = bytearray(body)
            if rel.endswith(".TMD"):            # (teams of 684 bytes: 76 of the team, 16 players of 38)
                spots = [t * 684 + 76 + k * 38 for t in range(len(b) // 684) for k in range(16)]
            else:                               # (58 bytes a player: his team's 20, then his own 38)
                spots = [r * 58 + 20 for r in range(len(b) // 58)]
            for at in spots:
                b[at] = kV09Nationalities.get(b[at], b[at])
            out[name] = bytes(b)
    return out


# The demo numbers the nationalities its own way too, from 47 on (its SWOS2's list, read from the
# ADF, below): its planets' clubs' Americans showed as HON, their Brazilians as BAR. Each of the
# three demo files' players is given the number 96/97 gives the same code (demo_nationalities).
kDemoCodes = ("ALBAUTBELBULCROCYPTCHDENENGESTFARFINFRAGERGREHUNISLISRITALATLITLUXMLTHOLNIRNORPOLPOR"
              "ROMRUSSMRSCOSLOSWETURUKRWALYUGBLSSVKESPARMBOSAZBGEOSUIIRLCRCSALGUAHONBHMMEXPANUSABAH"
              "NICBERJAMTRICANBARELSARGBOLBRACHLCOLECUPARSURURUVNZGUYPERALGSAFBOTBFSBURLESZAIZAMGHA"
              "SENCIVTUNMLIMDGCMRCHDUGALIBMOZKENSUDSWAANGTOGZIMEGYTANNIGETHGABSIEJAPTAIINDBANBRUIRA"
              "JORSRISYRKORIRNVIEMLYSAUYEMKUWLAONKROMAPAKPHICHISGPAUSNZLFIJSOLBENCONCOSCUSMAUMYAPAP"
              "GATSOUSVGGUISRLMARMACSKLVKANARTADUZBMCC")
kDemoFiles = ("ENGLAND", "ITALY", "SCOTLAND")


def demo_nationalities(entries):
    """{zip name: bytes}: MOON's three demo team files with 96/97's nationality numbers."""
    codes = moon_codes()
    game = [codes[i:i + 3] for i in range(0, len(codes), 3)]
    demo = [kDemoCodes[i:i + 3] for i in range(0, len(kDemoCodes), 3)]
    out = {}
    for f in kDemoFiles:
        name = "originals/orig-moon/data_json/teams/%s.json" % f
        doc = json.loads(entries[name])
        for t in doc["teams"]:
            for pl in t["players"]:
                n = pl["nationality"] & 255
                code = demo[n] if n < len(demo) else None
                if code is None or code not in game:
                    sys.exit("make_originals_package: %s: nationality %d (%s) not in 96/97's list" %
                             (f, n, code))
                to = game.index(code)
                pl["nationality"] = to - 256 if pl["nationality"] < 0 and to > 127 else to
        out[name] = json.dumps(doc, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    return out


def moon_nationals(entries, mod_uuid):
    """{zip name: json bytes}: MOON's six national files, from V0.9's (entries) and its clubs."""
    import uuid
    sys.path.insert(0, os.path.join(REPO, "scripts"))
    from assign_team_uuids import checksum, SKILLS
    ns = uuid.UUID(mod_uuid)
    out = {}
    for cont in kNationalFiles:
        src = kMoonBase + "data_json/teams/%s.json" % cont
        if src not in entries:
            sys.exit("make_originals_package: no %s for MOON's national teams" % src)
        doc = json.loads(entries[src])
        for t in doc["teams"]:
            team = t["team"]
            name = team["team_name"].strip()
            team["coach_name"] = moon_scramble(team["coach_name"])
            if name not in kMoonNationals:
                team["team_name"] = moon_scramble(team["team_name"])
                for pl in t["players"]:
                    pl["player_name"] = moon_scramble(pl["player_name"])
                continue
            planet, clubs = kMoonNationals[name]
            nat = max(set(p["nationality"] for p in t["players"]),
                      key=lambda n: sum(p["nationality"] == n for p in t["players"]))
            club = json.loads(entries["originals/orig-moon/data_json/teams/" + clubs])
            pool = [p for c in club["teams"] for p in c["players"] if p["nationality"] == nat]
            pool.sort(key=lambda p: (-p["price"], -sum(p[k] for k in SKILLS), p["player_name"]))
            if len(pool) < len(t["players"]):
                sys.exit("make_originals_package: %s has %d players of its own, not %d" %
                         (planet, len(pool), len(t["players"])))
            taken = set()
            squad = []
            for i, old in enumerate(t["players"]):
                pick = next((k for k, p in enumerate(pool) if k not in taken and p["position"] == old["position"]),
                            None)
                if pick is None:
                    pick = next(k for k in range(len(pool)) if k not in taken)
                taken.add(pick)
                pl = dict(old)                       # (its place's fields: shirt, the season's zeros)
                for k in ("player_name", "position", "face", "price") + tuple(SKILLS):
                    pl[k] = pool[pick][k]
                pl["uuid"] = str(uuid.uuid5(ns, "team/%d/%d/player/%d" % (team["country_number"],
                                                                          team["team_ordinal"], i)))
                squad.append(pl)
            t["players"] = squad
            team["team_name"] = planet
            t["uuid"] = str(uuid.uuid5(ns, "team/%d/%d" % (team["country_number"], team["team_ordinal"])))
            t["checksum"] = checksum(squad)
        out["originals/orig-moon/data_json/teams/%s.json" % cont] = \
            json.dumps(doc, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    return out


# MOON's universe: the demo had three countries, and every other would play 96/97's clubs -- real
# names among the moon's (the MILKY WAY CUP's opponents, the universe market). MOON's own copies of
# V0.9's other club files, the European cups' draw lists (data/*.TMD) and the pool
# (data/POOLPLYR.DAT), every club's, coach's and player's name scrambled as the demo scrambled its
# countries (moon_scramble); a planet's club in a cup list is MOON's own of the same place (its
# name, coach and squad), a pool player of one its club's name. Only names change: the checksums,
# and so the ids, stay V0.9's.
kMoonClubSkip = ("CUSTOM", "EUROCUP", "EUROCWC", "UEFACUP", "POOLPLYR") + tuple(kNationalFiles)


def moon_universe(entries):
    """{zip name: bytes}: MOON's scrambled copies of V0.9's other clubs, cup lists and pool."""
    import tempfile
    sys.path.insert(0, os.path.join(REPO, "scripts"))
    import swos_team_file as tf
    base, moon = kMoonBase, "originals/orig-moon/"
    planets = {}                                # (country, ordinal): MOON's club
    by_number = {}                              # global team number: MOON's club's name
    for clubs in [v[1] for v in kMoonNationals.values()]:
        doc = json.loads(entries[moon + "data_json/teams/" + clubs])
        for t in doc["teams"]:
            planets[(t["team"]["country_number"], t["team"]["team_ordinal"])] = t
            by_number[t["team"]["global_team_number"]] = t["team"]["team_name"]
    countries = {c for c, o in planets}

    def scramble_team(team):
        team["team_name"] = moon_scramble(team["team_name"])
        team["coach_name"] = moon_scramble(team["coach_name"])

    out = {}
    prefix = base + "data_json/teams/"
    for name in sorted(n for n in entries if n.startswith(prefix)):
        stem = os.path.splitext(name[len(prefix):])[0]
        if stem in kMoonClubSkip or moon + "data_json/teams/" + stem + ".json" in entries:
            continue
        doc = json.loads(entries[name])
        if doc.get("type") != "team" or doc.get("country") in countries:
            continue
        for t in doc["teams"]:
            scramble_team(t["team"])
            for pl in t["players"]:
                pl["player_name"] = moon_scramble(pl["player_name"])
        out[moon + "data_json/teams/" + stem + ".json"] = \
            json.dumps(doc, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    work = tempfile.mkdtemp(prefix="moon-")
    try:
        for f in ("EUROCUP.TMD", "EUROCWC.TMD", "UEFACUP.TMD", "POOLPLYR.DAT"):
            path = os.path.join(work, f)
            with open(path, "wb") as o:
                o.write(entries[base + "data/" + f])
            d = tf.file_to_dict(path)
            if d["type"] == "tmd":
                for t in d["teams"]:
                    own = planets.get((t["team"]["country_number"], t["team"]["team_ordinal"]))
                    if own:
                        t["team"]["team_name"] = own["team"]["team_name"]
                        t["team"]["coach_name"] = own["team"]["coach_name"]
                        for pl, mine in zip(t["players"], own["players"]):
                            for k in ("player_name", "nationality", "position", "face", "price",
                                      "passing", "velocity", "heading", "tackling", "control", "speed",
                                      "finishing"):
                                pl[k] = mine[k]
                    else:
                        scramble_team(t["team"])
                        for pl in t["players"]:
                            pl["player_name"] = moon_scramble(pl["player_name"])
            else:
                for pp in d["players"]:
                    pp["team_name"] = by_number.get(pp["team_id"], moon_scramble(pp["team_name"]))
                    pp["player"]["player_name"] = moon_scramble(pp["player"]["player_name"])
            out[moon + "data/" + f] = bytes(tf.dict_to_blob(d))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    return out


# MOON's pitch and menu music, the demo's own (src/moon_world.c): from its disk, an ADF (Amiga
# OFS) or a zip holding one -- --moon-demo. In the package as originals/orig-moon/moon/<file>,
# unpacked (RNC).
kMoonDemoFiles = [("grafs", "SWCPITCH.MAP"), ("sound", "MENMUSIC.MOD")]


def adf_files(adf, wanted):
    """{(dir, name): bytes} of `wanted` from an Amiga OFS floppy image (case-blind)."""
    import struct
    blk = lambda n: adf[n * 512:(n + 1) * 512]
    be = lambda b, o: struct.unpack(">I", b[o:o + 4])[0]
    name = lambda b: b[433:433 + b[432]].decode("latin-1").upper()
    if adf[:3] != b"DOS" or adf[3] & 1:
        raise ValueError("not an OFS disk (%r)" % adf[:4])

    def entries(n):                         # a directory's blocks, through its hash chains
        d = blk(n)
        for k in range(72):
            e = be(d, 24 + 4 * k)
            while e:
                b = blk(e)
                yield name(b), e, struct.unpack(">i", b[508:512])[0]
                e = be(b, 496)

    def read(n):                            # a file's bytes: its data blocks, 488 bytes each
        h = blk(n)
        size, out, d = be(h, 324), bytearray(), be(h, 16)
        while d and len(out) < size:
            b = blk(d)
            out += b[24:24 + be(b, 12)]
            d = be(b, 16)
        return bytes(out[:size])

    found = {}
    for dname, dn, dtype in entries(880):
        for want_dir, want in wanted:
            if dtype == 2 and dname == want_dir.upper():
                for fname, fn, ftype in entries(dn):
                    if ftype == -3 and fname == want.upper():
                        found[(want_dir, want)] = read(fn)
    return found


def moon_demo_files(path):
    """The demo's pitch and music, unpacked: {name: bytes}."""
    sys.path.insert(0, os.path.join(REPO, "scripts"))
    from swos_team_file import rnc_unpack
    if zipfile.is_zipfile(path):
        z = zipfile.ZipFile(path)
        adfs = [n for n in z.namelist() if n.lower().endswith(".adf")]
        if not adfs:
            raise ValueError("%s holds no .adf" % path)
        adf = z.read(adfs[0])
    else:
        with open(path, "rb") as f:
            adf = f.read()
    got = adf_files(adf, kMoonDemoFiles)
    missing = [n for d, n in kMoonDemoFiles if (d, n) not in got]
    if missing:
        raise ValueError("%s: no %s -- not the Moon demo's disk?" % (path, ", ".join(missing)))
    return {n: (rnc_unpack(b) if b[:3] == b"RNC" else b) for (d, n), b in got.items()}


def server_file(url, timeout=30):
    """(ETag, Last-Modified as a timestamp or None) of the server's package, or None."""
    import email.utils
    import urllib.request
    req = urllib.request.Request(url, method="HEAD", headers={"User-Agent": "swos-united-build"})
    try:
        with urllib.request.urlopen(req, timeout=timeout) as r:
            etag = r.headers.get("ETag") or ""
            mod = r.headers.get("Last-Modified")
            when = email.utils.parsedate_to_datetime(mod).timestamp() if mod else None
            return etag + "|" + (r.headers.get("Content-Length") or ""), when
    except Exception:
        return None


def whole(path):
    """True when `path` is a package with every original in it -- and MOON whole: its translations
    and the demo's pitch and music (kMoonDemoFiles), its national teams (moon_nationals). A package
    made before those (2026-12-10, 2026-12-11) is no package any more: --fetch takes the server's
    again, so a build never ships MOON without its names, pitch, music and national teams."""
    try:
        names = set(zipfile.ZipFile(path).namelist())
    except (OSError, zipfile.BadZipFile):
        return False
    moon = ["originals/orig-moon/data_json/translations/en.json"] + \
           ["originals/orig-moon/moon/%s" % f for d, f in kMoonDemoFiles] + \
           ["originals/orig-moon/data_json/teams/%s.json" % c for c in kNationalFiles] + \
           ["originals/orig-moon/data_json/teams/GERMANY.json", "originals/orig-moon/data/POOLPLYR.DAT"]
    return all("originals/%s/mod.json" % o[1] in names for o in kOriginals + [BASE]) and \
        all(m in names for m in moon)


def download(url, dest, timeout=60):
    import urllib.request
    req = urllib.request.Request(url, headers={"User-Agent": "swos-united-build"})
    with urllib.request.urlopen(req, timeout=timeout) as r, open(dest, "wb") as f:
        shutil.copyfileobj(r, f)


def fetch_release(folder, dest):
    """A release's data folder from swos.eu (its index page lists the files)."""
    import re
    import urllib.request
    base = "%s/%s/" % (SWOS_EU.rstrip("/"), folder)
    req = urllib.request.Request(base, headers={"User-Agent": "swos-united-build"})
    page = urllib.request.urlopen(req, timeout=60).read().decode("latin-1")
    files = sorted(set(f for f in re.findall(r'href="([^"/?]+)"', page)
                       if re.fullmatch(r"(TEAM\.\d{3}|[A-Z]+\.TMD|POOLPLYR\.DAT)", f, re.I)))
    if not any(f.upper().startswith("TEAM.") for f in files):
        raise ValueError("%s lists no TEAM.NNN" % base)
    os.makedirs(dest)
    for f in files:
        download(base + f, os.path.join(dest, f))


def reference_teams(data_9697, out_dir):
    """96/97's teams as the converter compares with: a country's file by the game's name, each team
    its country, ordinal and checksum (scripts/assign_team_uuids.py's)."""
    sys.path.insert(0, os.path.join(REPO, "scripts"))
    import swos_team_file as tf
    from assign_team_uuids import checksum
    os.makedirs(out_dir)
    for f in sorted(os.listdir(data_9697)):
        if not (f.upper().startswith("TEAM.") and f[5:].isdigit()):
            continue
        d = tf.file_to_dict(os.path.join(data_9697, f))
        c = int(f[5:])
        teams = [{"checksum": checksum(t["players"]),
                  "team": {"country_number": t["team"]["country_number"],
                           "team_ordinal": t["team"]["team_ordinal"]}} for t in d.get("teams", [])]
        with open(os.path.join(out_dir, tf.country_name(c) + ".json"), "w") as o:
            json.dump({"type": "team", "country": c, "teams": teams}, o)


def base_9697(data, entries):
    """96/97's own: the release's files, and the setup's JSON of them byte for byte (the country's
    name, derived ids and checksums first: scripts/assign_team_uuids.py, json indent 2, no newline)."""
    sys.path.insert(0, os.path.join(REPO, "scripts"))
    import swos_team_file as tf
    from assign_team_uuids import team_uuid, player_uuid, checksum, with_checksum, with_uuid_first
    folder, slug, label, sort, title, about = BASE
    root = "originals/%s/" % slug
    n = 0
    for f in sorted(os.listdir(data)):
        u = f.upper()
        if not (re.fullmatch(r"TEAM\.\d{3}", u) or u.endswith(".TMD") or u == "POOLPLYR.DAT"):
            continue
        path = os.path.join(data, f)
        entries[root + "data/" + u] = open(path, "rb").read()
        d = tf.file_to_dict(path)
        if d.get("type") == "team":
            d["country_name"] = tf.country_name(d["country"])
            name = d["country_name"] + ".json"
            for i, e in enumerate(d["teams"]):
                c, o = e["team"]["country_number"], e["team"]["team_ordinal"]
                for p, pl in enumerate(e["players"]):
                    e["players"][p] = with_uuid_first(pl, player_uuid(c, o, p))
                e = with_uuid_first(e, team_uuid(c, o))
                d["teams"][i] = with_checksum(e, checksum(e["players"]))
        else:
            name = os.path.splitext(u)[0] + ".json"
        entries[root + "data_json/teams/" + name] = json.dumps(d, indent=2).encode("utf-8")
        n += 1
    entries[root + "mod.json"] = (json.dumps({
        "id": slug, "name": "SWOS %s" % label, "title": "SWOS %s" % label, "author": "Sensible Software",
        "about": "SWOS %s's team database (%s), as released: the game's own data." % (label, about),
        "season_label": label, "season_long": long_label(label), "season_sort": sort,
        "season_title": title}, indent=1) + "\n").encode("utf-8")
    entries[root + "readme.txt"] = ("Sensible World of Soccer %s\n\n%s.\n\nThe team database as Sensible "
                                    "Software released it: the game's own 96/97.\n" % (label, about)).encode("utf-8")
    print("  %-10s %-14s %4d file(s)" % (label, slug, n))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--data", help="the releases' data folders (v0.9, v1.0, ... xbla, 9697); "
                                   "default: swos.eu's")
    ap.add_argument("--moon-demo", default=os.environ.get("SWOS_MOON_DEMO"),
                    help="the Moon demo's disk (Amiga Action 65's cover disk, 1994): its .adf, or a zip "
                         "with it -- MOON's crater pitch and menu music (default $SWOS_MOON_DEMO; "
                         "without it MOON plays on the normal pitch to the normal music)")
    ap.add_argument("--teams", help="the game's 96/97 team JSON (default: made from the release 9697)")
    ap.add_argument("--out", default=os.path.join(REPO, "dist", "SWOS-United-Originals.zip"))
    ap.add_argument("--fetch", action="store_true",
                    help="keep --out when whole, else download it, else make it from swos.eu")
    a = ap.parse_args()
    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)

    if a.fetch:
        etag_file = a.out + ".etag"
        if whole(a.out):
            server = server_file(ORIGINALS_URL)
            noted = open(etag_file).read().strip() if os.path.exists(etag_file) else None
            if server is None:
                print("originals: %s (the server not reached: kept)" % os.path.relpath(a.out, REPO))
                return
            if noted == server[0]:
                print("originals: %s (the server's, unchanged)" % os.path.relpath(a.out, REPO))
                return
            if noted is None and server[1] is not None and os.path.getmtime(a.out) >= server[1]:
                print("originals: %s (made here, newer than the server's)" % os.path.relpath(a.out, REPO))
                return
            print("originals: the server's package changed -- downloading it again")
        try:
            server = server_file(ORIGINALS_URL)
            download(ORIGINALS_URL, a.out + ".part")
            if whole(a.out + ".part"):
                os.replace(a.out + ".part", a.out)
                if server:
                    with open(etag_file, "w") as f:
                        f.write(server[0] + "\n")
                print("originals: %s (from %s)" % (os.path.relpath(a.out, REPO), ORIGINALS_URL))
                return
            print("make_originals_package: %s is no package of the originals" % ORIGINALS_URL, file=sys.stderr)
        except Exception as e:      # (not there yet, or the server down: made from swos.eu)
            print("make_originals_package: %s: %s -- made from swos.eu" % (ORIGINALS_URL, e), file=sys.stderr)
        if os.path.exists(a.out + ".part"):
            os.remove(a.out + ".part")
        if whole(a.out):
            print("originals: %s (the server's not downloaded: kept)" % os.path.relpath(a.out, REPO))
            return
        a.data = None

    sys.path.insert(0, CONVERTER)
    import dlc2020_to_mods as conv              # (its convert_teamdb, as for any team database)

    work = tempfile.mkdtemp(prefix="originals-")
    tmp = a.out + ".part"
    try:
        releases = a.data
        if not releases:                        # (swos.eu's: the tactics editor's)
            releases = os.path.join(work, "releases")
            for folder in [o[0] for o in kOriginals] + [REFERENCE]:
                print("  %s/%s/" % (SWOS_EU, folder))
                fetch_release(folder, os.path.join(releases, folder))
        if a.teams:
            conv.SHIPPED_TEAMS = a.teams
        else:
            if not os.path.isdir(os.path.join(releases, REFERENCE)):
                sys.exit("make_originals_package: no %s (96/97's teams) -- or give --teams" %
                         os.path.join(releases, REFERENCE))
            conv.SHIPPED_TEAMS = os.path.join(work, "reference")
            reference_teams(os.path.join(releases, REFERENCE), conv.SHIPPED_TEAMS)
        entries = {}
        base_9697(os.path.join(releases, REFERENCE), entries)
        for folder, slug, uid, label, sort, title, ctitle, fixes, about in kOriginals:
            src = os.path.join(releases, folder)
            if not os.path.isdir(src):
                sys.exit("make_originals_package: no %s" % src)
            data = os.path.join(work, folder)
            shutil.copytree(src, data)
            with open(os.path.join(data, "career.opt"), "w") as f:
                f.write(fixes + "\n")
            readme = os.path.join(work, folder + ".txt")
            with open(readme, "w", encoding="utf-8") as f:
                f.write("%s\n\n%s.\n\nThe team database as Sensible Software released it.\n" %
                        (release_name(label), about))
            row = {"title": ctitle, "author": "Sensible Software", "version": "1.0", "desc": ""}
            registry = {"teamdb/" + ctitle: {"uuid": uid, "slug": slug}}
            conv_out = os.path.join(work, "out-" + folder)
            entry, placed, notes = conv.convert_teamdb(row, data, conv_out, registry, None,
                                                       "https://localhost", REPO, readme=readme)
            z = zipfile.ZipFile(os.path.join(conv_out, "teamdb", slug + ".zip"))
            for info in z.infolist():
                if info.is_dir():
                    continue
                body = z.read(info.filename)
                if info.filename == "mod.json":
                    m = json.loads(body)
                    m["name"] = "SWOS %s" % label
                    m["title"] = "SWOS %s" % label
                    m["about"] = "SWOS %s's team database (%s), as released." % (label, about)
                    m.pop("swos2020", None)
                    m.update({"season_label": label, "season_long": long_label(label),
                              "season_sort": sort, "season_title": title})
                    body = (json.dumps(m, indent=1, ensure_ascii=False) + "\n").encode("utf-8")
                if slug == "orig-moon" and info.filename == kMoonUnited[0]:
                    body = moon_united(body)
                if slug == "orig-moon" and info.filename == "data_json/teamdb.json":
                    body = moon_teamdb(body)
                entries["originals/%s/%s" % (slug, info.filename)] = body
            if slug == "orig-v09":
                entries.update(v09_nationalities(entries))
            if slug == "orig-moon":
                entries.update(demo_nationalities(entries))
            if slug == "orig-moon" and a.moon_demo:
                for fname, body in sorted(moon_demo_files(a.moon_demo).items()):
                    entries["originals/orig-moon/moon/%s" % fname] = body
            elif slug == "orig-moon":
                print("make_originals_package: no --moon-demo: MOON without its pitch and music",
                      file=sys.stderr)
            if slug == "orig-moon":
                entries.update(moon_nationals(entries, uid))
                entries.update(moon_universe(entries))
                for lang, body in moon_translations(os.path.join(REPO, "bin", "data_json",
                                                                 "translations")).items():
                    entries["originals/orig-moon/data_json/translations/%s.json" % lang] = body
            print("  %-10s %-14s %4d file(s)%s" % (label, slug, placed,
                                                   (", " + ", ".join(notes)) if notes else ""))
        with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as out:
            for name in sorted(entries):        # (the same bytes for the same data)
                info = zipfile.ZipInfo(name, date_time=(2026, 1, 1, 0, 0, 0))
                info.compress_type = zipfile.ZIP_DEFLATED
                info.external_attr = 0o644 << 16
                out.writestr(info, entries[name], compresslevel=9)
        os.replace(tmp, a.out)
        if os.path.exists(a.out + ".etag"):
            os.remove(a.out + ".etag")         # (made here: no longer the server's file)
    finally:
        shutil.rmtree(work, ignore_errors=True)
        if os.path.exists(tmp):
            os.remove(tmp)
    print("%d originals -> %s (%.1f MB)" % (len(kOriginals) + 1, os.path.relpath(a.out, REPO),
                                            os.path.getsize(a.out) / 1048576))


if __name__ == "__main__":
    main()
