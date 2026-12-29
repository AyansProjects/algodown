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
# A 0.2 library keeps production data and exports the function even when the
# test-only CSV is absent. Leave the file absent to catch accidental reads.
sed 's/positive_mean/PositiveMean/g' "$root/docs/examples/v02/statistics.md" > "$work/observations.md"
cp "$root/docs/examples/v02/readings.csv" "$work/"
cat >> "$work/observations.md" <<'SPEC'

## Tests: PositiveMean

From `test-only.csv`.
SPEC
for t in python typescript go rust; do
    build "$work/observations.md" --library --target "$t" -o "$work/data-$t"
done
grep '^def PositiveMean(' "$work/data-python/observations.py"
grep '^export function PositiveMean(' "$work/data-typescript/observations.ts"
grep '^pub fn PositiveMean(' "$work/data-rust/lib.rs"
grep '^func PositiveMean(' "$work/data-go/library.go"
if grep -E 'test-only\.csv|@algodown.*case|Exclude nonpositive readings' "$work"/data-*/*; then
    echo 'Library output contains a test or its data' >&2
    exit 1
fi
if grep -E '^(func main\(|fn main\(|def main\(|mdc.run\(main\))' "$work"/*/*; then
    echo 'Library output has an executable entry point' >&2
    exit 1
fi
# Callers use the names in the document, also when Python or JavaScript has a name of its own like it.
cat > "$work/names.md" <<'SPEC'
---
project: names
---

## Functions

### names

```algodown
def scale(sum: float, list: list[float]) -> list[float]:
    return [x * sum for x in list]

def total(sum: list[float], list: float) -> float:
    out = [list]
    for x in sum:
        out.append(x)
    return float(len(out)) + list

def Map(q: float) -> float:
    return q + 1.0
```
SPEC
for t in python typescript; do build "$work/names.md" --library --target "$t" -o "$work/names-$t"; done
grep -F 'def scale(sum: float, list: list[float])' "$work/names-python/names.py"
grep -F 'def total(sum: list[float], list: float)' "$work/names-python/names.py"
grep -Fx 'export { Map_ as Map };' "$work/names-typescript/names.ts"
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
