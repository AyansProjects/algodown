#!/bin/sh
# The compiler and its C pack suffice. No JSON or Markdown parser is required at test time.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
compiler=${MDCODE_COMPILER:-$root/mdcode/build/mdcode}
work=$(mktemp -d "${TMPDIR:-/tmp}/mdcode-interface.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
spec="$work/café steps.md"
out="$work/café results"

expect() {
    wanted=$1
    shift
    got=0
    "$compiler" "$@" > "$work/stdout" 2> "$work/stderr" || got=$?
    if [ "$wanted" != "$got" ]; then
        echo "Expected $wanted, got $got for $*" >&2
        cat "$work/stdout" "$work/stderr" >&2
        exit 1
    fi
}
success='{"version":1,"diagnostics":[]}'
expect 0 check --json docs/examples/15_count_even.md
test "$(cat "$work/stdout")" = "$success"
test ! -s "$work/stderr"
expect 0 check mdcode/tests/parallel.md --json
test "$(cat "$work/stdout")" = "$success"
expect 2 check --json
expect 2 check --json --json
expect 2 test "$spec" --target c bogus
expect 2 fmt --unknown "$spec"
expect 1 check --json "$spec"
grep -Fq '"severity":"error"' "$work/stdout"
test ! -s "$work/stderr"
cp mdcode/tests/parser/reject/unknown_variable.md "$spec"
expect 1 check "$spec" --json
grep -Fq '"line":8,"col_start":11,"col_end":16' "$work/stdout"
grep -Fq '"edits":[{"line":8,"col_start":11,"col_end":16,"replacement":"count"}]' "$work/stdout"
grep -Fq "$spec" "$work/stdout"
test ! -s "$work/stderr"
cat > "$spec" <<'SPEC'
---
project: unicode
---

## Main

```mdcode
count = 1
print("é😀", coutn)
```
SPEC
expect 1 check --json "$spec"
grep -Fq '"line":9,"col_start":13,"col_end":18,"replacement":"count"' "$work/stdout"
expect 1 check --json mdcode/tests/data/hvac/spec.md
grep -Fq '"line":21,' "$work/stdout"
grep -Fq 'remote sources' "$work/stdout"
expect 0 check --json mdcode/tests/data/meters/spec.md
expect 1 check --json mdcode/tests/data/meters/spec.md --profile fast
grep -Fq 'fast profile is not available' "$work/stdout"
expect 1 check --json mdcode/tests/data/meters/spec.md --target c
grep -Fq 'Data sections require the Python pack' "$work/stdout"
test ! -s "$work/stderr"
expect 1 check --json mdcode/tests/parser/reject/bad_math.md
grep -Fq '\\frac' "$work/stdout"
for example in docs/examples/15_count_even.md mdcode/tests/parallel.md; do
    sed '1a\
mdcode: 99.0
' "$example" > "$spec"
    expect 1 check --json "$spec"
    grep -Fq '"line":2,' "$work/stdout"
    grep -Fq 'unsupported mdcode version' "$work/stdout"
    expect 1 build "$spec" --target c -o "$out"
    test ! -e "$out"
done

cat > "$spec" <<'SPEC'
---
project:   formatting
mdcode: 0.1
---

# A story

1. Say hello.

##    Main

3)    Let *count* be 2.
9. Repeat *count* times:
      8)   Print "café".

## Output

```text
café
café
```
SPEC
expect 1 fmt --check "$spec"
expect 0 fmt "$spec"
cp "$work/stdout" "$work/formatted.md"
grep -Fxq 'project: formatting' "$work/formatted.md"
grep -Fxq '1. Say hello.' "$work/formatted.md"
grep -Fxq '   1. Print "café".' "$work/formatted.md"
expect 0 fmt "$work/formatted.md" --check
printf 'wrong\n' > "$work/formatted.txt"
expect 0 test "$work/formatted.md" -o "$out"
grep -Fq '(c): test passed' "$work/stdout"
sed '/^## Output/,$d' "$work/formatted.md" > "$spec"
expect 1 test "$spec" -o "$out"
grep -Fq 'no Output block' "$work/stderr"
printf 'café\ncafé\n' > "${spec%.md}.txt"
expect 0 test "$spec" --target c -o "$out"
printf 'café\ncafé' > "${spec%.md}.txt"
expect 1 test "$spec" --target c -o "$out"
grep -Fq 'output differs on line 2' "$work/stderr"
# Windows PowerShell 5.1 and some editors start a UTF-8 file with a byte order mark, and `>` there writes UTF-16.
{ printf '\357\273\277'; cat "$work/formatted.md"; } > "$spec"
printf '\357\273\277café\ncafé\n' > "${spec%.md}.txt"
expect 0 check --json "$spec"
test "$(cat "$work/stdout")" = "$success"
expect 0 fmt --check "$spec"
expect 0 test "$spec" --target c -o "$out"
sed '/^## Output/,$d' "$work/formatted.md" > "$work/plain.md"
{ printf '\357\273\277'; cat "$work/plain.md"; } > "$spec"
expect 0 test "$spec" --target c -o "$out"
{ printf '\357\273\277'; cat docs/examples/01_hello_world.md; } > "$spec"
expect 0 check "$spec"
printf '\377\376-\000-\000-\000\n\000' > "$spec"
expect 1 check "$spec"
grep -Fq 'save the file as UTF-8' "$work/stderr"
# Two mistakes in one step: the first one is reported, whichever C compiler built mdcode. Numbers are written the same.
printf '%s\n' '---' 'project: order' '---' '' '## Main' '' '1. Set t*otal* to 3 kilograms.' > "$spec"
expect 1 check "$spec"
grep -Fq 'in "t*otal*"' "$work/stderr"
expect 0 build mdcode/tests/gpu.md --target c -o "$out"
grep -Fq '0x1.4p+1' "$out/gpu.c"
# A linked native file is copied into the build, so a link must not bring in a file from outside the spec's folder.
native="$work/café native"
outside="$work/café native outside"    # the folder's name is the start of this one's
mkdir -p "$native/lib" "$outside"
printf 'static int64_t twice(int64_t x) { return x * 2; }\n' > "$native/lib/real.c"
printf '/* PRIVATE */\n' > "$outside/private.c"
link_spec() {
    printf '%s\n' '---' 'project: linked' 'language: c' '---' '' '## Native: twice' '' '```mdcode' \
        'def twice(x: int) -> int: ...' '```' '' "- c: \`$1\`" '' '## Main' '' '1. Print `twice(21)`.' > "$native/spec.md"
}
refused() {
    link_spec "$1"
    rm -rf "$out"
    expect 1 build "$2" --target c -o "$out"
    grep -Fq "spec.md:12:" "$work/stderr"
    grep -Fq "native file \`$1\` is a link to a file outside the spec's folder" "$work/stderr"
    grep -Fq "hint: copy the file into the spec's folder" "$work/stderr"
    test ! -e "$out"
}
accepted() {
    link_spec "$1"
    rm -rf "$out"
    expect 0 build "$2" --target c -o "$out"
    cmp "$native/lib/real.c" "$out/${1##*/}"
}
ln -s "$outside/private.c" "$native/absolute.c"
ln -s "../café native outside/private.c" "$native/relative.c"
ln -s absolute.c "$native/chain.c"
ln -s "$outside" "$native/folder"
ln -s lib/real.c "$native/inside.c"
ln -s "$native" "$work/linked folder"
for name in absolute.c relative.c chain.c folder/private.c; do
    refused "$name" "$native/spec.md"
    refused "$name" "$work/linked folder/spec.md"
done
for name in lib/real.c inside.c; do
    accepted "$name" "$native/spec.md"
    accepted "$name" "$work/linked folder/spec.md"
done
# The same with the spec named without a folder.
compiler=$(CDPATH= cd -- "$(dirname -- "$compiler")" && pwd)/${compiler##*/}
cd "$native"
refused folder/private.c spec.md
accepted inside.c spec.md
link_spec missing.c
expect 1 build spec.md --target c -o "$out"
grep -Fq 'native file `missing.c` not found next to the spec' "$work/stderr"
link_spec ../private.c
expect 1 check spec.md
grep -Fq "native files are paths inside the spec's folder" "$work/stderr"
cd "$root"
# `run` and `test` report the mistakes in a spec that no full backend takes, and say why they can't run a valid one.
unset target
spec="$work/no main.md"
printf '%s\n' '---' 'project: nomain' '---' '' 'Words only.' > "$spec"
for command in run test; do
    expect 1 $command "$spec" --target c
    grep -Fq 'error: expected a Main section' "$work/stderr"
done
printf '\377\n' > "$spec"
expect 1 run "$spec" --target c
grep -Fq 'error: invalid UTF-8 in the spec' "$work/stderr"
expect 1 run "$work/absent.md" --target c
grep -Fq 'No such file or directory' "$work/stderr"
expect 2 run mdcode/tests/parallel.md --target c
grep -Fq "the scalar generator builds it, because of \`## Host Functions\` or \`parallel_range\`" "$work/stderr"
grep -Fq 'hint: write the program with `mdcode build' "$work/stderr"
# The compiler's own name for a position check: reserved in English specs, and never shown in a message.
spec="$work/positions.md"
printf '%s\n' '---' 'project: names' '---' '' '## Functions' '' '```mdcode' 'def checked_position(n: int) -> int:' \
    '    return n' '```' '' '## Main' '' '1. Print `checked_position(3)`.' > "$spec"
expect 1 check "$spec"
grep -Fq "\`checked_position\` is the compiler's name for a check on positions in English steps" "$work/stderr"
printf '%s\n' '---' 'project: shown' '---' '' '## Main' '' '1. Let *a* be `[1, 2]`.' '2. Let *k* be 1.' \
    '3. Print item *k* from the end of *a* and item *k* of *a*.' > "$spec"
expect 1 check "$spec"
grep -Fq '`and` needs bools; `a[-k]` is int' "$work/stderr"
# A loop that starts at one needs no check.
printf '%s\n' '---' 'project: loops' '---' '' '## Main' '' '1. Let *a* be `[1, 2]`.' '2. For *i* from 1 to 2:' \
    '   1. Print item *i* of *a*.' > "$spec"
expect 0 build "$spec" --target c -o "$out"
if grep -Fq checked_position "$out/loops.c"; then
    printf 'A loop from 1 needs no position check\n' >&2
    exit 1
fi
printf 'Compiler interface checks passed.\n'
