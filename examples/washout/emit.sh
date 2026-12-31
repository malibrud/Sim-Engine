#!/bin/sh
# -----------------------------------------------------------------------------
#  Emit the washout example, and optionally build and run it. The POSIX twin
#  of emit.ps1.
#
#  `sec --emit` writes the generated model and its build.ps1 / build.sh;
#  building and running are separate steps (SPECIFICATION 12.4), which is what
#  --build and --run are for.
#
#      examples/washout/emit.sh                     emit PulseX
#      examples/washout/emit.sh --run               emit, build, run
#      examples/washout/emit.sh --run --no-open     do not open the CSV
#      examples/washout/emit.sh Washout.se-sim
#      examples/washout/emit.sh --out build/mine --run
#
#  --run opens the recorded CSV in whatever program this machine opens a .csv
#  with (xdg-open, or open on macOS), as double-clicking it would; --no-open
#  suppresses that.
#
#  PulseX.se-sim is the default because it is the one that DRIVES the channel: a
#  rectangular pulse into X, recorded at 100 Hz. Washout.se-sim roots the same
#  node with nothing wired to its inputs, for a host to drive across the
#  boundary, so it emits but has nothing to record.
#
#  Exit status: 0 on success, 1 if sec, the compiler or the model reported a
#  failure, 2 if sec or a compiler could not be found.
# -----------------------------------------------------------------------------
set -e

sim=PulseX.se-sim
out=build/washout
build=0
run=0
open=1
while [ $# -gt 0 ]; do
    case "$1" in
        --sim)     shift; sim=$1 ;;
        --out)     shift; out=$1 ;;
        --build)   build=1 ;;
        --run)     run=1 ;;
        --no-open) open=0 ;;
        -h|--help) sed -n '2,27p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
        -*)        echo "emit: unknown option '$1'" >&2; exit 2 ;;
        *)         sim=$1 ;;
    esac
    shift
done

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)

# Accept a bare name, a name with the extension, or a path. A path is taken
# relative to where the script was run from, before the cd below.
sim_path=
for p in "$sim" "$here/$sim" "$here/$sim.se-sim"; do
    if [ -f "$p" ]; then sim_path=$p; break; fi
done
if [ -z "$sim_path" ]; then
    echo "emit: no such sim file: $sim" >&2
    echo "emit: this example has $(cd "$here" && ls *.se-sim | tr '\n' ' ')" >&2
    exit 2
fi
sim_abs="$(cd "$(dirname "$sim_path")" && pwd)/$(basename "$sim_path")"
case "$sim_abs" in
    "$root"/*) sim_rel=${sim_abs#"$root"/} ;;
    *)         sim_rel=$sim_abs ;;
esac

cd "$root"
sec=build/sec
if [ ! -x "$sec" ]; then
    echo "emit: $root/$sec not found; run build.sh first" >&2
    exit 2
fi

# `examples` and `stdlib` are the roots: the example's own package, and the
# library it is built out of.
if [ -z "$out" ]; then echo "emit: --out needs a directory" >&2; exit 2; fi
rm -rf "$out"
"$sec" --emit -I examples -I stdlib -o "$out" "$sim_rel" || exit 1
if [ $build = 0 ] && [ $run = 0 ]; then
    echo "emit: $sim_rel -> $out"
    exit 0
fi

# The emitted build.sh finds the compiler itself ($CXX, else c++). Its output,
# the compiler's included, is captured so it can be checked for warnings.
cd "$out"
out_abs=$(pwd)
set +e
log=$(sh ./build.sh exe 2>&1)
code=$?
set -e
if [ $code -ne 0 ]; then
    echo "emit: the generated C++ did not compile" >&2
    printf '%s\n' "$log" >&2
    if [ $code -eq 2 ]; then exit 2; fi
    exit 1
fi
if printf '%s\n' "$log" | grep -q 'warning'; then
    echo "emit: the generated C++ compiled with warnings" >&2
    printf '%s\n' "$log" >&2
fi
exe=
for f in build/release/bin/*; do
    if [ -f "$f" ] && [ -x "$f" ]; then exe=$f; break; fi
done
if [ -z "$exe" ]; then
    echo "emit: build.sh succeeded but left no executable in build/release/bin" >&2
    exit 1
fi
echo "emit: built $out_abs/$exe"
if [ $run = 0 ]; then exit 0; fi

set +e
"./$exe"
code=$?
set -e
if [ $code -ne 0 ]; then
    echo "emit: the model exited $code" >&2
    exit 1
fi

# What the run left behind. A sim with no `record:` block writes no CSV,
# which is worth saying rather than leaving the reader to wonder.
csv=
for f in *.csv; do
    if [ -f "$f" ]; then csv=$f; break; fi
done
if [ -z "$csv" ]; then
    echo "emit: the run recorded no CSV ($sim_rel has no \`record:\` block)"
    exit 0
fi
rows=$(( $(wc -l < "$csv") - 1 ))
echo "emit: $out_abs/$csv ($rows rows)"
head -n 4 "$csv" | sed 's/^/      /'

# Hand it to whatever opens a .csv on this machine, as a double-click would.
# --no-open is for a shell where a window appearing is not wanted, or there
# is no desktop to show one on.
if [ $open = 1 ]; then
    if command -v xdg-open >/dev/null 2>&1; then
        xdg-open "$csv" >/dev/null 2>&1 &
    elif command -v open >/dev/null 2>&1; then
        open "$csv" >/dev/null 2>&1 &
    else
        echo "emit: could not open the CSV: neither xdg-open nor open is installed"
    fi
fi
exit 0
