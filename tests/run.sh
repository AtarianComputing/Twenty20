#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Host tests for the Twenty20 engine: tests/run.sh path/to/t20cli
# Builds file trees in a temporary folder, backs them up with t20cli and
# checks what the set holds.
CLI=$(cd "$(dirname "${1:-build/t20cli}")" && pwd)/$(basename "${1:-build/t20cli}")
VERSION_H=$(pwd)/src/version.h
W=$(mktemp -d /tmp/t20test.XXXXXX)
trap 'rm -rf "$W"' EXIT
cd "$W" || exit 1
fail=0
n=0

ok()   { n=$((n + 1)); echo "ok   $1"; }
bad()  { n=$((n + 1)); echo "FAIL $1"; fail=1; }
check() {   # check NAME EXPECTED ACTUAL
    if [ "$2" = "$3" ]; then ok "$1"; else bad "$1: expected '$2', got '$3'"; fi
}
t20() { "$CLI" "$@" 2>>log.txt; }
# the numbers in a backup's summary line: chosen copied matched errors
summary() { sed -n 's/^Session [0-9]*: \([0-9]*\) chosen, \([0-9]*\) copied.*, \([0-9]*\) already in the set, \([0-9]*\) errors$/\1 \2 \3 \4/p'; }
# everything in a source folder, as the Snapshot lists it
tree_of() { (cd "$1" && find . -mindepth 1 | sed 's|^\./||' | LC_ALL=C sort); }
snap_of() { t20 list "$1" --snapshot "$2" | cut -f3 | LC_ALL=C sort; }
sessions() { t20 list "$1" | sed -n 's/^Sessions: //p'; }

# ---- version and usage ---------------------------------------------------------
VER=$(sed -n 's/^#define T20_VERSION "\(.*\)"$/\1/p' "$VERSION_H")
check "version" "Twenty20 $VER" "$(t20 --version)"
t20 >/dev/null 2>&1
check "no arguments exits 2" 2 $?

# ---- a source tree ---------------------------------------------------------------
mk() {   # mk PATH CONTENT [DATE]
    mkdir -p "$(dirname "$1")"
    printf '%s' "$2" > "$1"
    touch -d "${3:-2026-01-01 12:00:00}" "$1"
}
mk src/readme.txt "hello"
mk src/docs/letter.txt "Dear Joshua"
mk src/docs/copy/readme.txt "hello"                # same name, size, date: stored once
mk src/TEMP/scratch.dat "temporary"
mk src/work/notes.tmp "temp file"
mk src/work/plan.doc "the plan"
mkdir -p src/empty
ln -s readme.txt src/link
head -c 200000 /dev/urandom > src/docs/big.bin

# ---- new set ---------------------------------------------------------------------
t20 newset set --name "Main" > /dev/null
check "newset" 0 $?
[ -f set/SET.INF ] && [ -f set/CATALOG.CAT ] && ok "set files made" || bad "set files made"
t20 newset set --name "Again" > /dev/null
check "newset refuses a folder that holds a set" 1 $?

# ---- first backup: everything ------------------------------------------------------
check "first backup" "8 7 1 0" "$(t20 backup set src | summary)"
check "Snapshot lists the whole tree" "$(tree_of src)" "$(snap_of set src)"
check "duplicate stored once" 1 "$(t20 list set --files | grep -c '/readme.txt$')"
check "verify" "Verified 9 records: 0 bad" "$(t20 verify set)"

# ---- second backup: nothing changed ----------------------------------------------
check "unchanged: nothing copied" "8 0 8 0" "$(t20 backup set src | summary)"

# ---- third backup: one new, one changed, one deleted ---------------------------------
mk src/docs/new.txt "brand new" "2026-02-01 08:00:00"
mk src/docs/letter.txt "Dear Joshua, again" "2026-02-01 09:00:00"
rm src/work/plan.doc
check "incremental" "8 2 6 0" "$(t20 backup set src | summary)"
check "Snapshot follows the changes" "$(tree_of src)" "$(snap_of set src)"
check "both versions of the changed file are kept" 2 "$(t20 list set --files | grep -c '/letter.txt$')"
check "the deleted file is still in the set" 1 "$(t20 list set --files | grep -c '/plan.doc$')"
check "three sessions" 3 "$(sessions set)"

# ---- the catalog reads back the same ------------------------------------------------
t20 list set --files > a.txt
t20 list set --files > b.txt
cmp -s a.txt b.txt && ok "catalog round trip" || bad "catalog round trip"
[ -f set/CATALOG.BAK ] && ok "previous catalog kept as CATALOG.BAK" || bad "CATALOG.BAK"

# ---- a selector ----------------------------------------------------------------------
t20 newset sel --name "Selected" > /dev/null
t20 backup sel src --selector notemp > /dev/null
check "notemp leaves out TEMP and *.tmp" 0 "$(snap_of sel src | grep -ci 'temp\|\.tmp')"
t20 newset prog --name "Programs" > /dev/null
mk src/GAMES/game.prg "MZ"
t20 backup prog src --selector programs > /dev/null
check "programs: only programs, and their folders" "GAMES
GAMES/game.prg" "$(snap_of prog src)"
rm -r src/GAMES

# ---- the set inside its own source -----------------------------------------------
t20 newset src/inner --name "Inner" > /dev/null
check "backup into a folder inside the source" "8 7 1 0" "$(t20 backup src/inner src | summary)"
check "the set's own folder is left out" 0 "$(snap_of src/inner src | grep -c '^inner')"
rm -r src/inner

# ---- several segments -----------------------------------------------------------------
t20 newset seg --name "Segments" --segment-mb 1 > /dev/null
mkdir -p big
for i in 1 2 3; do head -c 700000 /dev/urandom > big/f$i.bin; done
t20 backup seg big > /dev/null
check "a new segment past the limit" 3 "$(ls seg/*.SEG | wc -l | tr -d ' ')"
check "verify several segments" "Verified 5 records: 0 bad" "$(t20 verify seg)"

# ---- a backup that crashes part-way -------------------------------------------------------
mk src/crash1.txt "one" "2026-03-01 10:00:00"
mk src/crash2.txt "two" "2026-03-01 10:00:00"
t20 backup set src --test-crash-after 1 > /dev/null
check "crash: backup stops" 4 $?
check "crash: no new session" 3 "$(sessions set)"
check "after a crash: the next backup goes on" "10 2 8 0" "$(t20 backup set src | summary)"
check "after a crash: unfinished segment put aside" 1 "$(ls set/*.CUT 2>/dev/null | wc -l | tr -d ' ')"
grep -q "didn't finish" log.txt && ok "after a crash: reported" || bad "after a crash: reported"
check "after a crash: four sessions" 4 "$(sessions set)"
check "after a crash: verify" 0 "$(t20 verify set > /dev/null; echo $?)"

# ---- a backup whose catalog wasn't saved -------------------------------------------------
mk src/late.txt "late" "2026-04-01 10:00:00"
t20 backup set src --test-no-catalog > /dev/null
t20 backup set src > /dev/null
check "catalog out of date: backup refuses" 3 $?
t20 update set
check "update" 0 $?
check "update adds the session" 5 "$(sessions set)"
check "update: the file is in the catalog" 1 "$(t20 list set --files | grep -c '/late.txt$')"
check "after update: backup goes on" "11 0 11 0" "$(t20 backup set src | summary)"

# ---- recycle --------------------------------------------------------------------------------
check "recycle stores everything again" "11 10 1 0" "$(t20 backup set src --recycle | summary)"
check "recycle: one session" 1 "$(sessions set)"
check "recycle: verify" "Verified 12 records: 0 bad" "$(t20 verify set)"

# ---- damage is found ---------------------------------------------------------------------------
cp set/S0000001.SEG keep.seg
# flip a byte in the middle of big.bin's data
size=$(wc -c < set/S0000001.SEG)
printf 'X' | dd of=set/S0000001.SEG bs=1 seek=$((size / 2)) conv=notrunc 2>/dev/null
t20 verify set > /dev/null
check "verify finds damage" 1 $?
cp keep.seg set/S0000001.SEG

echo "$n tests, $( [ $fail = 0 ] && echo 'all passed' || echo 'some FAILED')"
[ $fail = 0 ] || { echo "--- log ---"; cat log.txt; }
exit $fail
