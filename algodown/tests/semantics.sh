#!/bin/sh
# Normative behavior, compile-time rejections and runtime failures.
# Default to the quick-start C pack. --tier1 requires all eight toolchains.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
compiler=${ALGODOWN_COMPILER:-"$root/algodown/build/algodown"}
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-semantics.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
targets=c
case "${1:-}" in
    '') ;;
    --tier1) targets='c go java javascript matlab python rust typescript' ;;
    *) echo "Usage: sh algodown/tests/semantics.sh [--tier1]" >&2; exit 2 ;;
esac
fail() { echo "$*" >&2; cat "$work/stdout" "$work/stderr" >&2; exit 1; }

# The published example and written answer are the fixture. Run each target
# separately so one failure cannot be hidden behind another target's output.
awk '/^````algodown$/ { inside=1; next }
     inside && /^````$/ { exit }
     inside { print }' docs/semantics.md > "$work/behavior.md"
grep -Fxq '## Output' "$work/behavior.md"

program() {
    {
        printf '%s\n' '---' "project: $1" '---' '' '## Main' '' '```algodown'
        cat
        echo '```'
    } > "$work/$1.md"
}

reject() {
    program "$1"
    status=0
    "$compiler" check "$work/$1.md" > "$work/stdout" 2> "$work/stderr" || status=$?
    if [ "$status" != 1 ] || ! grep -Fq -- "$2" "$work/stderr"; then
        fail "Expected checker rejection of $1 with $2"
    fi
    echo "$1 check exit $status: $2"
}

reject limit "doesn't fit in a 64-bit int" <<'SPEC'
print(9223372036854775808)
SPEC
reject alias 'storing it here would share it' <<'SPEC'
x = [1]
y = x
print(y)
SPEC
reject unordered 'a set prints in no fixed order' <<'SPEC'
print({1, 2})
SPEC
reject iteration 'a set has no order to loop in' <<'SPEC'
s = {1, 2}
for x in s:
    print(x)
SPEC
reject narrow 'needs numbers, got int | None and int' <<'SPEC'
x: int | None = 4
if x is not None:
    x = None
    print(x + 1)
SPEC

# Exercise both endpoints without relying on an out-of-range literal.
program endpoints <<'SPEC'
hi = 9223372036854775807
lo = -hi - 1
print(hi * 1, lo * 1, lo % -1, hi // 2, hi % 2)
print((-2) ** 63, hi ** 1, 0 ** 0, (-1) ** 4294967297)
print(lo + hi, hi - hi, abs(lo + 1), lo // 1)
print(sum({hi, 1, -1}), sum([lo, hi]))
x = [hi - 1]
x[0] += 1
print(x[0])
SPEC
cat >> "$work/endpoints.md" <<'SPEC'

## Output

```text
9223372036854775807 -9223372036854775808 0 4611686018427387903 1
-9223372036854775808 9223372036854775807 1 -1
-1 0 9223372036854775807 -9223372036854775808
9223372036854775807 -1
9223372036854775807
```
SPEC

program overflow_add <<'SPEC'
a = 9223372036854775807
print(a + 1)
SPEC
program overflow_update <<'SPEC'
a = 9223372036854775807
try:
    a += 1
except Error as e:
    print("caught")
print(a)
SPEC
program overflow_sub <<'SPEC'
a = -9223372036854775807 - 1
print(a - 1)
SPEC
program overflow_mul <<'SPEC'
a = 3037000500
print(a * a)
SPEC
program overflow_neg <<'SPEC'
a = -9223372036854775807 - 1
print(-a)
SPEC
program overflow_abs <<'SPEC'
a = -9223372036854775807 - 1
print(abs(a))
SPEC
program overflow_div <<'SPEC'
a = -9223372036854775807 - 1
print(a // -1)
SPEC
program overflow_pow <<'SPEC'
print(2 ** 63)
SPEC
program overflow_sum <<'SPEC'
print(sum([9223372036854775807, 1, -1]))
SPEC
program overflow_intermediate <<'SPEC'
a = 9223372036854775807
print((a + 1) - 1)
SPEC

program zero <<'SPEC'
z = 0
try:
    print(1 / z)
except Error as e:
    print("caught")
SPEC
program negative_zero <<'SPEC'
z = -0.0
print(1.0 / z)
SPEC
program floor_zero <<'SPEC'
z = 0
print(5 // z)
SPEC
program modulo_zero <<'SPEC'
z = 0
print(5 % z)
SPEC
program unhandled <<'SPEC'
raise Error("bad value")
SPEC

# Require a checked program, no successful output and an identifiable error.
# A missing toolchain, build failure or unrelated nonzero exit is not a pass.
fatal() {
    "$compiler" check "$work/$1.md" --target "$target" > /dev/null
    status=0
    "$compiler" run "$work/$1.md" --target "$target" -o "$work/$target/$1" \
        > "$work/stdout" 2> "$work/stderr" || status=$?
    if [ "$status" != 1 ] || [ -s "$work/stdout" ] || ! grep -Eiq "$2" "$work/stderr"; then
        fail "Expected fatal $1 on $target"
    fi
    echo "$target $1 run exit $status"
    grep -Ei "$2" "$work/stderr"
}
for target in $targets; do
    "$compiler" test "$work/behavior.md" --target "$target" -o "$work/results"
    "$compiler" test "$work/endpoints.md" --target "$target" -o "$work/results"
    "$compiler" test algodown/tests/portable_values.md --target "$target" -o "$work/portable"
    if [ "$target" = python ]; then
        # Replay the same generated module on each available interpreter.
        # This fixture uses no generic syntax. Other specs may need a newer Python.
        awk '/^## Output$/ { output=1; next }
             output && /^```text$/ { body=1; next }
             body && /^```$/ { exit }
             body { print }' algodown/tests/portable_values.md > "$work/portable.txt"
        test -s "$work/portable.txt"
        for python in python3.11 python3.12 python3.13 python3.14 python3.15; do
            if command -v "$python" >/dev/null 2>&1; then
                "$python" --version
                "$python" -B "$work/portable/python/portable_values.py" > "$work/actual.txt"
                diff -u "$work/portable.txt" "$work/actual.txt"
            fi
        done
    fi
    for op in add update sub mul neg abs div pow sum intermediate; do
        fatal "overflow_$op" '^error: integer overflow$'
        grep -Fxq 'error: integer overflow' "$work/stderr" || fail "Unexpected $op overflow on $target"
    done
    fatal zero 'division by zero'
    fatal negative_zero 'division by zero'
    fatal floor_zero '(division|modulo) (or modulo )?by zero'
    if [ "$target" = python ]; then
        fatal modulo_zero '^error: .*(division|modulo) by zero$'
        if grep -q Traceback "$work/stderr"; then fail 'Python printed a traceback'; fi
    else
        fatal modulo_zero 'modulo by zero'
    fi
    fatal unhandled '^error: bad value$'
    if [ "$target" != c ]; then
        status=0
        "$compiler" check "$work/behavior.md" --profile fast --target "$target" \
            > "$work/stdout" 2> "$work/stderr" || status=$?
        if [ "$status" != 1 ] || ! grep -Fq 'fast profile is not available' "$work/stderr"; then
            fail "Expected rejection of fast on $target"
        fi
        echo "$target fast check exit $status"
    fi
done
# Additional C witnesses for references, Unicode, custom equality and
# the alternative branch. Check faults separately from uncaught Error.
target=c
cat > "$work/share.md" <<'SPEC'
---
project: share
---

## Class: Item

| field | type |
|---|---|
| x | int |

## Main

```algodown
a = Item(1)
xs = [a]
ys = copy(xs)
a.x = 2
print(ys[0].x)
print(len("é"), "é" == "é")
print((1, "x") == (1, "x"), True == False)
```

## Output

```text
2
2 False
True False
```
SPEC
"$compiler" test "$work/share.md" --target c -o "$work/cases/share"
cat > "$work/override.md" <<'SPEC'
---
project: override
---

## Class: Item

| field | type |
|---|---|
| x | int |

```algodown
def __eq__(self, other: Item) -> bool:
    return self.x == other.x
```

## Main

```algodown
print(Item(1) == Item(1))
```

## Output

```text
True
```
SPEC
"$compiler" test "$work/override.md" --target c -o "$work/cases/override"
cat > "$work/guard.md" <<'SPEC'
---
project: guard
---

## Main

1. Let *x*, whole number or nothing, be nothing.
2. If *x* is nothing:
   1. Print "absent".
3. Otherwise:
   1. Print *x* + 1.

## Output

```text
absent
```
SPEC
"$compiler" test "$work/guard.md" --target c -o "$work/cases/guard"
program assertion <<'SPEC'
assert False, "failed"
SPEC
program key <<'SPEC'
d = {"z": 1}
print(d["a"])
SPEC
program index <<'SPEC'
xs = [1]
print(xs[2])
SPEC
fatal assertion '^error: assertion failed: failed$'
fatal key '^error: key not found$'
fatal index '^error: list index out of range$'

printf 'Semantics checks passed for %s.\n' "$targets"
