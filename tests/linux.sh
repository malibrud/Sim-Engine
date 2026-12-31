#!/usr/bin/env bash
# -----------------------------------------------------------------------------
#  The Linux leg of the test suite: g++ and clang++.
#
#  MSVC accepting the generated code does not mean g++ or clang++ will: a
#  narrowing in braces is a warning on one and an error on another, and
#  d59e477 fixed a set of g++ warnings that no Windows run could have shown.
#  So the code the suite compiles with MSVC is compiled here as well, with both
#  compilers, and the few things only Linux executes are run:
#
#    sec              the compiler itself, with build.sh's flags
#    models           every emitted model, `build.sh exe`, warning-free
#    cppfail          the cases that MUST NOT compile still fail, at the .se
#                     line, naming the confined member and its type
#    syntax           models too big to build in a suite run, checked by a
#                     warning-free syntax-only compile with build.sh's flags
#    Decay            `build.sh test` under AddressSanitizer and UBSan, and the
#                     release run against exp(-2t)
#    udp_host.cpp     se.net over loopback, through the POSIX sockets branch
#    tcp_host.cpp     se.net's TCP nodes the same way
#    pipe_test.py     --pipe, through the Python client in examples/pipe
#    userinput        examples/user_input through evdev: a joystick that is not
#                     there, and a key name that is not a key
#    c_host.c         the C interface as a .so: se_ exports only, found by name
#                     with dlsym, and the run's table byte for byte the exe's
#
#  tests/run.ps1 emits the models with sec.exe and hands their directories to
#  this script through WSL, once; it can equally be run on a Linux box against
#  directories emitted there. Each model is COPIED into the work directory
#  before it is built, so the emitted trees and their MSVC builds are never
#  touched. The compiles run in parallel; the runs do not, since two copies of
#  udp_host or tcp_host would fight over the same ports.
#
#      tests/linux.sh [--cppfail DIR:MEMBER:LEGAL:TYPE]... [--syntax DIR]... DIR...
#
#  DIRs are relative to the checkout. A --cppfail DIR must fail to compile,
#  naming MEMBER on TYPE, and must not mention LEGAL (the member on the next
#  line, which has to keep working). A --syntax DIR is only parsed and checked,
#  never built. The output is run.ps1's: one `ok` or
#  `FAIL` line per check per compiler, and the compiler's text after a FAIL.
#  Exit status 0 means every check passed.
#
#  LF only, like every shell script here.
# -----------------------------------------------------------------------------
set -u

cd "$(dirname "$0")/.."
root=$(pwd)
work=${SE_LINUX_WORK:-/tmp/se-linux}

# ---- one job, run by the parallel pool below --------------------------------
#  A job writes its exit status and its compiler text beside each other, and the
#  summary reads them back in a fixed order, so the report does not depend on
#  which job finished first.
copy_model() {   # DIR DEST: the emitted files, without the MSVC build tree
    mkdir -p "$2"
    find "$root/$1" -maxdepth 1 -type f -exec cp {} "$2" \;
}

if [ "${1:-}" = --job ]; then
    kind=$2; cxx=$3; dir=$4
    res=$work/res/$cxx
    mkdir -p "$res"
    case $kind in
        sec)
            # build.sh's flags, into the work directory: build.sh itself
            # writes build/sec, which two compilers cannot share.
            $cxx -std=c++17 -Wall -Wextra -O2 -DNDEBUG -o "$work/$cxx/sec" src/unity.cpp \
                >"$res/sec.log" 2>&1
            echo $? >"$res/sec.rc" ;;
        model)
            name=$(basename "$dir")
            [ "$name" = emit ] && name=$(basename "$(dirname "$dir")")
            t=$work/$cxx/$name
            copy_model "$dir" "$t"
            (cd "$t" && CXX=$cxx sh ./build.sh exe) >"$res/$name.log" 2>&1
            echo $? >"$res/$name.rc" ;;
        syntax)
            name=$(basename "$dir")
            t=$work/$cxx/$name
            copy_model "$dir" "$t"
            # build.sh's flags, but no code generated: the model's own file
            # and main.cpp, not the C interface's.
            (cd "$t" && $cxx -std=c++20 -Wall -Wextra -fsyntax-only main.cpp \
                $(ls *.cpp | grep -v -e '^main\.cpp$' -e '_c\.cpp$')) >"$res/$name.log" 2>&1
            echo $? >"$res/$name.rc" ;;
    esac
    exit 0
fi

# ---- arguments --------------------------------------------------------------
models=()
cppfail=()
syntax=()
while [ $# -gt 0 ]; do
    case $1 in
        --cppfail) shift; cppfail+=("$1") ;;
        --syntax)  shift; syntax+=("$1") ;;
        *) models+=("$1") ;;
    esac
    shift
done

compilers="g++ clang++"
pass=0
fail=0
ok()   { echo "ok   linux $1 : $2"; pass=$((pass + 1)); }
bad()  { echo "FAIL linux $1 : $2"; fail=$((fail + 1)); }
cc_for() { case $1 in g++) echo gcc ;; clang++) echo clang ;; esac; }

for cxx in $compilers; do
    for tool in "$cxx" "$(cc_for "$cxx")"; do
        if ! command -v "$tool" >/dev/null 2>&1; then
            echo "FAIL linux : \`$tool\` not found"
            exit 1
        fi
    done
done

rm -rf "$work"
mkdir -p "$work"

# ---- compile everything, in parallel ----------------------------------------
{
    for cxx in $compilers; do
        mkdir -p "$work/$cxx"
        echo "sec $cxx -"
        for d in "${models[@]}"; do echo "model $cxx $d"; done
        for c in "${cppfail[@]}"; do echo "model $cxx ${c%%:*}"; done
        for d in "${syntax[@]}"; do echo "syntax $cxx $d"; done
    done
} | xargs -P "$(nproc)" -L 1 bash "$0" --job

model_name() {
    local n
    n=$(basename "$1")
    [ "$n" = emit ] && n=$(basename "$(dirname "$1")")
    echo "$n"
}

# A clean compile: exit 0 and not one warning. Both compilers say `warning:`.
clean() { [ "$(cat "$1.rc")" = 0 ] && ! grep -q 'warning:' "$1.log"; }

for cxx in $compilers; do
    res=$work/res/$cxx
    cc=$(cc_for "$cxx")

    if clean "$res/sec"; then
        ok "$cxx" "sec compiles clean"
    else
        bad "$cxx" "sec did not compile clean"
        cat "$res/sec.log"
    fi

    broken=()
    for d in "${models[@]}"; do
        n=$(model_name "$d")
        clean "$res/$n" || broken+=("$n")
    done
    if [ ${#broken[@]} -eq 0 ]; then
        ok "$cxx" "${#models[@]} models compile clean"
    else
        bad "$cxx" "${#broken[@]} of ${#models[@]} models did not compile clean: ${broken[*]}"
        for n in "${broken[@]}"; do echo "--- $n"; cat "$res/$n.log"; done
    fi

    for d in "${syntax[@]}"; do
        n=$(basename "$d")
        if clean "$res/$n"; then
            ok "$cxx" "$n passes a syntax-only compile clean"
        else
            bad "$cxx" "$n did not pass a syntax-only compile clean"
            cat "$res/$n.log"
        fi
    done

    # The must-fail cases. g++ quotes with U+2018/U+2019 and clang++ with
    # apostrophes, and g++ adds "did you mean 'x'?", which can name the very
    # member that has to go unmentioned -- so the suggestion is cut first.
    for c in "${cppfail[@]}"; do
        IFS=: read -r d member legal type <<<"$c"
        n=$(model_name "$d")
        log=$(sed -E 's/did you mean [^?]*\?//g' "$res/$n.log")
        q="('|‘)"; qe="('|’)"   # alternation, not [...]: these are multibyte
        failed=no;  [ "$(cat "$res/$n.rc")" != 0 ] && failed=yes
        named=no;   echo "$log" | grep -Eq "${q}${member}${qe}" && echo "$log" | grep -q "$type" && named=yes
        quiet=yes;  echo "$log" | grep -Eq "${q}${legal}${qe}" && quiet=no
        at_se=no;   echo "$log" | grep -q "$n\.se" && at_se=yes
        if [ $failed = yes ] && [ $named = yes ] && [ $quiet = yes ] && [ $at_se = yes ]; then
            ok "$cxx" "tests/cppfail/$n : '$member' on $type is a compile error at the .se line"
        else
            bad "$cxx" "tests/cppfail/$n : failed=$failed named=$named quiet=$quiet at_se_line=$at_se"
            cat "$res/$n.log"
        fi
    done

    # ---- the runs, one at a time --------------------------------------------
    find_model() {   # NAME: its work copy, if it was handed in and compiled
        local d
        for d in "${models[@]}"; do
            if [ "$(model_name "$d")" = "$1" ]; then
                clean "$res/$1" && echo "$work/$cxx/$1"
                return
            fi
        done
    }

    # Decay: the sanitized test build, then the release run, whose column is
    # x(t) = exp(-2t). UBSan reports and carries on unless told to halt.
    t=$(find_model Decay)
    if [ -z "$t" ]; then
        bad "$cxx" "Decay was not among the compiled models"
    else
        out=$(cd "$t" && UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
              CXX=$cxx sh ./build.sh test 2>&1)
        rc=$?
        sanitized=no
        [ $rc = 0 ] && echo "$out" | grep -q 'test: passed (AddressSanitizer)' &&
            ! echo "$out" | grep -q 'warning:' && sanitized=yes
        (cd "$t" && rm -f decay.csv && ./build/release/bin/Decay >/dev/null 2>&1)
        worst=$( [ -f "$t/decay.csv" ] && awk -F, 'NR > 1 && NF {
                     e = $2 - exp(-2 * $1); if (e < 0) e = -e; if (e > w) w = e }
                 END { printf "%.2E", w + 0 }' "$t/decay.csv" || echo inf)
        close=$(awk -v w="$worst" 'BEGIN { print (w != "inf" && w + 0 < 1e-9) ? "yes" : "no" }')
        if [ $sanitized = yes ] && [ "$close" = yes ]; then
            ok "$cxx" "Decay passes build.sh test under ASan and UBSan, and matches exp(-2t), max error $worst"
        else
            bad "$cxx" "Decay (sanitized=$sanitized, max error $worst)"
            echo "$out"
        fi
    fi

    # The web monitor (SPEC 14.3): Decay --monitor in the background, its page
    # and a WebSocket handshake over curl. The accept key for RFC 6455's own
    # sample key checks the SHA-1 and base64 that se_serve.hpp writes out.
    if [ -n "$t" ] && command -v curl >/dev/null 2>&1; then
        port=$((47120 + ${#cxx}))
        (cd "$t" && exec ./build/release/bin/Decay --monitor "$port" --realtime 10ms \
             --set "sim.duration = 20 (s)" >/dev/null 2>&1) &
        mon=$!
        page=""
        for _ in $(seq 50); do
            page=$(curl -s --max-time 2 "http://127.0.0.1:$port/" 2>/dev/null)
            [ -n "$page" ] && break
            sleep 0.1
        done
        hs=$(curl -s -i --max-time 2 -H "Connection: Upgrade" -H "Upgrade: websocket" \
                  -H "Sec-WebSocket-Version: 13" -H "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==" \
                  "http://127.0.0.1:$port/ws" 2>/dev/null | tr -d '\r\000')
        kill "$mon" 2>/dev/null
        wait "$mon" 2>/dev/null
        if echo "$page" | grep -q 'sim monitor' && echo "$hs" | grep -q '^HTTP/1.1 101' &&
           echo "$hs" | grep -q '^Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=$'; then
            ok "$cxx" "Decay --monitor serves its page and accepts a WebSocket (RFC 6455's sample key)"
        else
            bad "$cxx" "Decay --monitor (page or handshake)"
            echo "$hs"
        fi
    fi

    # The pipe host (SPEC 14.4): five models run by another program. The script
    # prints a line per group of checks.
    if ! command -v python3 >/dev/null 2>&1; then
        echo "skip linux $cxx : tests/emit/pipe_test.py, no python3"
    else
        args=()
        for p in Decay=Decay InDrive=InDrive Text=Text Noisy=Noisy drivetrain=Drivetrain; do
            args+=("${p#*=}=$(find_model "${p%=*}")/build/release/bin/${p#*=}")
        done
        out=$(python3 "$root/tests/emit/pipe_test.py" "linux $cxx : tests/emit/pipe_test.py" "${args[@]}" 2>&1)
        echo "$out"
        good=$(echo "$out" | grep -c '^ok   ')
        pass=$((pass + good))
        [ "$good" = 7 ] || fail=$((fail + 1))
        [ "$(echo "$out" | grep -c '^ok   \|^FAIL ')" = 7 ] || echo "FAIL linux $cxx : tests/emit/pipe_test.py did not report all 7"
    fi

    # The FMU (SPEC 14.5), built from five models and run by FMPy. It is a
    # download: skipped where nobody has made this folder, with
    #     python3 -m venv ~/.cache/sim-engine/fmi
    #     ~/.cache/sim-engine/fmi/bin/pip install fmpy
    fmpy=$HOME/.cache/sim-engine/fmi/bin/python
    if [ ! -x "$fmpy" ]; then
        echo "skip linux $cxx : tests/emit/fmu_test.py, no FMPy in ~/.cache/sim-engine/fmi"
    else
        args=()
        for p in Fmu=Fmu drivetrain=Drivetrain InDrive=InDrive Text=Text ArrSt=ArrSt; do
            args+=("${p#*=}=$(find_model "${p%=*}")")
        done
        out=$(CXX=$cxx "$fmpy" -B "$root/tests/emit/fmu_test.py" "linux $cxx : tests/emit/fmu_test.py" "${args[@]}" 2>&1)
        echo "$out"
        good=$(echo "$out" | grep -c '^ok   ')
        pass=$((pass + good))
        [ "$good" = 10 ] || fail=$((fail + 1))
        [ "$(echo "$out" | grep -c '^ok   \|^FAIL ')" = 10 ] || echo "FAIL linux $cxx : tests/emit/fmu_test.py did not report all 10"
    fi

    # The Python package (python/), against seven models. It needs NumPy: the
    # python3 on PATH, or the one of the FMU's test.
    py=
    for p in python3 "$fmpy"; do
        [ -n "$py" ] || ! "$p" -c 'import numpy' 2>/dev/null || py=$p
    done
    if [ -z "$py" ]; then
        echo "skip linux $cxx : tests/emit/python_test.py, no python3 with NumPy"
    else
        args=()
        for p in Fmu=Fmu drivetrain=Drivetrain InDrive=InDrive Text=Text ArrSt=ArrSt IcLink=IcLink Inc=Inc; do
            args+=("${p#*=}=$(find_model "${p%=*}")")
        done
        out=$(CXX=$cxx "$py" -B "$root/tests/emit/python_test.py" "linux $cxx : tests/emit/python_test.py" "$work/$cxx/sec" "${args[@]}" 2>&1)
        echo "$out"
        good=$(echo "$out" | grep -c '^ok   ')
        pass=$((pass + good))
        [ "$good" = 10 ] || fail=$((fail + 1))
        [ "$(echo "$out" | grep -c '^ok   \|^FAIL ')" = 10 ] || echo "FAIL linux $cxx : tests/emit/python_test.py did not report all 10"
    fi

    # se.net over loopback: tests/emit/udp_host.cpp includes UdpLoop.cpp.
    t=$(find_model UdpLoop)
    if [ -z "$t" ]; then
        bad "$cxx" "UdpLoop was not among the compiled models"
    else
        cp "$root/tests/emit/udp_host.cpp" "$t/"
        out=$(cd "$t" && $cxx -std=c++20 -Wall -Wextra -O2 -o udp_host udp_host.cpp 2>&1)
        rc=$?
        if [ $rc = 0 ] && ! echo "$out" | grep -q 'warning:'; then
            out=$(cd "$t" && ./udp_host 2>&1)
            rc=$?
        else
            rc=1
        fi
        if [ $rc = 0 ]; then
            ok "$cxx" "tests/emit/udp_host.cpp : UdpSender, UdpReceiver, UdpClient and UdpServer over loopback"
        else
            bad "$cxx" "tests/emit/udp_host.cpp"
            echo "$out"
        fi
    fi

    # se.net's TCP nodes over loopback: tests/emit/tcp_host.cpp includes TcpLoop.cpp.
    t=$(find_model TcpLoop)
    if [ -z "$t" ]; then
        bad "$cxx" "TcpLoop was not among the compiled models"
    else
        cp "$root/tests/emit/tcp_host.cpp" "$t/"
        out=$(cd "$t" && $cxx -std=c++20 -Wall -Wextra -O2 -o tcp_host tcp_host.cpp 2>&1)
        rc=$?
        if [ $rc = 0 ] && ! echo "$out" | grep -q 'warning:'; then
            out=$(cd "$t" && ./tcp_host 2>&1)
            rc=$?
        else
            rc=1
        fi
        if [ $rc = 0 ]; then
            ok "$cxx" "tests/emit/tcp_host.cpp : TcpClient and TcpServer over loopback"
        else
            bad "$cxx" "tests/emit/tcp_host.cpp"
            echo "$out"
        fi
    fi

    # examples/user_input through evdev, with the two sim files run.ps1
    # explains: joystick 15 is not there on any machine, which reads as zeros
    # and does not end the run, and a bad key name does end it, at init().
    t=$(find_model userinput)
    if [ -z "$t" ]; then
        bad "$cxx" "userinput was not among the compiled models"
    else
        printf '%s\n' 'sim NoStick {' 'sim.duration = 2 (s);' 'driver.source = JOYSTICK;' 'driver.joystick.device = 15;' \
            'record { file = "nostick.csv"; }' '}' >"$t/nostick.se-sim"
        printf 'sim BadKey { driver.steer_keys.neg = "NOPE"; }\n' >"$t/badkey.se-sim"
        out=$(cd "$t" && rm -f nostick.csv && ./build/release/bin/Drive --settings nostick.se-sim 2>&1)
        rc=$?
        # connected, active, select.x, select.y, speed and heading; the mouse
        # and key columns are the machine's own.
        rows=$( [ -f "$t/nostick.csv" ] && awk -F, 'NR > 1 && NF {
                    n++; if ($2 != 0 || $7 != 1 || $8 != 0 || $9 != 0 || $10 != 0 || $11 != 0) off++ }
                END { print n + 0, off + 0 }' "$t/nostick.csv" || echo none)
        bout=$(cd "$t" && ./build/release/bin/Drive --settings badkey.se-sim 2>&1)
        brc=$?
        if [ $rc = 0 ] && [ "$rows" = "41 0" ] && [ $brc = 1 ] &&
           echo "$bout" | grep -q "there is no key named 'NOPE'"; then
            ok "$cxx" "userinput : a missing joystick reads as zeros and the run completes; a bad key name ends it"
        else
            bad "$cxx" "userinput (exit $rc, rows and rows off '$rows', want '41 0'; bad key exit $brc)"
            echo "$out"
            echo "$bout"
        fi
    fi

    # The C interface: `build.sh dynamic` exports se_sim.h's functions and
    # nothing else; c_host.c, compiled as C, finds each one with dlsym, and its
    # run's table is the exe's table of the same run, byte for byte.
    t=$(find_model drivetrain)
    if [ -z "$t" ]; then
        bad "$cxx" "drivetrain was not among the compiled models"
    else
        so=build/release/lib/libDrivetrain.so
        made=$(cd "$t" && CXX=$cxx sh ./build.sh dynamic 2>&1)
        rc=$?
        exports=0; others=0; declared=0
        if [ $rc = 0 ] && [ -f "$t/$so" ] && ! echo "$made" | grep -q 'warning:'; then
            declared=$(grep -c '^SE_API ' "$t/se_sim.h")
            syms=$(nm -D --defined-only "$t/$so" | awk '$2 ~ /^[TWVDBR]$/ { print $3 }')
            exports=$(echo "$syms" | grep -c '^se_')
            others=$(echo "$syms" | grep -vc '^se_')
        fi
        cp "$root/tests/emit/c_host.c" "$t/"
        cout=$(cd "$t" && $cc -std=c11 -Wall -Wextra -O2 -o c_host c_host.c -ldl 2>&1)
        built=no; [ $? = 0 ] && ! echo "$cout" | grep -q 'warning:' && built=yes
        said=''; ran=no; same=no
        if [ $built = yes ] && [ "$exports" -gt 0 ]; then
            said=$(cd "$t" && rm -f c_host.csv && ./c_host "$so" 2>&1) && ran=yes
            printf 'sim CRef { record { file = "c_ref.csv"; } }\n' >"$t/c_ref.se-sim"
            (cd "$t" && rm -f c_ref.csv && ./build/release/bin/Drivetrain --settings c_ref.se-sim >/dev/null 2>&1)
            [ $ran = yes ] && cmp -s "$t/c_ref.csv" "$t/c_host.csv" && same=yes
        fi
        if [ "$exports" = "$declared" ] && [ "$declared" -gt 60 ] && [ "$others" = 0 ] &&
           [ $built = yes ] && [ $ran = yes ] && [ $same = yes ]; then
            ok "$cxx" "tests/emit/c_host.c : the .so exports $exports se_ functions, found by name from C; the run's table is the exe's"
        else
            bad "$cxx" "tests/emit/c_host.c (exports=$exports/$declared others=$others built=$built ran=$ran same=$same)"
            [ $rc != 0 ] && echo "$made"
            [ $built = no ] && echo "$cout"
            [ -n "$said" ] && echo "$said"
        fi
    fi
done

[ $fail = 0 ]
