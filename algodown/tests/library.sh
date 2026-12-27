#!/bin/sh
# Exercise installed packs without any target toolchain or interpreter on PATH.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-library.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir "$work/no-tools"
ALGODOWN_COMPILER=${ALGODOWN_COMPILER:-$root/algodown/build/algodown}
spec="$root/docs/examples/flagship/sensor_core.md"
build() {
    PATH="$work/no-tools" "$ALGODOWN_COMPILER" build "$@"
}
for t in python typescript go rust; do
    build "$spec" --library --target "$t" -o "$work/$t"
done
grep '^def Score(' "$work/python/sensor_core.py"
grep '^export function Score(' "$work/typescript/sensor_core.ts"
grep '^pub fn Score(' "$work/rust/lib.rs"
grep '^func Score(' "$work/go/library.go"
grep '^package algodown_sensor_core$' "$work/go/mdc.go"
if grep -E '^(func main\(|fn main\(|def main\(|mdc.run\(main\))' "$work"/*/*; then
    echo 'Library output has an executable entry point' >&2
    exit 1
fi
reject() {
    expected=$1
    shift
    rc=0
    build "$@" -o "$work/rejected" > "$work/log" 2>&1 || rc=$?
    test "$rc" = "$expected"
    test ! -e "$work/rejected"
    head -n 1 "$work/log"
}
reject 1 "$spec" --library --target c
reject 1 "$spec" --library --target javascript
reject 1 "$root/docs/examples/15_count_even.md" --library --target python
reject 1 "$root/algodown/tests/parallel.md" --library --target go
reject 2 "$spec" --library --library --target rust
reject 2 "$spec" --library --deploy makefile --target go
printf 'Library output and rejection checks passed.\n'
