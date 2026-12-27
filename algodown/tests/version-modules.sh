#!/bin/sh
# sh algodown/tests/version-modules.sh TARGET TOOL
#
# The version modules of a pack (algodown/README.md): adds modules to a copy of the pack's runtime, builds
# it and runs a program with TOOL. Modules that are not newer than TOOL must run, oldest first by number and not by
# name (1.2 before 1.10), and one for a later version must not. Nothing but the added files differs from the project.
set -eu
unset ALGODOWN_PACK_DIR ALGODOWN_EXTERNAL_PACK_DIR   # the packs built here are the ones to test

target=$1
tool=$2
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-modules.XXXXXXXX")
trap 'rm -rf "$work"' EXIT HUP INT TERM

copy="$work/café copy"
mkdir -p "$copy"
cp -R "$root/algodown/core" "$root/algodown/languages" "$root/algodown/stdlib" "$root/algodown/build.sh" \
    "$root/algodown/built-targets.txt" "$copy/"
runtime="$copy/languages/$target/runtime"
mkdir -p "$runtime"

# module VERSION TEXT...: the module for a version, as lines
module() {
    file="$runtime/mdc_${target}_$1.$extension"
    shift
    printf '%s\n' "$@" > "$file"
}

case "$target" in
    python)
        extension=py
        module 2_2 'print("first")' 'def _mdc_str(value):' '    return "first"'
        module 2_10 'print("second")' 'def _mdc_str(value):' '' '    return "changed"'
        module 99_0 'print("later")'
        ;;
    ruby)
        extension=rb
        module 1_2 'puts "first"' 'def Mdc.str(v)' '  "first"' 'end'
        module 1_10 'puts "second"' 'def Mdc.str(v)' '  "changed"' 'end'
        module 99_0 'puts "later"'
        ;;
    perl)
        extension=pl
        module 4_2 'print "first\n";' 'package Mdc;' 'sub str { "first" }' '1;'
        module 4_10 'print "second\n";' 'package Mdc;' 'sub str { "changed" }' '1;'
        module 99_0 'print "later\n";' '1;'
        ;;
    lua)
        extension=lua
        module 5_0 'return function(mdc)' '  print("first")' '  mdc.print = function() print("first") end' 'end'
        module 5_1 'return function(mdc)' '  print("second")' '  mdc.print = function() print("changed") end' 'end'
        module 99_0 'return function(mdc) print("later") end'
        ;;
    bash)
        extension=sh
        module 3_1 'echo first' 'mdc_str() { REPLY=sfirst; }'
        module 3_2 'echo second' 'mdc_str() { REPLY=schanged; }' "$(cat "$root/algodown/languages/bash/runtime/mdc_bash_3_2.sh")"
        module 99_0 'echo later'
        ;;
    go)
        # Go chooses by the constraint in the file and runs no module "after" another.
        extension=go
        module 1_10 '//go:build go1.10' '' 'package main' '' 'import "fmt"' '' \
            'func init() { fmt.Println("first\nsecond\nchanged") }'
        module 99_0 '//go:build go99.0' '' 'package main' '' 'import "fmt"' '' 'func init() { fmt.Println("later") }'
        ;;
    *) printf 'no version modules for %s\n' "$target" >&2; exit 1 ;;
esac

cat > "$work/spec.md" <<'SPEC'
---
project: modules
---

## Functions

```algodown
def show(xs: list[str]) -> None:
    print(xs)
```

## Main

```algodown
show(["a"])
```
SPEC

sh "$copy/build.sh" compiler "$work/out" > /dev/null
sh "$copy/build.sh" generators "$work/out/packs" "$target" > /dev/null
"$work/out/algodown" build "$work/spec.md" --target "$target" -o "$work/program" > /dev/null
if [ "$target" = go ]; then
    (cd "$work/program" && GOTOOLCHAIN=local GOFLAGS=-mod=mod "$tool" build -o program .)
    "$work/program/program" | sed "/^\['a'\]$/d" > "$work/actual"
else
    "$tool" "$work/program/modules.$extension" > "$work/actual"
fi
printf 'first\nsecond\nchanged\n' > "$work/expected"
if ! cmp -s "$work/expected" "$work/actual"; then
    printf 'Version modules for %s: expected\n' "$target" >&2
    cat "$work/expected" >&2
    printf 'got\n' >&2
    cat "$work/actual" >&2
    exit 1
fi

# A program in one file brings its modules with it.
case "$target" in
    lua | bash)
        case "$target" in
            lua) example="$root/algodown/tests/text.md" ;;
            *) example="$root/algodown/tests/gpu.md" ;;
        esac
        "$work/out/algodown" build "$example" --profile exact --target "$target" -o "$work/single" > /dev/null
        set -- "$work/single"/*."$extension"
        "$tool" "$1" > "$work/actual"
        if [ "$(sed -n 1,2p "$work/actual")" != "$(printf 'first\nsecond')" ] || grep -q '^later$' "$work/actual"; then
            printf 'Version modules for %s in one file: got\n' "$target" >&2
            sed -n 1,5p "$work/actual" >&2
            exit 1
        fi
        ;;
esac
printf 'Version modules for %s passed.\n' "$target"
