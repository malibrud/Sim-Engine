#!/bin/sh
# ---------------------------------------------------------------------------
#  Builds everything: sec into build/, and the composer into
#  editors/composer/build/linux/. Each has its own build.sh, which this runs,
#  the two at the same time. Uses $CXX if set, else c++.
#      ./build-all.sh           release
#      ./build-all.sh debug     both unoptimized
#      ./build-all.sh pull      git pull first, then release
#
#  LF only: sh chokes on CRLF line endings.
# ---------------------------------------------------------------------------
cd "$(dirname "$0")" || exit 2

# One function, read whole before it runs, since a pull may replace this file.
main() {
    case ${1:-release} in
        release) kind=release ;;
        debug)   kind=debug ;;
        pull)    kind=release; git pull --ff-only || exit 1 ;;
        *)       echo "usage: ./build-all.sh [debug | pull]" >&2; exit 2 ;;
    esac
    mkdir -p build
    ./build.sh $kind >build/build-sec.log 2>&1 &
    sec=$!
    ./editors/composer/build.sh $kind
    composer=$?
    wait $sec
    sec=$?
    cat build/build-sec.log
    if [ $sec != 0 ] || [ $composer != 0 ]; then
        [ $sec = 0 ] || echo "build-all: sec FAILED" >&2
        [ $composer = 0 ] || echo "build-all: the composer FAILED" >&2
        exit 1
    fi
    echo "build-all: done"
    exit 0
}
main "$@"
