#!/bin/bash
# Build Twenty20 in WSL with the atari-workbench mintelf toolchain.
#   wsl-build.sh          Atari builds into ~/twenty20/build, copied back to build/
#   wsl-build.sh test     host build and tests
#   wsl-build.sh release  Atari builds packed as dist/twenty20-VERSION.zip: a
#                         TWENTY20 folder with the program, its icons, T20CLI.TTP
#                         and the fonts (from GoMiNT: FONTS=folder to take them elsewhere)
# Builds run in the WSL home folder and only the results are copied back:
# files written straight into the synced folder have come out cut short.
set -e
SRC=$(dirname "$(readlink -f "$0")")
MODE=${1:-atari}
W=$HOME/twenty20
rm -rf "$W" && mkdir -p "$W"
(cd "$SRC" && tar cf - --exclude=build --exclude=dist --exclude=.git .) | (cd "$W" && tar xf -)
cd "$W"
export PATH=$HOME/atari-work/cross/bin:$PATH
case $MODE in
    test)
        make test
        ;;
    release)
        make all
        VER=$(sed -n 's/^#define T20_VERSION "\(.*\)"/\1/p' src/version.h)
        FONTS=${FONTS:-$SRC/../../Taskbar/gomint/test-fonts}
        P=$W/pack/TWENTY20
        mkdir -p "$P"
        cp build/twenty20.app "$P/TWENTY20.APP"
        cp build/t20cli.ttp "$P/T20CLI.TTP"
        cp art/TWENTY20.RSC "$P/TWENTY20.RSC"
        cp "$FONTS/JIBO09.FNT" "$FONTS/JINN08.FNT" "$P/"
        mkdir -p "$SRC/dist"
        rm -f "$W/twenty20-$VER.zip"
        # no zip in WSL without root: Python's zipfile makes it
        (cd "$W/pack" && python3 - "$W/twenty20-$VER.zip" <<'PY'
import os, sys, zipfile
with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED) as z:
    z.write("TWENTY20", "TWENTY20/")
    for f in sorted(os.listdir("TWENTY20")):
        z.write(os.path.join("TWENTY20", f), "TWENTY20/" + f)
PY
        )
        cp "$W/twenty20-$VER.zip" "$SRC/dist/twenty20-$VER.zip.tmp"
        mv -f "$SRC/dist/twenty20-$VER.zip.tmp" "$SRC/dist/twenty20-$VER.zip"
        python3 -m zipfile -l "$SRC/dist/twenty20-$VER.zip"
        ;;
    *)
        make all
        ls -l build/twenty20.app build/t20cli.ttp
        mkdir -p "$SRC/build"
        for F in twenty20.app t20cli.ttp; do
            cp "build/$F" "$SRC/build/$F.tmp"
            mv -f "$SRC/build/$F.tmp" "$SRC/build/$F"
            cmp "build/$F" "$SRC/build/$F"
        done
        echo "copied to $SRC/build"
        ;;
esac
