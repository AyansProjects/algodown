#!/bin/sh
# The differential fuzzer: random programs (gen.c), each written as an English spec and as a fenced spec, run on
# every installed target and compared byte for byte with CPython running the same program (oracle.py).
#
#   sh algodown/tests/fuzz/differential.sh [-n COUNT] [-s FIRST_SEED] [-t "TARGET ..."] [-f "english code"] [-j JOBS]
#
# COUNT programs (20) from FIRST_SEED (1) up. TARGETS defaults to every CPU target whose toolchain answers a
# hello-world run; GLSL and HLSL are left out, since a shader can't print. JOBS targets run at once (4).
# ALGODOWN_TEST_INSTALL=DIRECTORY uses an existing build (DIRECTORY/algodown and DIRECTORY/packs) instead of
# building one. Each mismatch is shrunk to the fewest statements that still show it and saved under
# algodown/build/fuzz/differential/SEED-TARGET-FORM/, with the spec, the oracle, and both outputs. The run fails if
# any program differs. Fix the compiler, then turn the minimal spec into a fixture whose .txt comes from CPython.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
count=20
first=1
targets=
forms="english code"
jobs=4
while [ "$#" -gt 0 ]; do
    case $1 in
        -n) count=$2; shift 2 ;;
        -s) first=$2; shift 2 ;;
        -t) targets=$2; shift 2 ;;
        -f) forms=$2; shift 2 ;;
        -j) jobs=$2; shift 2 ;;
        *) sed -n '2,13p' "$0" | sed 's/^# \{0,1\}//' >&2; exit 2 ;;
    esac
done

python=$(command -v python3 || command -v python || :)
if [ -z "$python" ]; then
    printf 'The differential fuzzer needs python3: CPython is its reference.\n' >&2
    exit 1
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-differential.XXXXXX")
trap 'rm -rf "$work"' EXIT
findings=$root/algodown/build/fuzz/differential

if [ -n "${ALGODOWN_TEST_INSTALL:-}" ]; then
    install=$(CDPATH= cd -- "$ALGODOWN_TEST_INSTALL" && pwd)
    compiler=$install/algodown
    packs=$install/packs
else
    compiler=$work/algodown
    packs=$work/packs
    sh "$root/algodown/build.sh" compiler "$work" > /dev/null
    sh "$root/algodown/build.sh" generators "$packs" $(sh "$root/algodown/build.sh" targets) > /dev/null
fi
${CC:-cc} -std=c11 -O1 "$here/gen.c" -o "$work/gen"

algodown() {
    ALGODOWN_PACK_DIR="$packs" "$compiler" "$@"
}

# The targets whose toolchains run.
if [ -z "$targets" ]; then
    mkdir -p "$work/hello"
    printf -- '---\nproject: hello\n---\n\n## Main\n\n1. Print "hello".\n' > "$work/hello/hello.md"
    for target in $(sh "$root/algodown/build.sh" targets); do
        case $target in glsl|hlsl) continue ;; esac
        if [ "$(cd "$work/hello" && algodown run hello.md --target "$target" -o "$work/hello/$target" 2> /dev/null)" = hello ]
        then
            targets="$targets $target"
        else
            printf 'Skipping %s: its toolchain did not run hello world.\n' "$target"
        fi
    done
fi
printf 'Targets:%s\n' "$targets"

# oracle DIRECTORY: CPython's output, error line and exit status for the program in DIRECTORY.
oracle() {
    status=0
    "$python" "$1/oracle.py" > "$1/expected.txt" 2> "$1/expected.err" || status=$?
    printf '%s\n' "$status" > "$1/expected.status"
}

# differs DIRECTORY TARGET FORM: true when the target's run of FORM.md doesn't match the oracle in DIRECTORY.
differs() {
    out=$1/run-$2-$3
    rm -rf "$out"
    mkdir -p "$out"
    status=0
    (cd "$out" && algodown run "$1/$3.md" --target "$2" -o "$out/build") \
        > "$out/actual.txt" 2> "$out/actual.err" || status=$?
    printf '%s\n' "$status" > "$out/actual.status"
    expected_status=$(cat "$1/expected.status")
    if ! cmp -s "$1/expected.txt" "$out/actual.txt"; then return 0; fi
    if [ "$expected_status" = 0 ]; then
        [ "$status" != 0 ]
        return
    fi
    # Both stop with an error: the same message.
    [ "$status" = 0 ] && return 0
    ! grep -qxF "$(cat "$1/expected.err")" "$out/actual.err"
}

# still_fails DIRECTORY SEED TARGET FORM DROPS: the shrinker's test.
still_fails() {
    "$work/gen" "$2" "$1" --drop "$5" > /dev/null
    algodown check "$1/$4.md" > /dev/null 2>&1 || return 1
    oracle "$1"
    case $(cat "$1/expected.status") in 0|1) ;; *) return 1 ;; esac
    differs "$1" "$3" "$4"
}

# shrink SEED TARGET FORM STATEMENTS: drops halves, then quarters, ... of the statements while the mismatch
# stays, and saves what is left.
shrink() {
    sdir=$work/shrink-$1-$2-$3
    mkdir -p "$sdir"
    drops=
    size=$(( $4 / 2 ))
    while [ "$size" -ge 1 ]; do
        start=0
        while [ "$start" -lt "$4" ]; do
            try=$drops
            i=$start
            while [ "$i" -lt $((start + size)) ] && [ "$i" -lt "$4" ]; do
                try="$try${try:+,}$i"
                i=$((i + 1))
            done
            if still_fails "$sdir" "$1" "$2" "$3" "$try"; then drops=$try; fi
            start=$((start + size))
        done
        size=$((size / 2))
    done
    still_fails "$sdir" "$1" "$2" "$3" "$drops" || :
    saved=$findings/$1-$2-$3
    rm -rf "$saved"
    mkdir -p "$saved"
    cp "$sdir/$3.md" "$saved/spec.md"
    cp "$sdir/oracle.py" "$sdir/expected.txt" "$sdir/expected.err" "$sdir/expected.status" "$saved/"
    cp "$sdir/run-$2-$3/actual.txt" "$sdir/run-$2-$3/actual.err" "$sdir/run-$2-$3/actual.status" "$saved/"
    printf '%s\n' "$drops" > "$saved/drops"
    printf '  shrunk to %s\n' "$saved/spec.md"
}

failures=0
seed=$first
last=$((first + count - 1))
while [ "$seed" -le "$last" ]; do
    dir=$work/seed-$seed
    mkdir -p "$dir"
    statements=$("$work/gen" "$seed" "$dir")
    checked=
    for form in $forms; do
        if ! algodown check "$dir/$form.md" > "$dir/check-$form.log" 2>&1; then
            printf 'seed %s: the checker rejected the generated %s spec:\n' "$seed" "$form"
            cat "$dir/check-$form.log"
            saved=$findings/$seed-check-$form
            mkdir -p "$saved"
            cp "$dir/$form.md" "$saved/spec.md"
            cp "$dir/oracle.py" "$dir/check-$form.log" "$saved/"
            failures=$((failures + 1))
        else
            checked="$checked $form"
        fi
    done
    oracle "$dir"
    case $(cat "$dir/expected.status") in
        0|1) ;;
        *) printf 'seed %s: the oracle failed (a generator bug):\n' "$seed"; cat "$dir/expected.err"
           failures=$((failures + 1)); seed=$((seed + 1)); continue ;;
    esac
    # Run the targets JOBS at a time; each writes a line to its own file if it differs.
    rm -f "$dir"/differs-*
    running=0
    for target in $targets; do
        for form in $checked; do
            (if differs "$dir" "$target" "$form"; then : > "$dir/differs-$target-$form"; fi) &
            running=$((running + 1))
            if [ "$running" -ge "$jobs" ]; then
                wait
                running=0
            fi
        done
    done
    wait
    found=no
    for mark in "$dir"/differs-*; do
        [ -e "$mark" ] || continue
        found=yes
        name=${mark##*/differs-}
        target=${name%-*}
        form=${name##*-}
        printf 'seed %s: %s (%s spec) differs from CPython\n' "$seed" "$target" "$form"
        diff "$dir/expected.txt" "$dir/run-$target-$form/actual.txt" | head -n 6 | sed 's/^/  /' || :
        head -n 3 "$dir/run-$target-$form/actual.err" | sed 's/^/  stderr: /'
        failures=$((failures + 1))
        shrink "$seed" "$target" "$form" "$statements"
    done
    if [ "$found" = no ] && [ -n "$checked" ]; then
        printf 'seed %s: %s statements, every target matches for%s\n' "$seed" "$statements" "$checked"
    fi
    seed=$((seed + 1))
done

if [ "$failures" -gt 0 ]; then
    printf '%s mismatches; see %s\n' "$failures" "$findings" >&2
    exit 1
fi
printf 'Differential fuzzing: %s programs matched CPython on every target.\n' "$count"
