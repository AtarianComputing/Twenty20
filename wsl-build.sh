#!/bin/bash
# Build Twenty20 in WSL with the atari-workbench mintelf toolchain.
#   wsl-build.sh          Atari builds into ~/twenty20/build, copied back to build/
#   wsl-build.sh test     host build and tests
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
