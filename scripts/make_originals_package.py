#!/usr/bin/env python3
"""make_originals_package.py -- SWOS's own team databases, as released, in one package.

    python3 -I scripts/make_originals_package.py --data DIR [--teams DIR] [--out FILE]

OPTIONS -> WORLD lists the team databases in three groups (src/world_menu.c, docs/MODS.md §10.4):
ORIGINAL, SEASONS, DLC. ORIGINAL is what SWOS itself shipped -- V0.9, V1.0, V1.1, 95/96, 95/96 ECE,
96/97 (the game's own data, not in this package) and XBLA -- and this makes it: each release's data
folder (DIR/<folder>: TEAM.NNN, the cups' TMDs, POOLPLYR.DAT, as on the disks) converted the way
tools/dlc-manager/scripts/dlc2020_to_mods.py converts a team database, written as

    seasons/orig-<release>/        mod.json "season_group": "original", "season_label" (the list's
                                   text), "season_sort" (its place), "season_title" (its years,
                                   PRESET COMPETITION's CLASSIC)

The classic seasons' package (make_seasons_package.py) is another thing and stays as it is: SWOS
2020's catalogue has its own copies of these releases, edited (teams left out, cup lists changed,
95/96 the PC DOS one), and they stay among the SEASONS.

Each original keeps its uuid for ever (kOriginals): its teams' ids derive from it. A team the same
as 96/97's at its place keeps 96/97's ids, as in any team database. --teams is the game's 96/97
team JSON (default: the player folder's assets, ~/.swosunited/assets/data_json/teams).

The installer (scripts/build_installer.sh) unpacks it into the game's folder beside the seasons.
The teams are Sensible Software's: the package is never committed.
"""
import argparse
import json
import os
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
]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--data", required=True, help="the releases' data folders (v0.9, v1.0, ... xbla)")
    ap.add_argument("--teams", default=os.path.expanduser("~/.swosunited/assets/data_json/teams"),
                    help="the game's 96/97 team JSON")
    ap.add_argument("--out", default=os.path.join(REPO, "dist", "SWOS-United-Originals.zip"))
    a = ap.parse_args()

    sys.path.insert(0, CONVERTER)
    import dlc2020_to_mods as conv              # (its convert_teamdb, as for any team database)
    conv.SHIPPED_TEAMS = a.teams

    os.makedirs(os.path.dirname(os.path.abspath(a.out)), exist_ok=True)
    work = tempfile.mkdtemp(prefix="originals-")
    tmp = a.out + ".part"
    try:
        with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as out:
            for folder, slug, uid, label, sort, title, ctitle, fixes, about in kOriginals:
                src = os.path.join(a.data, folder)
                if not os.path.isdir(src):
                    sys.exit("make_originals_package: no %s" % src)
                data = os.path.join(work, folder)
                shutil.copytree(src, data)
                with open(os.path.join(data, "career.opt"), "w") as f:
                    f.write(fixes + "\n")
                readme = os.path.join(work, folder + ".txt")
                with open(readme, "w", encoding="utf-8") as f:
                    f.write("Sensible World of Soccer %s\n\n%s.\n\nThe team database as Sensible "
                            "Software released it.\n" % (label, about))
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
                        m.update({"season_group": "original", "season_label": label,
                                  "season_sort": sort, "season_title": title})
                        body = (json.dumps(m, indent=1, ensure_ascii=False) + "\n").encode("utf-8")
                    out.writestr("seasons/%s/%s" % (slug, info.filename), body)
                print("  %-10s %-14s %4d file(s)%s" % (label, slug, placed,
                                                       (", " + ", ".join(notes)) if notes else ""))
        os.replace(tmp, a.out)
    finally:
        shutil.rmtree(work, ignore_errors=True)
        if os.path.exists(tmp):
            os.remove(tmp)
    print("%d originals -> %s (%.1f MB)" % (len(kOriginals), os.path.relpath(a.out, REPO),
                                            os.path.getsize(a.out) / 1048576))


if __name__ == "__main__":
    main()
