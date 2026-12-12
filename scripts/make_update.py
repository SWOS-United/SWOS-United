#!/usr/bin/env python3
"""make_update.py -- a staged copy of the game made into an update (docs/UPDATES.md).

    scripts/make_update.py STAGE [--platform windows] [--out dist/update]
                           [--notes "A line|another"] [--version 0.9.1] [--serial N]
                           [--base URL] [--program SWOS.exe]

STAGE is the tree a player gets (dist/windows: scripts/build_installer.sh's stage; with --platform
portable, SWOS-portable.zip's tree: every program at its top and every library, lib/<arch>/ too, is
"first" there -- which of its programs runs is the player's machine's). Written:

    STAGE/update.json           the copy's own list of files -- shipped with it, so the game
                                knows what it is and what belongs to it (src/united_update.c)
    OUT/<platform>.json         the same list, for the server: the newest version
    OUT/files/<sha256>          every file of STAGE once, under its content's name
    OUT/files/<sha256>.gz       the same, packed (the server keeps these alone)
    OUT/update.zip              every list in OUT (windows.json, portable.json) and the .gz of
                                every file they name: the one upload. The server's install
                                step puts the files in place, then the lists (docs/UPDATES.md).
                                --zip-only OUT: only this, again.

The list: format 1, platform, version, serial (a number that only grows: the date and time it
was made, UTC, YYYYMMDDHHMM), notes ('|' between lines), base (where files/ is), and per file
path, size, sha256, "gz" (its packed size), "exec" (a program or library) and "first" (the
program and the libraries it starts with: replaced before the game starts again, the rest after).
"""
import argparse
import glob
import gzip
import hashlib
import json
import os
import re
import shutil
import sys
import time
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OWN = ("update.json", "update.pending.json")


def identity(name):
    text = open(os.path.join(ROOT, "include", "project_identity.h"), encoding="utf-8", errors="replace").read()
    m = re.search(r'^#define\s+%s\s+"([^"]*)"' % re.escape(name), text, re.M)
    return m.group(1) if m else ""


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def is_program(path):
    """A program by its first bytes, whatever its name (SWOS.x86_64, SWOS.aarch64 ...) and whatever
    the bits a zip kept: Linux's ELF, Windows' MZ, the Amiga's hunk file."""
    with open(path, "rb") as f:
        head = f.read(4)
    return head == b"\x7fELF" or head[:2] == b"MZ" or head == b"\x00\x00\x03\xf3"


def pack(plain, gz):
    """plain as gz, the same bytes every time (no name, no time in the header)."""
    part = gz + ".part"
    with open(plain, "rb") as src, open(part, "wb") as raw, \
            gzip.GzipFile(filename="", mode="wb", fileobj=raw, compresslevel=9, mtime=0) as dst:
        shutil.copyfileobj(src, dst, 1 << 20)
    os.replace(part, gz)


def make_zip(out):
    """OUT/update.zip: every list in OUT and the .gz of every file they name (packed first when
    missing). The entries are stored as they are -- the .gz are packed already."""
    store = os.path.join(out, "files")
    lists = sorted(glob.glob(os.path.join(out, "*.json")))
    shas = set()
    for path in lists:
        with open(path, encoding="utf-8") as f:
            shas.update(e["sha256"] for e in json.load(f)["files"])
    packed = 0
    for sha in sorted(shas):
        gz = os.path.join(store, sha + ".gz")
        if not os.path.isfile(gz):
            pack(os.path.join(store, sha), gz)
            packed += 1
    to = os.path.join(out, "update.zip")
    part = to + ".part"
    with zipfile.ZipFile(part, "w", zipfile.ZIP_STORED, allowZip64=True) as z:
        for sha in sorted(shas):
            z.write(os.path.join(store, sha + ".gz"), "files/%s.gz" % sha)
        for path in lists:
            z.write(path, os.path.basename(path))
    os.replace(part, to)
    print("-- update: %s: %s, %d files (%d packed now), %.1f MB" %
          (to, ", ".join(os.path.basename(p) for p in lists), len(shas), packed,
           os.path.getsize(to) / 1048576.0))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("stage")
    ap.add_argument("--platform", default="windows")
    ap.add_argument("--out", default=os.path.join(ROOT, "dist", "update"))
    ap.add_argument("--notes", default="")
    ap.add_argument("--version", default="")
    ap.add_argument("--serial", type=int, default=0)
    ap.add_argument("--base", default="")
    ap.add_argument("--program", default="", help="the game's program in STAGE (default: SWOS.exe, else SWOS)")
    ap.add_argument("--list-only", action="store_true", help="write STAGE/update.json alone (no OUT)")
    ap.add_argument("--zip-only", action="store_true", help="STAGE is OUT: only (re)make its update.zip")
    a = ap.parse_args()
    if a.zip_only:
        make_zip(os.path.abspath(a.stage))
        return

    stage = os.path.abspath(a.stage)
    if not os.path.isdir(stage):
        sys.exit("make_update: no folder %s" % stage)
    version = a.version or identity("PROJECT_VERSION")
    base = a.base or (identity("PROJECT_UPDATE_URL") + "files/")
    if not base.endswith("/"):
        base += "/"
    serial = a.serial or int(time.strftime("%Y%m%d%H%M", time.gmtime()))
    program = a.program or ("SWOS.exe" if os.path.isfile(os.path.join(stage, "SWOS.exe")) else "SWOS")
    if not os.path.isfile(os.path.join(stage, program)):
        sys.exit("make_update: no %s in %s (--program)" % (program, stage))

    files = []
    for folder, dirs, names in os.walk(stage):
        dirs.sort()
        for name in sorted(names):
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, stage).replace(os.sep, "/")
            if rel in OWN or rel.startswith("update.tmp") or rel.endswith(".old"):
                continue
            if rel.startswith("userdata/"):
                continue                # (SWOS-portable.zip's player's folder: never the update's)
            if os.path.islink(path):
                sys.exit("make_update: %s is a link: the list has files only" % rel)
            top = "/" not in rel
            low = name.lower()
            lib = low.endswith((".dll", ".so", ".dylib")) or ".so." in low
            prog = not lib and (low.endswith(".exe") or is_program(path))
            entry = {"path": rel, "size": os.path.getsize(path), "sha256": sha256(path)}
            if prog or lib:
                entry["exec"] = True
            if top and (rel == program or lib):
                entry["first"] = True
            elif a.platform == "portable" and ((top and prog) or lib):
                entry["first"] = True       # (a mixed tree: whichever program runs, and its lib/<arch>/)
            files.append(entry)
    if not files:
        sys.exit("make_update: %s is empty" % stage)

    if not a.list_only:
        # Into OUT/files first, each also packed: the list says each one's packed size ("gz"),
        # which the game needs to cut an order's download apart (src/united_update.c).
        store = os.path.join(a.out, "files")
        os.makedirs(store, exist_ok=True)
        new = 0
        for e in files:
            to = os.path.join(store, e["sha256"])
            if not os.path.isfile(to) or os.path.getsize(to) != e["size"]:
                shutil.copyfile(os.path.join(stage, e["path"]), to)
                new += 1
            if not os.path.isfile(to + ".gz"):
                pack(to, to + ".gz")
            e["gz"] = os.path.getsize(to + ".gz")

    manifest = {"format": 1, "platform": a.platform, "version": version, "serial": serial, "notes": a.notes,
                "base": base, "files": files}
    text = json.dumps(manifest, indent=1) + "\n"
    with open(os.path.join(stage, "update.json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    total = sum(e["size"] for e in files)
    print("-- update: %s %s, serial %d: %d files, %.1f MB (%s/update.json)" %
          (a.platform, version, serial, len(files), total / 1048576.0, a.stage))
    if a.list_only:
        return

    with open(os.path.join(a.out, a.platform + ".json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("-- update: %s/%s.json and %d files new in %s/files (first: %s)" %
          (a.out, a.platform, new, a.out, ", ".join(e["path"] for e in files if e.get("first"))))
    make_zip(a.out)


if __name__ == "__main__":
    main()
