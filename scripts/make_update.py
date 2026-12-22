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

The Mac (--platform macos): STAGE is the signed, notarized SWOS.app. Its list cannot be inside it
(the signature would no longer hold), so the app carries a marker made BEFORE signing
(--marker APP --serial N: Contents/Resources/update.json, the version and serial, no files), and
this run lists the finished app -- every file, the marker among them, and its symbolic links
({"path", "link"}) -- with the same --serial: the game hashes its own app to see what differs
(src/united_update.c, "the Mac"). --no-pack: the files into OUT/files unpacked, no "gz" (the
packing is the update folder's own, by make_zip, so every .gz there is made by one zlib).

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


MACHO = (b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xfe\xed\xfa\xcf", b"\xfe\xed\xfa\xce")


def is_program(path):
    """A program by its first bytes, whatever its name (SWOS.x86_64, SWOS.aarch64 ...) and whatever
    the bits a zip kept: Linux's ELF, Windows' MZ, the Amiga's hunk file, the Mac's Mach-O."""
    with open(path, "rb") as f:
        head = f.read(4)
    return head == b"\x7fELF" or head[:2] == b"MZ" or head == b"\x00\x00\x03\xf3" or head in MACHO


MARKER = "Contents/Resources/update.json"
# What 1.0 and older read of "notes" (src/united_update.c: 400 bytes with its end; longer showed the
# next field after it) and show (8 lines above the buttons, no scrolling).
OLD_NOTES_MAX = 399


def write_marker(app, version, serial, base):
    """The Mac's marker: what the app is, written into it before it is signed."""
    path = os.path.join(app, MARKER)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    text = json.dumps({"format": 1, "platform": "macos", "version": version, "serial": serial, "notes": "",
                       "base": base, "files": []}, indent=1) + "\n"
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("-- update: marker %s: macos %s, serial %d" % (path, version, serial))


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
            shas.update(e["sha256"] for e in json.load(f)["files"] if "sha256" in e)
    packed = 0
    for sha in sorted(shas):
        gz = os.path.join(store, sha + ".gz")
        if not os.path.isfile(gz):
            pack(os.path.join(store, sha), gz)
            packed += 1
    # Every list's "gz" is its .gz's real size: a list made elsewhere (the Mac's, --no-pack) has none,
    # and the game cuts an order's download apart by them (src/united_update.c).
    for path in lists:
        with open(path, encoding="utf-8") as f:
            data = json.load(f)
        changed = 0
        for e in data["files"]:
            if "sha256" in e:
                size = os.path.getsize(os.path.join(store, e["sha256"] + ".gz"))
                if e.get("gz") != size:
                    e["gz"] = size
                    changed += 1
        if changed:
            with open(path, "w", encoding="utf-8", newline="\n") as f:
                f.write(json.dumps(data, indent=1) + "\n")
            print("-- update: %s: %d packed sizes set" % (os.path.basename(path), changed))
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
    ap.add_argument("--notes", default="", help="what is new, '|' between lines, as 1.0 and older show it: "
                    "at most %d bytes and 8 lines (no scrolling there)" % OLD_NOTES_MAX)
    ap.add_argument("--notes-long", default="", help="what is new for 1.0B on, any length (their question "
                    "scrolls): read before --notes")
    ap.add_argument("--version", default="")
    ap.add_argument("--serial", type=int, default=0)
    ap.add_argument("--base", default="")
    ap.add_argument("--program", default="", help="the game's program in STAGE (default: SWOS.exe, else SWOS)")
    ap.add_argument("--list-only", action="store_true", help="write STAGE/update.json alone (no OUT)")
    ap.add_argument("--zip-only", action="store_true", help="STAGE is OUT: only (re)make its update.zip")
    ap.add_argument("--marker", action="store_true", help="STAGE is a Mac app: write its marker alone (before signing)")
    ap.add_argument("--no-pack", action="store_true", help="files into OUT/files unpacked, no update.zip (packed by --zip-only)")
    a = ap.parse_args()
    if len(a.notes.encode("utf-8")) > OLD_NOTES_MAX or a.notes.count("|") > 7:
        sys.exit("make_update: --notes is %d bytes, %d lines: 1.0 and older show at most %d bytes and 8 lines "
                 "-- the rest goes in --notes-long" % (len(a.notes.encode("utf-8")), a.notes.count("|") + 1, OLD_NOTES_MAX))
    if a.zip_only:
        make_zip(os.path.abspath(a.stage))
        return
    mac = a.platform == "macos"

    stage = os.path.abspath(a.stage)
    if not os.path.isdir(stage):
        sys.exit("make_update: no folder %s" % stage)
    version = a.version or identity("PROJECT_VERSION")
    base = a.base or (identity("PROJECT_UPDATE_URL") + "files/")
    if not base.endswith("/"):
        base += "/"
    serial = a.serial or int(time.strftime("%Y%m%d%H%M", time.gmtime()))
    if a.marker:
        if not mac or not a.serial:
            sys.exit("make_update: --marker is the Mac's (--platform macos) and needs --serial")
        write_marker(stage, version, serial, base)
        return
    if mac:
        # The app as signed: its marker must be this list's version (the game compares the two serials).
        try:
            with open(os.path.join(stage, MARKER), encoding="utf-8") as f:
                marker = json.load(f)
        except (OSError, ValueError):
            sys.exit("make_update: %s has no %s (--marker before signing)" % (stage, MARKER))
        if marker.get("serial") != serial or marker.get("platform") != "macos":
            sys.exit("make_update: %s's marker is serial %s, this list %d" % (stage, marker.get("serial"), serial))
    else:
        program = a.program or ("SWOS.exe" if os.path.isfile(os.path.join(stage, "SWOS.exe")) else "SWOS")
        if not os.path.isfile(os.path.join(stage, program)):
            sys.exit("make_update: no %s in %s (--program)" % (program, stage))

    files = []
    for folder, dirs, names in os.walk(stage):
        dirs.sort()
        links = [d for d in dirs if os.path.islink(os.path.join(folder, d))]
        dirs[:] = [d for d in dirs if d not in links]     # (a link to a folder: listed, not walked into)
        for name in sorted(names + links):
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, stage).replace(os.sep, "/")
            if not mac and (rel in OWN or rel.startswith("update.tmp") or rel.endswith(".old")):
                continue
            if rel.startswith("userdata/"):
                continue                # (SWOS-portable.zip's player's folder: never the update's)
            if os.path.islink(path):
                target = os.readlink(path)
                if not mac or target.startswith("/") or ".." in target:
                    sys.exit("make_update: %s is a link (-> %s): the list has files only, the Mac's app links inside itself" %
                             (rel, target))
                files.append({"path": rel, "link": target})
                continue
            top = "/" not in rel
            low = name.lower()
            lib = low.endswith((".dll", ".so", ".dylib")) or ".so." in low
            prog = not lib and (low.endswith(".exe") or is_program(path))
            entry = {"path": rel, "size": os.path.getsize(path), "sha256": sha256(path)}
            if mac:
                prog = prog or bool(os.stat(path).st_mode & 0o100)   # (the mode as signed: a program, a script)
            if prog or lib:
                entry["exec"] = True
            if mac:
                files.append(entry)
                continue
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
            if "sha256" not in e:
                continue                # (a link)
            to = os.path.join(store, e["sha256"])
            if not os.path.isfile(to) or os.path.getsize(to) != e["size"]:
                shutil.copyfile(os.path.join(stage, e["path"]), to)
                new += 1
            if a.no_pack:
                continue
            if not os.path.isfile(to + ".gz"):
                pack(to, to + ".gz")
            e["gz"] = os.path.getsize(to + ".gz")

    manifest = {"format": 1, "platform": a.platform, "version": version, "serial": serial, "notes": a.notes,
                "base": base, "files": files}
    if a.notes_long:
        manifest["notes_long"] = a.notes_long
    text = json.dumps(manifest, indent=1) + "\n"
    if not mac:                         # (the Mac's app is signed: its marker is in it already)
        with open(os.path.join(stage, "update.json"), "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    total = sum(e.get("size", 0) for e in files)
    print("-- update: %s %s, serial %d: %d files, %.1f MB (%s/%s)" %
          (a.platform, version, serial, len(files), total / 1048576.0, a.stage, MARKER if mac else "update.json"))
    if a.list_only:
        return

    with open(os.path.join(a.out, a.platform + ".json"), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("-- update: %s/%s.json and %d files new in %s/files (first: %s)" %
          (a.out, a.platform, new, a.out, ", ".join(e["path"] for e in files if e.get("first")) or "-"))
    if not a.no_pack:
        make_zip(a.out)


if __name__ == "__main__":
    main()
