#!/usr/bin/env python3
"""check_data_versions.py -- did the setup's output change without its data version?

ASSETS.ini (include/assets_ini.h) gives every part the setup makes a DATA VERSION, and a
player is asked to install again only when a part they have was made at a lower one. That
works only if the number goes up whenever the part's files change. This runs the setup on
the reference copies of the game, fingerprints each part's files, and compares them with
tools/swosdata/data_versions.txt:

  same version, same files      fine
  same version, files changed   FAIL: raise that part's version in include/assets_ini.h
  higher version                fine once recorded: rerun with --update

  scripts/check_data_versions.py --scan DIR [--swos2020 DIR]            # check
  scripts/check_data_versions.py --scan DIR [--swos2020 DIR] --update   # and record

ANYBODY on the team can run it and record: no one computer is needed. DIR is a folder with your
own copies of the game (the PC game, the Amiga disks, the Jaguar cartridge -- what you have);
SWOS_REFERENCE_DATA and SWOS_2020_DIR in the environment stand in for the two options. The
swosdata it runs is built here first (make -C tools/swosdata), so it is never an old one.

A part you have no source for is skipped and keeps its line in the record. --update records the
parts whose version was raised, whatever the others say. Your copy of the game can be another
release than the one a line was recorded from: then a part nobody touched is reported as changed.
That is no reason to raise its version, and it does not stop the raised ones being recorded.

Run it after any change to tools/swosdata, third_party/swosgfx or bin/setup, and commit the
record with that change. Exit status: 0 fine, 1 a part differs at the same version.
"""
import argparse
import hashlib
import os
import subprocess
import sys
import tempfile

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
RECORD = os.path.join(REPO, "tools", "swosdata", "data_versions.txt")
SWOSDATA_DIR = os.path.join(REPO, "tools", "swosdata")


def build_swosdata():
    if not os.path.exists(os.path.join(REPO, "third_party", "swosgfx", "lib")):
        sys.exit("check_data_versions: git submodule update --init third_party/swosgfx   first")
    run = subprocess.run(["make", "-C", SWOSDATA_DIR, "-j4"], capture_output=True, text=True)
    if run.returncode != 0:
        sys.exit("check_data_versions: swosdata does not build:\n" + run.stdout + run.stderr)
    return os.path.join(SWOSDATA_DIR, "build", "swosdata")


def read_record():
    rec = {}
    if os.path.exists(RECORD):
        for line in open(RECORD, encoding="utf-8"):
            if line.strip() and not line.startswith("#"):
                part, ver, digest, files = line.split()
                rec[part] = (int(ver), digest, int(files))
    return rec


def write_record(parts):
    with open(RECORD, "w", encoding="utf-8", newline="\n") as f:
        f.write("# The setup's output per part, from the copies of the game it was last recorded with:\n"
                "# part  data version  sha1 of its files (path + content)  files.\n"
                "# Written by scripts/check_data_versions.py --update (anybody's to run); it fails when a\n"
                "# part's files change and include/assets_ini.h does not raise its version.\n")
        for part in sorted(parts):
            ver, digest, files = parts[part]
            f.write(f"{part} {ver} {digest} {files}\n")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--update", action="store_true", help="record the fingerprints")
    ap.add_argument("--scan", default=os.environ.get("SWOS_REFERENCE_DATA"),
                    help="your copies of the game: PC game, Amiga disks, cartridge (or SWOS_REFERENCE_DATA)")
    ap.add_argument("--swos2020", default=os.environ.get("SWOS_2020_DIR"),
                    help="a SWOS 2020 install (or SWOS_2020_DIR)")
    ap.add_argument("--swosdata", help="a swosdata program to run instead of building this one")
    args = ap.parse_args()

    if not args.scan or not os.path.isdir(args.scan):
        sys.exit("check_data_versions: --scan DIR (or SWOS_REFERENCE_DATA): a folder with your copies of the game")
    if args.swos2020 and not os.path.isdir(args.swos2020):
        sys.exit(f"check_data_versions: no such folder: {args.swos2020}")
    tool = args.swosdata or build_swosdata()
    with tempfile.TemporaryDirectory(prefix="swos-dv-") as out:
        cmd = [tool, "--scan", args.scan, "--res", os.path.join(REPO, "bin"), "--out", out]
        if args.swos2020 and os.path.isdir(args.swos2020):
            cmd[1:1] = ["--swos2020", args.swos2020]
        run = subprocess.run(cmd, capture_output=True, text=True)
        if run.returncode != 0:
            sys.exit("check_data_versions: the setup failed:\n" + run.stdout + run.stderr)
        listing = subprocess.run([tool, "--list-parts", out], capture_output=True, text=True,
                                 check=True).stdout
        files = {}
        for line in listing.splitlines():
            part, ver, rel = line.split("\t")
            files.setdefault(part, (int(ver), []))[1].append(rel)
        now = {}
        for part, (ver, rels) in files.items():
            h = hashlib.sha1()
            for rel in sorted(rels):
                h.update(rel.encode() + b"\0")
                h.update(hashlib.sha1(open(os.path.join(out, rel), "rb").read()).digest())
            now[part] = (ver, h.hexdigest(), len(rels))

    rec = read_record()
    bad = 0
    keep = []                  # parts recorded now: raised or new; the rest keep their line
    for part in sorted(set(rec) | set(now)):
        if part == "world":     # (a world's package is copied as it is: its files are the package's)
            continue
        if part not in now:
            print(f"  {part:12} not made here (no source on this machine): not checked")
            continue
        ver, digest, n = now[part]
        if part not in rec:
            print(f"  {part:12} v{ver}: not recorded yet{': recorded' if args.update else ' (--update)'}")
            keep.append(part)
            continue
        rver, rdigest, rn = rec[part]
        if ver == rver and digest == rdigest:
            print(f"  {part:12} v{ver}: unchanged")
        elif ver == rver:
            print(f"  {part:12} v{ver}: FILES DIFFER ({rn} -> {n} files). If the setup now makes them "
                  f"differently, raise its version in include/assets_ini.h, then --update. If nobody "
                  f"touched it, your copy of the game is another release: leave it")
            bad += 1
        elif ver > rver:
            print(f"  {part:12} v{rver} -> v{ver}: {'recorded' if args.update else 'raised; --update to record'}")
            keep.append(part)
        else:
            print(f"  {part:12} v{ver} is BELOW the recorded v{rver}: a data version never goes down")
            bad += 1
    if args.update and keep:
        write_record({**rec, **{part: now[part] for part in keep}})
        print(f"check_data_versions: recorded {', '.join(keep)} in {os.path.relpath(RECORD, REPO)}")
    elif args.update:
        print("check_data_versions: nothing to record")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
