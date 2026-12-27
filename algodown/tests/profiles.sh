#!/bin/sh
# Local numerical qualification. Run with ALGODOWN_OPENMP=1 and OpenMP-capable
# cc and c++ on PATH to exercise actual worker teams. No Python required.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
compiler=${ALGODOWN_COMPILER:-"$root/algodown/build/algodown"}
vectors=$root/algodown/tests/profiles
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-profiles.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
spec="$work/café measurements.md"
out="$work/two profiles"
cp docs/examples/16_numerical_profiles.md "$spec"

reject() {
    expected=$1
    reason=$2
    shift 2
    status=0
    "$compiler" "$@" > "$work/log" 2>&1 || status=$?
    if [ "$status" != "$expected" ] || ! grep -Fq -- "$reason" "$work/log"; then
        echo "Expected $expected and '$reason' for $*" >&2
        cat "$work/log" >&2
        exit 1
    fi
}

# These checks run without loading the target packs.
reject 2 'unknown profile' check "$spec" --profile quick
reject 2 'Usage:' run "$spec" --profile exact --profile fast
reject 1 'parallel_sum() is not available' check "$spec" --target rust
reject 1 'scalar generator' check algodown/tests/parallel.md --profile fast
sed 's/profile: exact/profile: turbo/' "$spec" > "$work/bad.md"
reject 1 '"line":4,' check --json "$work/bad.md"
reject 1 'unknown numerical profile' build "$work/bad.md" -o "$out"
sed '/profile: exact/p' "$spec" > "$work/duplicate.md"
reject 1 ':5:1: error: duplicate' check "$work/duplicate.md"
test ! -e "$out"
sed 's/profile: exact/profile: fast/' "$spec" > "$work/fast.md"
reject 1 '"line":4,' check --json "$work/fast.md" --target python
reject 1 'fast profile is not available' build "$work/fast.md" --target python -o "$out"
test ! -e "$out"
"$compiler" check --profile fast "$spec" --target c++
"$compiler" fmt --check "$work/fast.md"

# A stale backend must be rejected before attempting to interpret the new IR.
mkdir "$work/old"
cat > "$work/old/backend.c" <<'C'
#include "generator.h"
ALGODOWN_GENERATOR_EXPORT const MdBackend *ALGODOWN_BACKEND_SYMBOL(void) {
    static const MdBackend obsolete = {.abi = 4, .target = "c"};
    return &obsolete;
}
C
"${CC:-cc}" -std=c11 -fPIC -shared -I"$root/algodown/core" "$work/old/backend.c" -o "$work/old/algodown-c.so"
(export ALGODOWN_PACK_DIR="$work/old"; reject 1 'incompatible backend' build "$spec" --profile fast -o "$out")
test ! -e "$out"

cat > "$work/override.md" <<'SPEC'
---
project: override
profile: fast
language: python
---

## Main

1. Print 7.
SPEC
reject 1 ':3:1: error:' check "$work/override.md"
"$compiler" check --profile exact "$work/override.md"
"$compiler" check "$work/override.md" --target c
for bad in 'parallel sum(3, 2)' 'parallel sum([1.0], 0)' 'parallel sum([1.0], 1.5)' 'parallel sum([1.0])'; do
    sed "s/Print 7/Print $bad/" "$work/override.md" > "$work/invalid.md"
    reject 1 'parallel_sum()' check "$work/invalid.md" --target c
done

# Explicit output roots for tests keep the two variants apart.
"$compiler" test "$spec" --target c cpp -o "$out"
"$compiler" test "$spec" --target c cpp --profile fast -o "$out"
"$compiler" build "$work/fast.md"
"$compiler" build "$work/fast.md" --profile exact
for ext in c cpp; do
    grep -Fq '// Numerical profile: fast' "$out/fast/$ext/add_measurements.$ext"
    grep -Fq '// Numerical profile: exact' "$out/$ext/add_measurements.$ext"
done
grep -Fq '// Numerical profile: fast' "$work/build/fast/c/add_measurements.c"
grep -Fq '// Numerical profile: exact' "$work/build/c/add_measurements.c"

# Ordinary Output checks must never use the numerical tolerance.
sed 's/In order: 17.5/In order: 17.500000000000004/' "$spec" > "$work/mismatch.md"
reject 1 'output differs' test "$work/mismatch.md" --profile fast
sed 's/Print 7/Print the program arguments/' "$work/override.md" > "$work/args.md"
"$compiler" run "$work/args.md" --target c --profile exact -- --profile fast > "$work/actual"
grep -Fxq "['--profile', 'fast']" "$work/actual"
sed 's/Print 7/Print log(-1.0)/' "$work/override.md" > "$work/domain.md"
sed 's/Print 7/Let *workers* be 0.\
2. Print parallel sum([1.0], *workers*)/' "$work/override.md" > "$work/workers.md"

parallel=
if [ "${ALGODOWN_OPENMP:-0}" = 1 ]; then
    parallel=-fopenmp
    export OMP_DYNAMIC=FALSE
fi
sanitize=
if [ -n "${ALGODOWN_SANITIZE:-}" ]; then
    sanitize="-fsanitize=$ALGODOWN_SANITIZE -fno-sanitize-recover=all -fno-omit-frame-pointer"
    export ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0}
fi
for target in c cpp; do
    reject 1 'math domain error' run "$work/domain.md" --target "$target"
    reject 1 'positive whole number' run "$work/workers.md" --target "$target"
    for profile in exact fast; do
        dir="$work/$target $profile"
        "$compiler" run "$vectors/vectors.md" --target "$target" --profile "$profile" -o "$dir" > "$dir.txt"
        if [ "$profile" = fast ]; then
            flags='-DFAST=1 -O3'
            grep -q 'fast_fma(' "$dir/numerical_vectors.$target"
            grep -Eq 'return (std::)?sin\(x\);' "$dir/numerical_vectors.$target"
        else
            flags='-DFAST=0 -O1'
            if grep -q 'fast_fma(' "$dir/numerical_vectors.$target"; then exit 1; fi
        fi
        # The probe calls the generated routines directly. Its source is valid C11 and C++20.
        if [ "$target" = c ]; then
            "${CC:-cc}" -std=c11 -ffp-contract=off -fwrapv -w $flags $parallel $sanitize -I"$dir" \
                "$vectors/numerics.c" "$dir/mdc.c" -lm -o "$work/probe"
        else
            "${CXX:-c++}" -std=c++20 -ffp-contract=off -w $flags $parallel $sanitize -I"$dir" \
                -x c++ "$vectors/numerics.c" -o "$work/probe"
        fi
        "$work/probe" < "$vectors/vectors.tsv"
        printf '%s %s numerical checks passed.\n' "$target" "$profile"
    done
    # Out-of-domain values, explicit loops, list contents and the fixed tree stay byte-identical.
    tail -n 12 "$work/$target exact.txt" > "$work/expected"
    tail -n 12 "$work/$target fast.txt" > "$work/actual"
    cmp "$work/expected" "$work/actual"
done
printf 'Profile selection, diagnostics, output and worker checks passed.\n'
