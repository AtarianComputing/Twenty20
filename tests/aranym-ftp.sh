#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The GEM program against an FTP server, in ARAnyM (atari-workbench setup).
# Runs ARAnyM and tests/ftpd.py in a network namespace of their own (no root
# needed): the host end of ARAnyM's tap0 is 192.168.0.1, the Atari 192.168.0.2.
# FreeMiNT gets inet4.xdd and nfeth.xif from the FreeMiNT distribution for
# the run. Plays tests/gui-ftp.txt, takes screenshots into shots/, then
# checks what the server holds and what was restored.
#   tests/aranym-ftp.sh [seconds to give up after, default 600]
WORK=$HOME/atari-work; LIMIT=${1:-600}
SRC=$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)

if [ -z "$T20_IN_NETNS" ]; then
    export T20_IN_NETNS=1
    exec unshare --user --map-root-user --net bash "$0" "$@"
fi

set -u
A=$WORK/aranym; C=$A/drive_c; SYS=$C/mint/1-19-cur
CNF=$SYS/xaaes/xaaes.cnf; MCNF=$SYS/mint.cnf
DIST=$(ls -d "$WORK"/dl/freemint-latest/x/aranym-*/drive_c/mint/1-19-* | head -1)
OUT=$SRC/shots/ftp; mkdir -p "$OUT"; rm -f "$OUT"/*.png
G=$C/t20ftp; ROOT=/tmp/t20ftp-root
FONTS=${FONTS:-/mnt/c/SynologyDrive/AtariDev/Taskbar/gomint/test-fonts}

rm -rf "$G" "$ROOT"; mkdir -p "$G/src/docs" "$G/src/games" "$ROOT"
cp "$SRC/build/t20test.app" "$G/twenty20.app"
cp "$FONTS"/JIBO09.FNT "$FONTS"/JINN08.FNT "$G/" 2>/dev/null || true
cp "$SRC/tests/gui-ftp.txt" "$G/T20TEST.TXT"
printf 'look = gomint\nsubvolume = C:\\T20FTP\\SRC\nlast_source = C:\\T20FTP\\SRC\n' > "$G/TWENTY20.CNF"
for i in $(seq 1 20); do printf 'Note %d\n' "$i" > "$G/src/docs/note$i.txt"; done
head -c 3000000 /dev/urandom > "$G/src/games/big.dat"
head -c 70000 /dev/urandom > "$G/src/games/game.prg"

cp "$CNF" /tmp/xaaes.cnf.t20ftp; cp "$MCNF" /tmp/mint.cnf.t20ftp
cleanup() {
    cp /tmp/xaaes.cnf.t20ftp "$CNF"; cp /tmp/mint.cnf.t20ftp "$MCNF"
    rm -f "$SYS/inet4.xdd" "$SYS/nfeth.xif"
    pkill -f aranym-mmu; kill "$FTPD" 2>/dev/null
}
trap cleanup EXIT
cp "$DIST/inet4.xdd" "$SYS/"; cp "$DIST/aranym/nfeth.xif" "$SYS/"
sed -i 's|^run c:\\test\\demo.prg$|run c:\\t20ftp\\twenty20.app|' "$CNF"
grep -q t20ftp "$CNF" || echo 'run c:\t20ftp\twenty20.app' >> "$CNF"
sed -i 's|^GEM=|exec u:/bin/bash u:/bin/eth0-config.sh\nGEM=|' "$MCNF"

ip link set lo up
python3 "$SRC/tests/ftpd.py" "$ROOT" 2121 t20 's3cr@t' 0.0.0.0 > /tmp/t20ftpd.log 2>&1 &
FTPD=$!

pgrep -x Xvfb >/dev/null || { Xvfb :99 -screen 0 1024x768x24 >/dev/null 2>&1 & sleep 2; }
export DISPLAY=:99 SDL_AUDIODRIVER=dummy PATH=$WORK/aranym-bin/bin:$PATH   # aranym runs aratapif from the PATH
cd "$A" && (timeout $((LIMIT + 30)) "$WORK/aranym-bin/bin/aranym-mmu" -c config >/tmp/aranym-ftp.log 2>&1 &)
shot() { import -display :99 -window root /tmp/rawftp.png
         convert /tmp/rawftp.png -crop 640x480+192+144 +repage "$OUT/$1.png"; echo "shot $1"; }
MARKS=$(grep -c '^mark ' "$SRC/tests/gui-ftp.txt")
end=$((SECONDS + LIMIT)); n=0
while [ $SECONDS -lt $end ]; do
    sleep 1
    M=$(ls "$G" | grep -i '^t20mark.txt$' || true)
    if [ -n "$M" ]; then
        sleep 1; shot "$(tr -d '\r\n' < "$G/$M")"; rm -f "$G/$M"; n=$((n + 1))
    fi
    pgrep -f aranym-mmu >/dev/null || break
    if [ "$n" -ge "$MARKS" ]; then sleep 8; break; fi
done
echo "--- network: $(ip -brief addr show tap0 2>/dev/null)"
echo "--- TWENTY20.LOG"; cat "$G"/[Tt][Ww][Ee][Nn][Tt][Yy]20.[Ll][Oo][Gg] 2>/dev/null || echo "(none)"
echo "--- on the server"; (cd "$ROOT" && find . -type f | sort)
echo "$n screenshots in $OUT"
ok=1
[ -f "$ROOT/sets/remote/SET.INF" ] && echo "ok    the set is on the server" || { echo "WRONG no set on the server"; ok=0; }
O=$(ls "$G" | grep -i '^out$' || true)
if [ -n "$O" ] && diff -r -i <(cd "$G/src" && find . -type f | tr A-Z a-z | sort) \
        <(cd "$G/$O" && find . -type f | tr A-Z a-z | sort) >/dev/null \
   && cmp -s "$G/src/games/big.dat" "$G/$O/games/big.dat"; then
    echo "ok    restored from the server: the same as the source"
else
    echo "WRONG the restore"; ok=0
fi
[ $ok = 1 ] && echo "FTP in ARAnyM: all as expected"
