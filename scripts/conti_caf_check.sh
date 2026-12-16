#!/usr/bin/env bash
# conti_caf_check.sh [seasons] -- the African cups' places of World 2026-27 over random seasons
# (tests/league_playoffs/conti_caf.c): run it after touching src/world_conti.c's access().
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
python3 -I - "$OUT/spec" <<'PY'
import re, sys
t = open('src/world_data.c', encoding='latin-1').read()
b = re.search(r'kWorld2627ContiSpec\[\d+\] = \{(.*?)\};', t, re.S).group(1)
b = re.sub(r'/\*.*?\*/', '', b, flags=re.S)
open(sys.argv[1], 'wb').write(bytes(int(x, 0) for x in re.findall(r'0x[0-9A-Fa-f]+|\d+', b)))
PY
${CC:-gcc} -w -fno-builtin -Iinclude -include include/swos_platform.h ${CONTI_FILE:+-DCONTI_FILE="\"$CONTI_FILE\""} \
    -o "$OUT/t" tests/league_playoffs/conti_caf.c
"$OUT/t" "$OUT/spec" "${1:-5000}" && echo PASS || { echo FAIL; exit 1; }
