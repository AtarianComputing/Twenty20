#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run T20CLI.TTP inside ARAnyM (FreeMiNT, memory protection on) on the
# atari-workbench boot setup: mint.cnf runs a test script at boot, which
# backs up a tree on drive C:, changes it, backs it up again and verifies.
# Prints what T20CLI said. Restores mint.cnf on exit.
#   tests/aranym-cli.sh [seconds to wait, default 90]
set -euo pipefail
WORK=$HOME/atari-work; WAIT=${1:-90}
A=$WORK/aranym; C=$A/drive_c; CNF=$C/mint/1-19-cur/mint.cnf
SRC=$(dirname "$(readlink -f "$0")")/..
T=$C/t20

rm -rf "$T"; mkdir -p "$T/src/docs/copy" "$T/src/empty" "$T/src/TEMP"
cp "$SRC/build/t20cli.ttp" "$T/T20CLI.TTP"
printf 'hello' > "$T/src/readme.txt"
printf 'Dear Joshua' > "$T/src/docs/letter.txt"
printf 'hello' > "$T/src/docs/copy/readme.txt"
touch -d '2026-01-01 12:00:00' "$T/src/readme.txt" "$T/src/docs/copy/readme.txt"
printf 'temporary' > "$T/src/TEMP/scratch.tmp"
head -c 300000 /dev/urandom > "$T/src/docs/big.bin"
# long file names (VFAT on FAT drives; hostfs here): spaces, mixed case, dots
mkdir -p "$T/src/Long Folder Name For Letters"
printf 'long name' > "$T/src/Meeting notes from December.txt"
printf 'two dots' > "$T/src/Long Folder Name For Letters/Letter to Mum.draft.v2.txt"

cat > "$T/test.sh" <<'EOF'
cd /c/t20
run() { echo "> t20cli $*"; ./T20CLI.TTP "$@"; echo "exit $?"; }
{
run --version
run newset set --name Atari --segment-mb 1
run backup set 'c:\t20\src'
run list set
run list set --snapshot c:/t20/src
run backup set c:/t20/src --selector notemp
echo 'changed' > src/docs/letter.txt
run backup set c:/t20/src
run list set --files
run verify set
run snapshots set
run restore set c:/t20/src --to c:/t20/out1
run restore set c:/t20/src --to c:/t20/out2 --session 1 docs
echo "--- out2/docs/letter.txt: $(cat out2/docs/letter.txt)"
echo 'edited' > src/docs/letter.txt
echo 'extra' > src/extra.txt
run restore set c:/t20/src --to c:/t20/src --method replace
echo "--- src/docs/letter.txt: $(cat src/docs/letter.txt)"
run restore set c:/t20/src --to c:/t20/src --method volume --yes
echo "--- src/extra.txt is $(test -e src/extra.txt && echo still there || echo gone)"
run find set letter.txt
run get set 3 --to c:/t20/got
echo "--- got/letter.txt: $(cat got/letter.txt)"
rm set/CATALOG.CAT set/CATALOG.BAK
run rebuild set
run list set
echo DONE
} > out.txt 2>&1
EOF

cp "$CNF" /tmp/mint.cnf.t20bak
trap 'cp /tmp/mint.cnf.t20bak "$CNF"; pkill -f aranym-mmu || true' EXIT
sed -i 's|^GEM=|exec u:/bin/bash u:/c/t20/test.sh\nGEM=|' "$CNF"

pgrep -x Xvfb >/dev/null || { Xvfb :99 -screen 0 1024x768x24 >/dev/null 2>&1 & sleep 2; }
export DISPLAY=:99 SDL_AUDIODRIVER=dummy
pkill -f aranym-mmu || true
cd "$A" && (timeout $((WAIT + 20)) "$WORK/aranym-bin/bin/aranym-mmu" -c config >/tmp/aranym.log 2>&1 &)
for _ in $(seq "$WAIT"); do
    sleep 1
    grep -q '^DONE' "$T/out.txt" 2>/dev/null && break
done
cat "$T/out.txt" 2>/dev/null || { echo "no output: see /tmp/aranym.log"; exit 1; }
grep -q '^DONE' "$T/out.txt"
# compare here (the boot setup has no find or sort). hostfs makes new
# all-capitals 8.3 names lower case (TEMP -> temp): compare without case
names() { (cd "$1" && find . -type f | tr A-Z a-z | sort); }
same=same
[ "$(names "$T/out1")" = "$(names "$T/src")" ] || same=DIFFERENT
while IFS= read -r f; do
    g=$(cd "$T/out1" && find . -type f | grep -iFx "$f")
    cmp -s "$T/src/$f" "$T/out1/$g" || same=DIFFERENT
done < <(cd "$T/src" && find . -type f)
echo "--- out1 vs src: $same"
echo "--- long names in out1:"
(cd "$T/out1" && find . -name '* *' | sort)
[ "$same" = same ]
