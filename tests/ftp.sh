#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# FTP tests for the Twenty20 engine: tests/ftp.sh path/to/t20cli
# Runs tests/ftpd.py, and does the same work on an FTP set and on a folder
# set: the two must give the same results.
CLI=$(cd "$(dirname "${1:-build/t20cli}")" && pwd)/$(basename "${1:-build/t20cli}")
FTPD=$(cd "$(dirname "$0")" && pwd)/ftpd.py
W=$(mktemp -d /tmp/t20ftp.XXXXXX)
PORT=$((20000 + $$ % 20000))
PID=
stop_server() { [ -n "$PID" ] && kill "$PID" 2>/dev/null; wait "$PID" 2>/dev/null; PID=; }
start_server() {   # start_server [FTPD_DROP [FTPD_HANGUP]]
    stop_server
    FTPD_DROP=${1:-0} FTPD_HANGUP=${2:-0} python3 "$FTPD" "$W/root" "$PORT" t20 's3cr@t' > "$W/ftpd.txt" 2>&1 &
    PID=$!
    i=0
    while [ $i -lt 50 ] && ! grep -q serving "$W/ftpd.txt"; do sleep 0.1; i=$((i + 1)); done
}
trap 'stop_server; rm -rf "$W"' EXIT
cd "$W" || exit 1
fail=0
n=0

ok()   { n=$((n + 1)); echo "ok   $1"; }
bad()  { n=$((n + 1)); echo "FAIL $1"; fail=1; }
check() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1: expected '$2', got '$3'"; fi; }
t20() { "$CLI" "$@" 2>>log.txt; }
summary() { sed -n 's/^Session [0-9]*: \([0-9]*\) chosen, \([0-9]*\) copied.*, \([0-9]*\) already in the set, \([0-9]*\) errors$/\1 \2 \3 \4/p'; }
# the same command on the folder set and the FTP set: the outputs must match
both() {   # both NAME COMMAND ARGS... (SET stands for the set)
    name=$1; shift
    a=$(t20 $(echo "$@" | sed "s|SET|$L|g") 2>&1; echo "exit $?")
    b=$(t20 $(echo "$@" | sed "s|SET|$U|g") 2>&1; echo "exit $?")
    b=$(printf '%s\n' "$b" | sed "s|$UW|$L|g")
    if [ "$a" = "$b" ]; then ok "$name"; else bad "$name"; printf 'folder:\n%s\nftp:\n%s\n' "$a" "$b"; fi
}

mk() { mkdir -p "$(dirname "$1")"; printf '%s' "$2" > "$1"; touch -d "${3:-2026-01-01 12:00:00}" "$1"; }
mk src/readme.txt "hello"
mk src/docs/letter.txt "Dear Joshua"
mk src/docs/copy/readme.txt "hello"
mk src/work/notes.tmp "temp file"
mkdir -p src/empty
head -c 3000000 /dev/urandom > src/big.bin
head -c 200000 /dev/urandom > src/docs/mid.bin

start_server
U="ftp://t20:s3cr%40t@127.0.0.1:$PORT/sets/main"
UW="ftp://t20@127.0.0.1:$PORT/sets/main"       # as messages show it: no password
L=$W/local

# ---- making sets ------------------------------------------------------------------
t20 newset "$U" --name Main --segment-mb 1 > out.txt
check "newset on FTP" 0 $?
[ -f root/sets/main/SET.INF ] && ok "the directories were made" || bad "the directories were made"
t20 newset "$L" --name Main --segment-mb 1 > /dev/null
t20 newset "$U" --name Again > /dev/null
check "newset refuses a directory that holds a set" 1 $?
grep -q s3cr out.txt log.txt && bad "the password is never shown" || ok "the password is never shown"
t20 list "ftp://t20:wrong@127.0.0.1:$PORT/sets/main" > /dev/null
check "a wrong password is refused" 1 $?
grep -q "login refused" log.txt && ok "and says so" || bad "and says so"
t20 list "ftp://t20:s3cr%40t@127.0.0.1:$PORT/nothing" > /dev/null
check "no such directory" 1 $?

# ---- backups: the same as a folder set -------------------------------------------------
both "first backup" backup SET src
both "verify (several segments)" verify SET
both "unchanged: nothing copied" backup SET src
mk src/docs/letter.txt "Dear Joshua, again" "2026-02-01 10:00:00"
mk src/new.txt "new"
both "incremental" backup SET src
both "the catalog" list SET --files
both "the Snapshot" list SET --snapshot src
check "segments on the server" "$(ls local | sort)" "$(ls root/sets/main | sort)"
check "segments the same size (only the set's ID and times differ)" \
    "$(cd local && wc -c S*.SEG)" "$(cd root/sets/main && wc -c S*.SEG)"

# ---- restores ----------------------------------------------------------------------------
t20 restore "$U" src --to out1 --method volume --yes > /dev/null
check "restore a whole volume" 0 $?
diff -r src out1 > /dev/null && ok "  is the same as the source" || bad "  is the same as the source"
t20 restore "$U" src --to out2 --session 1 docs/letter.txt > /dev/null
check "restore an older version" "Dear Joshua" "$(cat out2/docs/letter.txt)"
both "find" find SET '*.bin'
ID=$(t20 find "$U" big.bin | cut -f1)
t20 get "$U" "$ID" --to out3 > /dev/null
cmp -s src/big.bin out3/big.bin && ok "get a found file" || bad "get a found file"

# ---- crashes and the catalog ----------------------------------------------------------------
mk src/crash1.txt "one"
mk src/crash2.txt "two"
t20 backup "$U" src --test-crash-after 1 > /dev/null
check "crash part-way: backup stops" 4 $?
t20 backup "$U" src > out.txt
check "the next backup goes on" 0 $?
ls root/sets/main | grep -q '\.CUT$' && ok "the cut segment is put aside" || bad "the cut segment is put aside"
mk src/nocat.txt "no catalog"
t20 backup "$U" src --test-no-catalog > /dev/null
t20 backup "$U" src > /dev/null
check "catalog out of date: backup refuses" 3 $?
t20 update "$U" > /dev/null
check "update" 0 $?
before=$(t20 list "$U" --files)
t20 rebuild "$U" > /dev/null
check "rebuild" 0 $?
check "rebuilt catalog is the same" "$before" "$(t20 list "$U" --files)"
check "verify after all that" 0 "$(t20 verify "$U" > /dev/null; echo $?)"

# ---- a server that cuts transfers off ------------------------------------------------------
start_server 3
mk src/drop/a.bin "$(head -c 50000 /dev/urandom | base64)"
mk src/drop/b.bin "$(head -c 50000 /dev/urandom | base64)"
timeout 120 "$CLI" backup "$U" src > /dev/null 2>>log.txt
r=$?
[ $r -ne 0 ] && [ $r -ne 124 ] && ok "a cut-off transfer fails the backup ($r)" || bad "a cut-off transfer fails the backup ($r)"
start_server
t20 backup "$U" src > /dev/null 2>&1
t20 backup "$U" src > out.txt
r=$?
[ $r -eq 0 ] || { t20 update "$U" > /dev/null; t20 backup "$U" src > out.txt; r=$?; }
check "then the set goes on" 0 $r
check "and verifies" 0 "$(t20 verify "$U" > /dev/null; echo $?)"
t20 restore "$U" src --to out4 --method volume --yes > /dev/null
diff -r src out4 > /dev/null && ok "and restores the same" || bad "and restores the same"

# ---- a server that hangs up after an upload, with no reply ------------------------------------
start_server 0 2
H="ftp://t20:s3cr%40t@127.0.0.1:$PORT/sets/hang"
t20 newset "$H" --name Hang --segment-mb 1 > /dev/null
t20 backup "$H" src > out.txt
check "no reply after an upload: the file is checked and the backup goes on" 0 $?
grep -q "no reply\|closed the connection" log.txt && ok "the log says what happened" \
    || bad "the log says what happened"
check "and verifies" 0 "$(t20 verify "$H" > /dev/null; echo $?)"
rm -rf out5
t20 restore "$H" src --to out5 --method volume --yes > /dev/null
diff -r src out5 > /dev/null && ok "and restores the same" || bad "and restores the same"

# ---- a backup that broke off: the next one starts without reading the leftovers -------------
B="ftp://t20:s3cr%40t@127.0.0.1:$PORT/sets/broke"
start_server
t20 newset "$B" --name Broke --segment-mb 1 > /dev/null
start_server 3
timeout 120 "$CLI" backup "$B" src > /dev/null 2> err.txt
cat err.txt >> log.txt
grep -q "broke off" err.txt && ok "a broken-off backup says so" || bad "a broken-off backup says so"
start_server
t20 backup "$B" src > out.txt
check "the next backup puts the leftovers aside and goes on" 0 $?
grep -q "renamed to" log.txt && ok "and the log names them" || bad "and the log names them"

echo "$n tests, $( [ $fail = 0 ] && echo 'all passed' || echo 'SOME FAILED')"
[ $fail = 0 ] || { echo "--- log"; tail -20 log.txt; }
exit $fail
