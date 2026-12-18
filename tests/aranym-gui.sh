#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# Run the GEM program (the test build, build/t20test.app) in ARAnyM on the
# atari-workbench setup, play tests/gui-test.txt and take a screenshot at
# each "mark". Screenshots go to shots/. Restores xaaes.cnf on exit.
#   tests/aranym-gui.sh [seconds to give up after, default 600] [script]
# The script is gui-test.txt (restores) or gui-m6.txt (selectors, compression,
# reports, Duplicate, Preferences: screenshots in shots/m6).
set -euo pipefail
WORK=$HOME/atari-work; LIMIT=${1:-600}; SCRIPT=${2:-gui-test.txt}
A=$WORK/aranym; C=$A/drive_c; CNF=$C/mint/1-19-cur/xaaes/xaaes.cnf
SRC=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)
OUT=$SRC/shots; [ "$SCRIPT" = gui-m6.txt ] && OUT=$SRC/shots/m6; mkdir -p "$OUT"
G=$C/t20gui
FONTS=${FONTS:-/mnt/c/SynologyDrive/AtariDev/Taskbar/gomint/test-fonts}

rm -rf "$G"; mkdir -p "$G/src/docs/letters" "$G/src/games" "$G/src/temp"
cp "$SRC/build/t20test.app" "$G/twenty20.app"
cp "$FONTS"/JIBO09.FNT "$FONTS"/JINN08.FNT "$G/" 2>/dev/null || true
cp "$SRC/tests/$SCRIPT" "$G/T20TEST.TXT"
mkdir -p "$G/mirror/olddir" && echo old > "$G/mirror/old.txt" && echo old > "$G/mirror/olddir/o.txt"
printf 'look = gomint\nsubvolume = C:\\T20GUI\\SRC\n' > "$G/TWENTY20.CNF"
for i in $(seq 1 40); do printf 'Letter %d\n' "$i" > "$G/src/docs/letters/let$i.txt"; done
head -c 40000000 /dev/urandom > "$G/src/games/big.dat"
head -c 300000 /dev/urandom > "$G/src/games/game.prg"
printf 'scratch' > "$G/src/temp/x.tmp"

cp "$CNF" /tmp/xaaes.cnf.t20bak
trap 'cp /tmp/xaaes.cnf.t20bak "$CNF"; pkill -f aranym-mmu || true' EXIT
sed -i 's|^run c:\\test\\demo.prg$|run c:\\t20gui\\twenty20.app|' "$CNF"
grep -q t20gui "$CNF" || echo 'run c:\t20gui\twenty20.app' >> "$CNF"

pgrep -x Xvfb >/dev/null || { Xvfb :99 -screen 0 1024x768x24 >/dev/null 2>&1 & sleep 2; }
export DISPLAY=:99 SDL_AUDIODRIVER=dummy
pkill -f aranym-mmu || true
cd "$A" && (timeout $((LIMIT + 30)) "$WORK/aranym-bin/bin/aranym-mmu" -c config >/tmp/aranym.log 2>&1 &)
shot() { import -display :99 -window root /tmp/raw.png
         convert /tmp/raw.png -crop 640x480+192+144 +repage "$OUT/$1.png"; echo "shot $1"; }
MARKS=$(grep -c '^mark ' "$SRC/tests/$SCRIPT")
end=$((SECONDS + LIMIT)); n=0
while [ $SECONDS -lt $end ]; do
    sleep 1
    M=$(ls "$G" | grep -i '^t20mark.txt$' || true)
    if [ -n "$M" ]; then
        sleep 1; shot "$(tr -d '\r\n' < "$G/$M")"; rm -f "$G/$M"; n=$((n + 1))
    fi
    pgrep -f aranym-mmu >/dev/null || break
    if [ $n -ge "$MARKS" ]; then sleep 8; break; fi
done
echo "--- TWENTY20.LOG"; cat "$G"/[Tt][Ww][Ee][Nn][Tt][Yy]20.[Ll][Oo][Gg] 2>/dev/null || echo "(none)"
echo "--- TWENTY20.CNF"; cat "$G"/[Tt][Ww][Ee][Nn][Tt][Yy]20.[Cc][Nn][Ff] 2>/dev/null || true
echo "$n screenshots in $OUT"

# what the restores made (hostfs may lower-case names: compare without case)
lc() { (cd "$1" && find . -type f | tr 'A-Z' 'a-z' | sort); }
ok=1
check() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "WRONG $1"; echo "  got:  $2" | tr '\n' ' '; echo; ok=0; fi; }
if [ "$SCRIPT" = gui-m6.txt ]; then
    L=$(cat "$G"/[Tt][Ww][Ee][Nn][Tt][Yy]20.[Ll][Oo][Gg] 2>/dev/null || true)
    S=$(ls "$G" | grep -i '^select.cnf$' || true)
    check "SELECT.CNF" "$( [ -n "$S" ] && grep -v '^#' "$G/$S" | grep . | tr -d '\r' | tr '\n' '|')" \
        "selector = Letters Only|include = file let* smaller 10K|exclude = folder games|"
    echo "$L" | grep -q "Session 1: 40 chosen, 40 copied" && echo "ok    backup with the new selector" || { echo "WRONG backup with the new selector"; ok=0; }
    P=$(ls "$G" | grep -i '^pset$' || true)
    grep -qi "compression = fast" "$G/$P"/[Ss][Ee][Tt].[Ii][Nn][Ff] 2>/dev/null && echo "ok    the set is compressed" || { echo "WRONG the set is compressed"; ok=0; }
    O=$(ls "$G" | grep -i '^mirror$' || true)
    check "duplicate made a mirror" "$(lc "$G/$O" | tr '\n' ' ')" "$(lc "$G/src" | grep -v temp/ | tr '\n' ' ')"
    if cmp -s "$G/$O/games/big.dat" "$G/src/games/big.dat"; then echo "ok    big.dat duplicated"; else echo "WRONG big.dat duplicated"; ok=0; fi
    [ $ok = 1 ] && echo "milestone 6: all as expected"
    exit 0
fi
O=$(ls "$G" | grep -i '^out1$' || true)
check "files from a backup" "$( [ -n "$O" ] && lc "$G/$O" | tr '\n' ' ')" "./docs/letters/let1.txt ./games/game.prg "
O=$(ls "$G" | grep -i '^out2$' || true)
check "whole volume" "$( [ -n "$O" ] && lc "$G/$O" | tr '\n' ' ')" "$(lc "$G/src" | tr '\n' ' ')"
if [ -n "$O" ] && cmp -s "$G/$O/games/big.dat" "$G/src/games/big.dat"; then echo "ok    big.dat the same"; else echo "WRONG big.dat"; ok=0; fi
O=$(ls "$G" | grep -i '^out3$' || true)
check "found files" "$( [ -n "$O" ] && lc "$G/$O" | tr '\n' ' ')" "./c/t20gui/src/docs/letters/let1.txt ./c/t20gui/src/docs/letters/let10.txt "
[ $ok = 1 ] && echo "restores: all as expected"
