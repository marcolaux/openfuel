#!/usr/bin/env bash
# Makes the whole set of ready-made shader programs again for the present state of the repository: builds the program,
# compiles in Vita3K what is not in the emulator's cache yet, and writes the packs of the VPK (docs/SHADERS.md 11.11).
#
#   tools/renew_shader_set.sh OUTDIR [USEDSHADERS.TXT ...]
#
#   OUTDIR   folder for the packs, outside the repository; build the VPK with -DFUEL_SHADERS_DIR=OUTDIR
#   USED...  lists usedshaders.txt from tours on a console: what a first start reads while it loads. The list already in
#            OUTDIR is kept and added to; names that no program has any more are left out.
#   At the end the list is compared with all lists under $FUEL_USED_LISTS (default ~/Projects/vita3k/runs/console): a
#   program that a tour used and the list lacks is a pause in somebody's race. Exit 3 then; the packs are written all the same.
#
# Uses the emulator of $VITA3K_DATA and $VITA3K_DIR like tools/prebuild_shaders.sh. Logs: OUTDIR.log/
set -eu
REPO="$(cd "$(dirname "$0")/.." && pwd)"
[ $# -ge 1 ] || { sed -n '2,12p' "$0"; exit 2; }
OUT="$1"; shift
for list; do [ -f "$list" ] || { echo "no such list: $list" >&2; exit 2; }; done
DATA="${VITA3K_DATA:-$HOME/Library/Application Support/Vita3K/Vita3K}"
LOGS="$OUT.log/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$LOGS"
T0=$SECONDS
"$REPO/tools/prebuild_shaders.sh" "$LOGS"
if ! grep -aqs 'PREBUILD DONE' "$LOGS"/part*.log; then echo "the pre-build did not come to its end" >&2; exit 1; fi
if [ -f "$OUT/usedshaders.txt" ]; then cp "$OUT/usedshaders.txt" "$LOGS/used_before.txt"; set -- "$LOGS/used_before.txt" "$@"; fi
USED=(); [ $# -eq 0 ] || USED=(--used "$@")
python3 "$REPO/tools/make_release_shaders.py" --out "$OUT" --compiler "$DATA/fs/ur0/data/libshacccg.suprx" ${USED[@]+"${USED[@]}"}
echo "$((SECONDS - T0)) s"
LISTS="${FUEL_USED_LISTS:-$HOME/Projects/vita3k/runs/console}"
if [ -d "$LISTS" ]; then python3 "$REPO/tools/check_used_shaders.py" "$OUT" "$LISTS" || exit 3; else echo "WARNING: no lists of tours in $LISTS, usedshaders.txt was not checked" >&2; fi
