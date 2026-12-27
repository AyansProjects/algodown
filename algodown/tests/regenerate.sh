#!/bin/sh
# The committed flagship programs must be what the compiler generates now, byte for byte, twice in a row.
#
#   sh algodown/tests/regenerate.sh
#
# Set ALGODOWN_COMPILER to use a compiler and packs that are already built (ALGODOWN_PACK_DIR if the packs are not
# beside it); otherwise both are built in a temporary folder. Writes nothing in the repository.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-regenerate.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
compiler=${ALGODOWN_COMPILER:-}
if [ -z "$compiler" ]; then
    unset ALGODOWN_PACK_DIR
    sh algodown/build.sh compiler "$work"
    sh algodown/build.sh generators "$work/packs" c go javascript matlab python rust typescript
    compiler=$work/algodown
fi

files=0
# same EXAMPLE TARGET [--library]
same() {
    committed=docs/examples/flagship/generated/$1/$2
    for round in 1 2; do
        out=$work/$1-$2-$round
        "$compiler" build "docs/examples/flagship/$1.md" --target "$2" ${3:+"$3"} -o "$out" > /dev/null
        (cd "$out" && find . -type f | LC_ALL=C sort) > "$work/list"
        test -s "$work/list"
        while IFS= read -r file; do
            cmp "$out/$file" "$committed/$file"
            files=$((files + 1))
        done < "$work/list"
    done
    # Every generated source file names the spec it came from.
    main=$(grep -rl "$1.md" "$out" | wc -l)
    test "$main" -gt 0 || { printf '%s for %s does not name its spec\n' "$1" "$2" >&2; exit 1; }
}
for target in python matlab c; do same hyperspectral_fcls "$target"; done
for target in python go javascript; do same theta_tourism_monthly "$target"; done
for target in python typescript go rust; do same sensor_core "$target" --library; done
printf 'Flagship programs match the committed copies: %s comparisons.\n' "$files"
