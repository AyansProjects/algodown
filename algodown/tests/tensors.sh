#!/bin/sh
# Compare each byte with the separately worked answers in the example and fixtures.
# With no arguments this needs only the compiler, the C pack and a C toolchain.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
compiler=${ALGODOWN_COMPILER:-algodown/build/algodown}
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown tensors Å.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir "$work/empty"
demo=docs/examples/17_deliveries.md
bad="$work/invalid.md"
if [ "${1:-}" = --all ]; then
    set -- $(sh algodown/build.sh targets | grep -vE '^(glsl|hlsl)$')
    if [ -n "${ALGODOWN_TEST_MOJO:-}" ]; then
        PATH="$(dirname "$ALGODOWN_TEST_MOJO"):$PATH"
        export PATH
    fi
fi
if [ "$#" = 0 ]; then set -- c; fi

check() {
    PATH="$work/empty" ALGODOWN_PACK_DIR="$work/empty" "$compiler" check "$@"
}
check "$demo"
check algodown/core/runtime/tensors.md

# A failure has to be a source diagnostic, including the correct line.
errors=0
reject() {
    line=$1
    message=$2
    shift 2
    status=0
    check "$bad" --json "$@" > "$work/log" 2>&1 || status=$?
    if [ "$status" != 1 ] || ! grep -Fq "\"line\":$line," "$work/log" || ! grep -Fq "$message" "$work/log"; then
        echo "Expected '$message' at line $line" >&2
        cat "$work/log" >&2
        exit 1
    fi
    errors=$((errors + 1))
}

# Vary the English inputs, keeping the business question the same.
sed 's/, \[2.0, 1.0\]\]\./]./' "$demo" > "$bad"
reject "$(grep -n 'be prepare orders' "$bad" | cut -d: -f1)" 'dimension `kinds` is 3 in `boxes` and 2 in `contents`'
sed 's/over \*shops\*/over *unknown*/' "$demo" > "$bad"
reject "$(grep -n 'over \*unknown' "$bad" | cut -d: -f1)" 'unknown axis'
cp "$demo" "$bad"
line=$(grep -n '^### prepare orders' "$bad" | cut -d: -f1)
for target in glsl hlsl; do reject "$line" 'unavailable on shader targets' --target "$target"; done
reject "$line" 'need the exact profile' --target c --profile fast

program() {
    printf '%s\n' '---' 'project: invalid' '---' '' '## Main' '' '```algodown' "$@" '```' > "$bad"
}
invalid() {
    program "print($1)"
    reject 8 "$2"
}
invalid 'matrix([[1.0], [1.0, 2.0]])' 'ragged matrix'
invalid 'matrix_product(matrix([[1, 2]]), matrix([[3]]))' 'shared dimensions'
invalid 'matrix_product(vector([1.0]), vector([1.0]))' 'needs two matrices'
invalid 'matrix_product(zero_matrix(50000, 0), zero_matrix(0, 50000))' 'tensor size overflow'
invalid 'zero_matrix(2147483648, 0)' 'between 0 and 2147483647'
invalid 'zero_matrix(-1, 0)' 'between 0 and 2147483647'
invalid 'tensor_sum([1.0])' 'construct a vector or matrix explicitly'
invalid 'tensor_sum(vector([1.0]), 1)' 'from -1 to 0'
invalid 'tensor_sum(matrix([]), -3)' 'from -2 to 1'
invalid 'map_each(vector([1.0]), lambda x: float(len(arguments())))' 'pure scalar expression'
invalid 'vector([]) == vector([])' 'direct tensor comparison'
program 'v: Vector[3] = vector([1.0, 2.0])'
reject 8 'expected Vector[3], got Vector[2]'
sed 's/Gives a vector of \*items\*/Gives a vector of *missing*/' "$demo" > "$bad"
reject "$(grep -n '^### combine orders' "$bad" | cut -d: -f1)" 'does not appear in any input'
cat > "$bad" <<'SPEC'
---
project: identity
---

## Functions

```algodown
def unchanged(x: Vector[n]) -> Vector[n]:
    return x
```
SPEC
reject 8 'unavailable on shader targets' --target hlsl
echo "Tensor diagnostics passed ($errors source errors)."

# Use named values to hide the dimensions until execution. Check the
# specific guard, so a failed tool invocation cannot pass this test.
guards=0
runtime_error() {
    check "$bad" > /dev/null
    status=0
    "$compiler" run "$bad" --target c -o "$work/guards" > "$work/log" 2>&1 || status=$?
    if [ "$status" = 0 ] || ! grep -Fq "$1" "$work/log"; then
        echo "Expected runtime guard '$1'" >&2
        cat "$work/log" >&2
        exit 1
    fi
    guards=$((guards + 1))
}
program 'rows = [[1.0], [1.0, 2.0]]' 'print(matrix(rows))'
runtime_error 'ragged matrix'
program 'n = 50000' 'print(zero_matrix(n, n))'
runtime_error 'tensor size overflow'
program 'n = -1' 'print(zero_matrix(0, n))'
runtime_error 'negative tensor size'
program 'n = 3' 'print(matrix_product(zero_matrix(2, n), zero_matrix(2, 1)))'
runtime_error 'matrix product dimensions disagree'
sed 's/Let \*books\* be \[5.0, 3.0\]/Let *books* be [5.0]/' algodown/tests/tensors/sizes.md > "$bad"
runtime_error 'expected Vector[2]'
sed 's/Let \*contents\* be the matrix .*/Let *contents* be zero matrix(the length of [1, 2], 2)./' "$demo" > "$bad"
runtime_error 'dimension kinds must agree in boxes and contents'
echo "Tensor runtime guards passed ($guards cases on C)."

for spec in "$demo" algodown/conformance/tensor_edges.md algodown/tests/tensors/*.md; do
    "$compiler" fmt --check "$spec"
    "$compiler" test "$spec" --target "$@" -o "$work/${spec##*/}"
done
