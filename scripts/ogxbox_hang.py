#!/usr/bin/env python3
"""Name the functions in SWOS_hang.log (the original Xbox's watchdog, src/platform_ogxbox.c).

    ogxbox_hang.py SWOS_hang.log [bin-ogxbox/main.map]

The map must be the one of the very build that wrote the log."""
import bisect
import re
import sys

log = sys.argv[1]
mapfile = sys.argv[2] if len(sys.argv) > 2 else "bin-ogxbox/main.map"
syms = []
for line in open(mapfile, encoding="latin-1"):
    m = re.match(r"\s*0001:[0-9a-f]+\s+(\S+)\s+([0-9a-f]{16})\s", line)
    if m:
        syms.append((int(m.group(2), 16), m.group(1).lstrip("_")))
syms.sort()
starts = [s[0] for s in syms]
for line in open(log, encoding="latin-1"):
    head, sep, tail = line.rstrip().partition(": ")
    if " thread " not in head or "wait" not in head:
        print(line.rstrip())
        continue
    print(head)
    for word in tail.split():
        at = int(word, 16)
        i = bisect.bisect_right(starts, at) - 1
        print("    %08x  %s+%x" % (at, syms[i][1], at - syms[i][0]) if i >= 0 else "    " + word)
