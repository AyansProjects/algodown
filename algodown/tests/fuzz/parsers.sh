#!/bin/sh
# Parser fuzzing: libFuzzer harnesses for the Markdown reader, spec loading, the fenced-code parser, English steps,
# LaTeX maths and the two checkers, built with AddressSanitizer and UBSan.
#
#   sh algodown/tests/fuzz/parsers.sh [SECONDS] [HARNESS ...]   fuzz each harness for SECONDS (default 60)
#   sh algodown/tests/fuzz/parsers.sh --replay                  run the saved inputs once, without libFuzzer
#   sh algodown/tests/fuzz/parsers.sh --save [HARNESS ...]      keep what fuzzing found, as described below
#
# Harnesses: markdown spec pyparse mathtex english check. Fuzzing needs a clang with libFuzzer (Apple's clang has
# none: set FUZZ_CC, or install LLVM; /opt/homebrew/opt/llvm/bin/clang is tried first). The corpus grows in
# algodown/build/fuzz/HARNESS. --save copies the inputs that reach code the repository's specs don't to
# algodown/tests/fuzz/corpus/HARNESS, which git ignores, and every later run here starts from them. A crash, hang or sanitizer report is copied to algodown/tests/parser/regressions/HARNESS
# and the run fails; fix the cause, and the input stays as a regression test that --replay (and conformance.sh)
# runs with any C11 compiler.
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)
here=$root/algodown/tests/fuzz/parsers
regressions=$root/algodown/tests/parser/regressions
saved=$root/algodown/tests/fuzz/corpus
all='markdown spec pyparse mathtex english check'

replay=no
save=no
seconds=60
if [ "${1:-}" = --replay ]; then
    replay=yes
    shift
elif [ "${1:-}" = --save ]; then
    save=yes
    shift
elif [ -n "${1:-}" ] && [ "$1" -eq "$1" ] 2> /dev/null; then
    seconds=$1
    shift
fi
harnesses=${*:-$all}
for harness in $harnesses; do
    case " $all " in *" $harness "*) ;; *) printf 'Unknown harness: %s (choose from %s)\n' "$harness" "$all" >&2; exit 2 ;; esac
done

work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-fuzz.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
sh "$root/algodown/build.sh" headers "$work"

# The compiler's sources, without its main (algodown.c) and the build-time embedder.
set --
for file in "$root"/algodown/core/*.c; do
    case "$(basename "$file")" in algodown.c | embed.c) ;; *) set -- "$@" "$file" ;; esac
done

# seeds HARNESS DIRECTORY: the repository's specs, or the parts of them the harness reads.
seeds() {
    mkdir -p "$2"
    find "$root/docs/examples" "$root/algodown/conformance" "$root/algodown/tests" "$root/algodown/stdlib" \
        \( -path "$regressions" -o -path "$saved" \) -prune -o -name '*.md' -type f -print | LC_ALL=C sort > "$work/specs"
    n=0
    while IFS= read -r spec; do
        n=$((n + 1))
        case $1 in
            pyparse)
                # Each fenced algodown or python block on its own.
                LC_ALL=C awk -v out="$2/block-$n" '
                    /^[ \t]*```(algodown|python)[ \t]*$/ { inside = 1; k += 1; next }
                    /^[ \t]*```/ { inside = 0; next }
                    inside { print > (out "-" k) }' "$spec"
                ;;
            mathtex)
                LC_ALL=C grep -o '\$[^$]*\$' "$spec" | sed 's/^\$//; s/\$$//' |
                    LC_ALL=C awk -v out="$2/math-$n" 'NF { print > (out "-" NR) }' || :
                ;;
            english)
                cp "$spec" "$2/spec-$n.md"
                # The numbered steps alone, which the harness puts under ## Main.
                LC_ALL=C grep -E '^[ ]*[0-9]+\. ' "$spec" > "$2/steps-$n" || rm -f "$2/steps-$n"
                ;;
            *) cp "$spec" "$2/spec-$n.md" ;;
        esac
    done < "$work/specs"
    for kept in "$regressions/$1" "$saved/$1"; do
        if [ -d "$kept" ]; then cp "$kept"/* "$2"/ 2> /dev/null || :; fi
    done
}

status=0
if [ "$replay" = yes ]; then
    # Every saved input and every seed, once, with the C compiler and (when set) ALGODOWN_SANITIZE.
    cc=${CC:-cc}
    flags=
    if [ -n "${ALGODOWN_SANITIZE:-}" ]; then flags="-fsanitize=$ALGODOWN_SANITIZE -fno-sanitize-recover=all -g"; fi
    for harness in $harnesses; do
        "$cc" -std=c11 -O1 $flags -I "$work" "$here/fuzz_$harness.c" "$here/replay.c" "$@" -ldl -lm \
            -o "$work/replay-$harness"
        seeds "$harness" "$work/inputs-$harness"
        count=$(find "$work/inputs-$harness" -type f | wc -l | tr -d ' ')
        if ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0} find "$work/inputs-$harness" -type f -exec "$work/replay-$harness" {} + > "$work/log" 2>&1; then
            printf 'Parser replay %s: %s inputs passed.\n' "$harness" "$count"
        else
            cat "$work/log" >&2
            printf 'Parser replay %s failed.\n' "$harness" >&2
            status=1
        fi
    done
    exit "$status"
fi

fuzz_cc=${FUZZ_CC:-}
if [ -z "$fuzz_cc" ]; then
    for candidate in /opt/homebrew/opt/llvm/bin/clang /usr/local/opt/llvm/bin/clang clang; do
        if command -v "$candidate" > /dev/null 2>&1; then
            printf 'int LLVMFuzzerTestOneInput(const char *d, unsigned long n) { (void)d; return (int)n * 0; }\n' \
                > "$work/probe.c"
            if "$candidate" -fsanitize=fuzzer "$work/probe.c" -o "$work/probe" > /dev/null 2>&1; then
                fuzz_cc=$candidate
                break
            fi
        fi
    done
fi
if [ -z "$fuzz_cc" ]; then
    printf 'No clang with libFuzzer found: set FUZZ_CC (Apple clang has none; install LLVM).\n' >&2
    exit 1
fi

# Clang 14's AddressSanitizer crashes any program at random, even an empty one, where Linux spreads addresses widely
# (vm.mmap_rnd_bits 32). Run the harnesses at fixed addresses there, so a crash is always one of ours.
fixed=
if command -v setarch > /dev/null 2>&1 && setarch "$(uname -m)" -R true > /dev/null 2>&1; then
    fixed="setarch $(uname -m) -R"
fi

for harness in $harnesses; do
    "$fuzz_cc" -std=c11 -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all \
        -I "$work" "$here/fuzz_$harness.c" "$@" -ldl -lm -o "$work/fuzz-$harness"
    corpus=$root/algodown/build/fuzz/$harness
    mkdir -p "$corpus" "$work/artifacts-$harness"
    seeds "$harness" "$work/seeds-$harness"
    if [ "$save" = yes ]; then
        cp -R "$work/seeds-$harness" "$work/before-$harness"
        ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0} $fixed "$work/fuzz-$harness" -merge=1 -use_counters=0 -timeout=5 -rss_limit_mb=4096 \
            -max_len=8192 "$work/seeds-$harness" "$corpus" > "$work/log-$harness" 2>&1 || { tail -n 20 "$work/log-$harness" >&2; exit 1; }
        mkdir -p "$saved/$harness"
        count=0
        for input in "$work/seeds-$harness"/*; do
            if [ ! -e "$work/before-$harness/$(basename "$input")" ]; then
                cp "$input" "$saved/$harness/"
                count=$((count + 1))
            fi
        done
        printf 'Saved %s inputs for %s.\n' "$count" "$harness"
        continue
    fi
    printf 'Fuzzing %s for %s seconds...\n' "$harness" "$seconds"
    # The compiler is a one-shot program and doesn't free everything it allocates, so one process would grow
    # without bound over millions of inputs. Run in chunks of at most a minute; the corpus carries over.
    left=$seconds
    failed=no
    while [ "$left" -gt 0 ] && [ "$failed" = no ]; do
        chunk=$left
        if [ "$chunk" -gt 60 ]; then chunk=60; fi
        left=$((left - chunk))
        if ! ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0} $fixed "$work/fuzz-$harness" -max_total_time="$chunk" \
            -timeout=5 -rss_limit_mb=4096 -max_len=8192 -print_final_stats=1 \
            -artifact_prefix="$work/artifacts-$harness/" "$corpus" "$work/seeds-$harness" \
            > "$work/log-$harness" 2>&1; then
            failed=yes
        fi
    done
    if [ "$failed" = no ]; then
        grep -E '^stat::number_of_executed_units|^#[0-9]+.*DONE' "$work/log-$harness" | tail -n 1 || :
    else
        tail -n 60 "$work/log-$harness" >&2
        mkdir -p "$regressions/$harness"
        for artifact in "$work/artifacts-$harness"/*; do
            if [ -e "$artifact" ]; then
                cp "$artifact" "$regressions/$harness/"
                printf 'Saved %s\n' "$regressions/$harness/$(basename "$artifact")" >&2
            fi
        done
        status=1
    fi
done
exit "$status"
