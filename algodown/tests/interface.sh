#!/bin/sh
# The compiler and its C pack suffice. No JSON or Markdown parser is required at test time.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
compiler=${ALGODOWN_COMPILER:-$root/algodown/build/algodown}
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-interface.XXXXXXXX")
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
expect 0 check algodown/tests/parallel.md --json
test "$(cat "$work/stdout")" = "$success"
expect 2 check --json
expect 2 check --json --json
expect 2 test "$spec" --target c bogus
expect 2 fmt --unknown "$spec"
expect 1 check --json "$spec"
grep -Fq '"severity":"error"' "$work/stdout"
test ! -s "$work/stderr"
cp algodown/tests/parser/reject/unknown_variable.md "$spec"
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

```algodown
count = 1
print("é😀", coutn)
```
SPEC
expect 1 check --json "$spec"
grep -Fq '"line":9,"col_start":13,"col_end":18,"replacement":"count"' "$work/stdout"
expect 1 check --json algodown/tests/data/hvac/spec.md
grep -Fq '"line":21,' "$work/stdout"
grep -Fq 'remote sources' "$work/stdout"
expect 0 check --json algodown/tests/data/meters/spec.md
expect 1 check --json algodown/tests/data/meters/spec.md --profile fast
grep -Fq 'fast profile is not available' "$work/stdout"
expect 1 check --json algodown/tests/data/meters/spec.md --target c
grep -Fq 'Data sections require the Python pack' "$work/stdout"
test ! -s "$work/stderr"
expect 1 check --json algodown/tests/parser/reject/bad_math.md
grep -Fq '\\frac' "$work/stdout"
# The version line is `algodown: 0.1`, and both frontends read it. The old name, `mdcode`, is an error in both, as a
# version key and as a fence tag.
for example in docs/examples/15_count_even.md algodown/tests/parallel.md; do
    grep -v '^algodown: ' "$example" > "$work/unversioned.md"
    sed 's/^project:/algodown: 0.1\
project:/' "$work/unversioned.md" > "$spec"
    test "$(sed -n 2p "$spec")" = 'algodown: 0.1'
    expect 0 check --json "$spec"
    sed 's/^algodown: 0.1/algodown: 99.0/' "$spec" > "$work/unsupported.md"
    expect 1 check --json "$work/unsupported.md"
    grep -Fq '"line":2,' "$work/stdout"
    grep -Fq 'unsupported algodown version' "$work/stdout"
    expect 1 build "$work/unsupported.md" --target c -o "$out"
    test ! -e "$out"
    sed 's/^project:/algodown: 0.1\
project:/' "$spec" > "$work/repeated.md"
    expect 1 check --json "$work/repeated.md"
    grep -Fq '"line":3,' "$work/stdout"
    grep -Fq 'duplicate algodown version' "$work/stdout"
    sed 's/^algodown: 0.1/mdcode: 0.1/' "$spec" > "$work/old-key.md"
    expect 1 check "$work/old-key.md"
    grep -Fq 'is the old name of the version setting' "$work/stderr"
    grep -Fq 'hint: write algodown: 0.1' "$work/stderr"
    expect 1 build "$work/old-key.md" --target c -o "$out"
    test ! -e "$out"
done
for section in '## Functions' '## Host Functions'; do
    printf '%s\n' '---' 'project: old_fence' '---' '' "$section" '' '```mdcode' 'def one() -> int:' '    return 1' '```' '' \
        '## Main' '' '1. Print 1.' > "$spec"
    expect 1 check "$spec"
    grep -Fq ':7:1: error: ```mdcode is the old tag of code blocks' "$work/stderr"
    grep -Fq 'hint: write ```algodown' "$work/stderr"
done

cat > "$spec" <<'SPEC'
---
project:   formatting
algodown: 0.1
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
# A spec's name can have any ending, or none: the same commands work and the same program comes out.
endings="$work/café endings"
mkdir "$endings"
for ending in md mdc markdown v1.algo c none txt; do
    named="$endings/café steps.$ending"
    if [ "$ending" = none ]; then named="$endings/café steps"; fi
    cp "$work/formatted.md" "$named"
    expect 0 check --json "$named"
    test "$(cat "$work/stdout")" = "$success"
    expect 0 fmt --check "$named"
    expect 0 test "$named" --target c -o "$endings/test"
    expect 0 run "$named" --target c -o "$endings/run"
    printf 'café\ncafé\n' | cmp - "$work/stdout"
    expect 0 build "$named" --target c -o "$endings/$ending"
    sed "s/${named##*/}/café steps.md/g" "$endings/$ending/formatting.c" > "$endings/$ending.out"
    cmp "$endings/md.out" "$endings/$ending.out"
    # Without an Output block, the answer is in the .txt file of the same name.
    sed '/^## Output/,$d' "$work/formatted.md" > "$named"
    if [ "$ending" = txt ]; then
        expect 1 test "$named" --target c -o "$endings/test"
        grep -Fq 'no Output block' "$work/stderr"
        continue
    fi
    stem=${named%".${ending##*.}"}
    printf 'café\ncafé\n' > "$stem.txt"
    expect 0 test "$named" --target c -o "$endings/test"
    rm "$stem.txt"
done
# Nothing that a build writes can replace the spec itself, in either frontend or through a link.
own="$work/own output"
mkdir "$own"
refused() {
    cp "$own/$2" "$own.kept"
    expect 1 "$1" "$own/$2" --target c -o "$3"
    grep -Fq 'this would overwrite the spec' "$work/stderr"
    cmp "$own.kept" "$own/$2"
}
cp "$work/formatted.md" "$own/formatting.c"
refused build formatting.c "$own"
ln -s "$own" "$work/own link"
refused build formatting.c "$work/own link"
rm "$own/formatting.c"
cp "$work/formatted.md" "$own/formatting"
refused run formatting "$own"
expect 0 build "$own/formatting" --target c -o "$own"
cp algodown/tests/parallel.md "$own/parallel.c"
refused build parallel.c "$own"
test "$(ls "$own" | grep -c '^parallel')" -eq 1    # no unfinished file is left beside it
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
# Two mistakes in one step: the first one is reported, whichever C compiler built algodown. Numbers are written the same.
printf '%s\n' '---' 'project: order' '---' '' '## Main' '' '1. Set t*otal* to 3 kilograms.' > "$spec"
expect 1 check "$spec"
grep -Fq 'in "t*otal*"' "$work/stderr"
expect 0 build algodown/tests/gpu.md --target c -o "$out"
grep -Fq '0x1.4p+1' "$out/gpu.c"
# A linked native file is copied into the build, so a link must not bring in a file from outside the spec's folder.
native="$work/café native"
outside="$work/café native outside"    # the folder's name is the start of this one's
mkdir -p "$native/lib" "$outside"
printf 'static int64_t twice(int64_t x) { return x * 2; }\n' > "$native/lib/real.c"
printf '/* PRIVATE */\n' > "$outside/private.c"
link_spec() {
    printf '%s\n' '---' 'project: linked' 'language: c' '---' '' '## Native: twice' '' '```algodown' \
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
expect 2 run algodown/tests/parallel.md --target c
grep -Fq "the scalar generator builds it, because of \`## Host Functions\` or \`parallel_range\`" "$work/stderr"
grep -Fq 'hint: write the program with `algodown build' "$work/stderr"
# The compiler's own name for a position check: reserved in English specs, and never shown in a message.
spec="$work/positions.md"
printf '%s\n' '---' 'project: names' '---' '' '## Functions' '' '```algodown' 'def checked_position(n: int) -> int:' \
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
