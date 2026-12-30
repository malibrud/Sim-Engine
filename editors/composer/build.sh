#!/bin/bash
# Builds the composer for Linux into build/linux. Uses $CXX if set, else c++. $OUT is another
# folder to build in, which has to be under this one.
#   ./build.sh            optimized, with symbols
#   ./build.sh debug      unoptimized, under the address and undefined behaviour sanitizers
#   ./build.sh test       builds and runs the tests, which need an X display
#   ./build.sh run FILE   builds, then opens FILE
# It wants the headers of X11, Xrandr and OpenGL: on Debian and Ubuntu libx11-dev, libxrandr-dev
# and libgl-dev.
set -u
cd "$(dirname "$0")" || exit 2
target=${1:-release}
[ $# -gt 0 ] && shift
CXX=${CXX:-c++}
if ! command -v "$CXX" >/dev/null 2>&1; then echo "build: \`$CXX\` not found. Install g++ or clang++, or set CXX."; exit 2; fi

out=${OUT:-build/linux}
exe=composer
flags="-std=c++17 -Wall -Wextra -Wno-missing-field-initializers -Wno-format-truncation -g -pthread"
case $target in
    debug) flags="$flags -O0 -fsanitize=address,undefined"; exe=composer.debug ;;
    test)  flags="$flags -O2 -DCOMPOSER_TESTS"; exe=composer.test ;;
    *)     flags="$flags -O2 -DNDEBUG" ;;
esac
libs="-lX11 -lXrandr -lGL -ldl"

# sec's part again only when something of it is newer, or it was another compiler's, and then
# beside the composer's own.
obj=$out/$exe.obj
mkdir -p "$obj"
engine=
if [ ! -f "$obj/engine.o" ] || [ "$(cat "$obj/with" 2>/dev/null)" != "$CXX $flags" ] ||
   [ -n "$(find ../../src code/engine.cpp -type f -newer "$obj/engine.o" -print -quit)" ]; then
    rm -f "$obj/engine.o"
    $CXX $flags -c code/engine.cpp -o "$obj/engine.o" &
    engine=$!
fi
$CXX $flags -c code/all.cpp -o "$obj/all.o"
ok=$?
if [ -n "$engine" ]; then
    if wait "$engine"; then echo "$CXX $flags" >"$obj/with"; else ok=1; fi
fi
# Built under another name and swapped in, so a failed build leaves the last good one, and a copy
# that is open keeps running.
if [ $ok != 0 ] || ! $CXX $flags -o "$out/$exe.new" "$obj/all.o" "$obj/engine.o" $libs; then echo 'build: FAILED'; exit 1; fi
mv -f "$out/$exe.new" "$out/$exe"
echo "build: $out/$exe"

if [ "$target" = test ]; then
    # The model and the parts with the mouse, at the same time.
    root=$(cd ../.. && pwd)
    parts='model program editing wiring blocks groups edge simulate export'
    pids=
    for part in $parts; do "$out/$exe" "$root" "$part" >"$out/$part.log" 2>&1 & pids="$pids $!"; done
    # The file dialogs with a desktop made up for them.
    if command -v dbus-run-session >/dev/null 2>&1 && python3 -c 'import dbus, gi' 2>/dev/null; then
        COMPOSER_TEST_BUS=1 dbus-run-session -- "$out/$exe" "$root" dialogs >"$out/dialogs.log" 2>&1 & pids="$pids $!"
        parts="$parts dialogs"
    else echo 'composer dialogs: SKIPPED, it wants dbus-run-session, and dbus and gi for python3'; fi
    failed=0
    set -- $pids
    for part in $parts; do
        wait "$1"
        code=$?
        shift
        cat "$out/$part.log"
        [ $code = 0 ] && continue
        failed=1
        grep -q "composer $part:" "$out/$part.log" || echo "composer $part: STOPPED part way, exit $code"
    done
    exit $failed
fi
if [ "$target" = run ]; then exec "$out/$exe" "$@"; fi
exit 0
