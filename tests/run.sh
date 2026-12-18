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

# ==== restore ==================================================================================
same_tree() {   # same_tree A B: same names, contents and file dates
    [ "$(tree_of "$1")" = "$(tree_of "$2")" ] || return 1
    diff -r --no-dereference "$1" "$2" > /dev/null || return 1
    (cd "$1" && find . -type f -exec stat -c '%n %Y' {} + | LC_ALL=C sort) > d1.txt
    (cd "$2" && find . -type f -exec stat -c '%n %Y' {} + | LC_ALL=C sort) > d2.txt
    cmp -s d1.txt d2.txt
}
mk r/readme.txt "hello"
mk r/docs/letter.txt "version one" "2026-05-01 10:00:00"
mk r/docs/notes/todo.txt "todo"
mkdir -p r/empty
ln -s readme.txt r/link
head -c 150000 /dev/urandom > r/docs/big.bin
t20 newset rs --name "Restore" > /dev/null
t20 backup rs r > /dev/null
cp -a r r1                                         # how it was in session 1
mk r/docs/letter.txt "version two, longer" "2026-05-02 10:00:00"
t20 backup rs r > /dev/null

t20 restore rs r --to out1 > /dev/null
check "retrieve: the latest Snapshot comes back" 0 "$(same_tree r out1; echo $?)"
t20 restore rs r --to out2 --session 1 > /dev/null
check "retrieve: an older Snapshot comes back" 0 "$(same_tree r1 out2; echo $?)"
check "snapshots lists both" 2 "$(t20 snapshots rs | wc -l | tr -d ' ')"

check "retrieve: nothing to do the second time" "Restored 0 files (0 bytes), 5 already there, 0 folders made, 0 removed, 0 renamed, 0 errors" \
      "$(t20 restore rs r --to out1)"
mk out1/readme.txt "changed here"
t20 restore rs r --to out1 > /dev/null
check "retrieve: never replaces, renames instead" "hello" "$(cat out1/readme~1.txt)"
check "retrieve: the file there is kept" "changed here" "$(cat out1/readme.txt)"

t20 restore rs r --to out3 docs/notes > /dev/null
check "retrieve: only the paths asked for" "docs
docs/notes
docs/notes/todo.txt" "$(tree_of out3)"
t20 restore rs r --to out4 --method files > /dev/null
check "files: all in one folder" "big.bin
letter.txt
link
readme.txt
todo.txt" "$(tree_of out4)"

# replace: put back what changed or went missing, leave the rest
cp -a r w
mk w/docs/letter.txt "edited after the backup" "2026-06-01 10:00:00"
rm w/docs/notes/todo.txt
mk w/extra.txt "not in the backup"
t20 restore rs r --to w --method replace > /dev/null
check "replace: changed file put back" "version two, longer" "$(cat w/docs/letter.txt)"
check "replace: missing file put back" "todo" "$(cat w/docs/notes/todo.txt)"
check "replace: other files left alone" "not in the backup" "$(cat w/extra.txt)"

# volume: exactly as it was
t20 restore rs r --to w --method volume > /dev/null 2>&1
check "volume: needs --yes" 2 $?
mkdir -p w/newdir/deeper && mk w/newdir/deeper/x.txt "x"
cp -a rs w/set                                     # restoring a drive from a set on it
t20 restore w/set r --to w --method volume --yes > /dev/null
[ -f w/set/SET.INF ] && [ -f w/set/S0000001.SEG ] && ok "volume: the set it restores from is left alone" \
    || bad "volume: the set it restores from is left alone"
t20 newset w/other --name "Other" > /dev/null
t20 restore rs r --to w --method volume --yes > /dev/null
[ -f w/other/SET.INF ] && ok "volume: another set in there is left alone" \
    || bad "volume: another set in there is left alone"
rm -r w/set w/other
check "volume: exactly the Snapshot" 0 "$(same_tree r w; echo $?)"
t20 restore rs r --to w2 --session 1 --method volume --yes > /dev/null
check "volume: an older Snapshot into a new folder" 0 "$(same_tree r1 w2; echo $?)"

# search, and getting old versions
check "find: both versions" 2 "$(t20 find rs 'letter.*' | wc -l | tr -d ' ')"
check "find with a path" 1 "$(t20 find rs '*/notes/*' | wc -l | tr -d ' ')"
t20 find rs nothing.here > /dev/null
check "find: nothing found exits 1" 1 $?
old=$(t20 find rs letter.txt | awk -F'\t' '$2 == 1 {print $1}')
t20 get rs "$old" --to got > /dev/null
check "get: the old version" "version one" "$(cat got/letter.txt)"
t20 get rs $(t20 find rs letter.txt | cut -f1) --to got > /dev/null
check "get: the other version next to it" "version two, longer" "$(cat got/letter~1.txt)"
t20 get rs "$old" --to got2 --folders > /dev/null
check "get --folders: under the full path" "version one" "$(cat got2/r/docs/letter.txt)"

# a damaged copy never replaces a good file
cp rs/S0000001.SEG keep1.seg
off=$(grep -abo 'version one' rs/S0000001.SEG | head -1 | cut -d: -f1)
printf 'V' | dd of=rs/S0000001.SEG bs=1 seek="$off" conv=notrunc 2>/dev/null
mk w3/docs/letter.txt "mine"
t20 restore rs r --to w3 --session 1 --method replace docs/letter.txt > /dev/null
check "damaged copy: restore reports it" 1 $?
check "damaged copy: the file there is kept" "mine" "$(cat w3/docs/letter.txt)"
[ ! -e w3/docs/T20RST.\$\$\$ ] && ok "damaged copy: no temporary file left" || bad "damaged copy: no temporary file left"
cp keep1.seg rs/S0000001.SEG

# ==== rebuild ====================================================================================
t20 list rs --files | LC_ALL=C sort > before.txt
rm rs/CATALOG.CAT rs/CATALOG.BAK
t20 list rs > /dev/null
check "no catalog: the set can't be opened" 1 $?
t20 rebuild rs > /dev/null
check "rebuild" 0 $?
t20 list rs --files | LC_ALL=C sort > after.txt
cmp -s before.txt after.txt && ok "rebuild: the same files" || bad "rebuild: the same files"
check "rebuild: both sessions" 2 "$(sessions rs)"
t20 restore rs r --to out5 --session 1 > /dev/null
check "rebuild: older Snapshots still restore" 0 "$(same_tree r1 out5; echo $?)"
printf 'garbage' > rs/CATALOG.CAT
rm -f rs/CATALOG.BAK
t20 rebuild rs > /dev/null
check "rebuild over a damaged catalog" 2 "$(sessions rs)"

# ==== restore after a crash ==========================================================================
cp -a r r2                                         # as the last finished backup has it
mk r/crash1.txt "one" "2026-07-01 10:00:00"
mk r/crash2.txt "two" "2026-07-01 10:00:00"
t20 backup rs r --test-crash-after 1 > /dev/null
t20 restore rs r --to out6 > /dev/null
check "after a crash: restore gives the last finished backup" 0 "$(same_tree r2 out6; echo $?)"
t20 backup rs r > /dev/null
t20 restore rs r --to out7 > /dev/null
check "after a crash and a new backup: restore gives it" 0 "$(same_tree r out7; echo $?)"
t20 restore rs r --to out8 --session 2 > /dev/null
check "after a crash: older Snapshots still restore" 0 "$(same_tree r2 out8; echo $?)"

# ---- Fast compression ---------------------------------------------------------------------
mkdir -p ctext
i=0; while [ $i -lt 300 ]; do echo "Line $i of a text that repeats itself, as letters and logs do."; i=$((i + 1)); done > ctext/log.txt
cp ctext/log.txt ctext/log2.txt
head -c 100000 /dev/urandom > ctext/noise.bin
i=0; while [ $i -lt 4000 ]; do echo "Report $i: the backup of drive C finished at $((i % 24)):00 with $((i * 7 % 100)) files copied."; i=$((i + 1)); done > ctext/report.txt
printf 'zip' > ctext/packed.zip
head -c 50000 /dev/zero > ctext/zeros.dat
touch -d "2026-01-01 12:00:00" ctext/*
t20 newset cset --name Packed --compress > /dev/null
check "compressed set" "6 6 0 0" "$(t20 backup cset ctext | summary)"
grep -q "compression = fast" cset/SET.INF && ok "SET.INF says compression" || bad "SET.INF says compression"
stored=$(t20 list cset | sed -n 's/^Stored: .* \([0-9]*\) bytes$/\1/p')
total=$(cat ctext/* | wc -c)
[ "$stored" -lt $((total / 2)) ] && ok "compression stores less ($stored of $total)" || bad "compression stores less ($stored of $total)"
check "compressed: verify" 0 "$(t20 verify cset > /dev/null; echo $?)"
t20 restore cset ctext --to cout --method volume --yes > /dev/null
diff -r ctext cout > /dev/null && ok "compressed: restores the same" || bad "compressed: restores the same"
check "compressed: unchanged backup copies nothing" "6 0 6 0" "$(t20 backup cset ctext | summary)"
t20 rebuild cset > /dev/null
t20 restore cset ctext --to cout2 --method volume --yes > /dev/null
diff -r ctext cout2 > /dev/null && ok "compressed: restores after a rebuild" || bad "compressed: restores after a rebuild"
# damage a packed file: restore must notice
mkdir -p one && cp ctext/report.txt one/
t20 newset dset --name Damaged --compress > /dev/null
t20 backup dset one > /dev/null
printf 'XXXX' | dd of=dset/S0000001.SEG bs=1 seek=400 conv=notrunc 2>/dev/null
t20 restore dset one --to cout3 > /dev/null
[ $? -ne 0 ] && [ ! -f cout3/report.txt ] && ok "compressed: damage is found" || bad "compressed: damage is found"

# ---- custom selectors ---------------------------------------------------------------------
mkdir -p csrc/docs csrc/old csrc/Work/Cache
head -c 3000 /dev/urandom > csrc/docs/big.txt
echo small > csrc/docs/small.txt
echo note > csrc/old/note.txt
echo x > csrc/Work/Cache/c.dat
echo y > csrc/Work/plan.doc
touch -d "2020-01-01" csrc/old/note.txt
cat > select.cnf <<'EOF'
# test selectors
selector = Big Text
include = file *.txt larger 1K
selector = Recent Work
include = file * newer 30
exclude = folder Cache
exclude = file *.doc
selector = Broken
include = sometimes *.txt
EOF
sel() { "$CLI" --selectors select.cnf "$@" 2>&1; }
sel selectors | grep -q "include  file \*.txt larger 1K" && ok "selectors: listed with rules" || bad "selectors: listed with rules"
sel selectors | grep -q "line 9: not understood" && ok "selectors: a bad rule is reported" || bad "selectors: a bad rule is reported"
t20 newset selset --name Sel > /dev/null
check "selector by size" "1 1 0 0" "$(sel backup selset csrc --selector 'Big Text' | summary)"
sel list selset --files | grep -q "docs/big.txt" && ok "selector by size: the big one" || bad "selector by size: the big one"
check "selector by date and folder" "2 1 1 0" "$(sel backup selset csrc --selector 'Recent Work' | summary)"
sel list selset --files | grep -q "old/note.txt\|Cache/c.dat\|plan.doc" && bad "selector by date: left out" || ok "selector by date: left out"

# ---- Duplicate ----------------------------------------------------------------------------
mkdir -p dsrc/sub/deeper dsrc/empty
echo one > dsrc/a.txt
head -c 200000 /dev/urandom > dsrc/sub/b.bin
echo three > dsrc/sub/deeper/c.txt
ln -s a.txt dsrc/link
touch -d "2025-05-05 10:00:00" dsrc/a.txt
dup() { "$CLI" duplicate "$@" 2>&1 | grep "^Duplicated"; }
check "duplicate" "Duplicated 4 files: 4 copied (200010 bytes), 0 already the same, 3 folders made, 0 removed, 0 problems" "$(dup dsrc ddst)"
diff -r --no-dereference dsrc ddst > /dev/null && ok "duplicate: the same" || bad "duplicate: the same"
[ "$(stat -c %Y dsrc/a.txt)" = "$(stat -c %Y ddst/a.txt)" ] && ok "duplicate: dates kept" || bad "duplicate: dates kept"
check "duplicate again copies nothing" "Duplicated 4 files: 0 copied (0 bytes), 4 already the same, 0 folders made, 0 removed, 0 problems" "$(dup dsrc ddst)"
echo changed > dsrc/sub/deeper/c.txt
echo extra > ddst/extra.txt
mkdir -p ddst/oldset && echo set > ddst/oldset/SET.INF
check "duplicate: a changed file" "Duplicated 4 files: 1 copied (8 bytes), 3 already the same, 0 folders made, 0 removed, 0 problems" "$(dup dsrc ddst)"
[ -f ddst/extra.txt ] && ok "duplicate: keeps extras without --mirror" || bad "duplicate: keeps extras without --mirror"
check "duplicate --mirror" "Duplicated 4 files: 0 copied (0 bytes), 4 already the same, 0 folders made, 1 removed, 0 problems" "$(dup dsrc ddst --mirror)"
[ ! -f ddst/extra.txt ] && [ -f ddst/oldset/SET.INF ] && ok "mirror: extra gone, backup set kept" || bad "mirror: extra gone, backup set kept"
check "duplicate into itself" "Duplicated 4 files: 4 copied (200012 bytes), 0 already the same, 3 folders made, 0 removed, 0 problems" "$(dup dsrc dsrc/copy)"
[ ! -d dsrc/copy/copy ] && ok "duplicate into itself: no loop" || bad "duplicate into itself: no loop"
rm -rf dsrc/copy
"$CLI" duplicate dsrc/sub dsrc > /dev/null 2>&1
[ $? -ne 0 ] && ok "duplicate: source inside the destination refused" || bad "duplicate: source inside the destination refused"
check "duplicate with a selector" "Duplicated 3 files: 3 copied (200008 bytes), 0 already the same, 3 folders made, 0 removed, 0 problems" "$("$CLI" --selectors select.cnf duplicate dsrc dtxt --selector 'Recent Work' --no-verify 2>&1 | grep '^Duplicated')"

echo "$n tests, $( [ $fail = 0 ] && echo 'all passed' || echo 'some FAILED')"
[ $fail = 0 ] || { echo "--- log ---"; cat log.txt; }
exit $fail
