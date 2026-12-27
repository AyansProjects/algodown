#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/mdcode-packages.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
generated=$work/generated-from-archives
emit_only=no

usage() {
    printf 'Usage: sh algodown/tests/packages.sh [ASSET_DIRECTORY [--emit-to DIRECTORY | --emit-only]]\n' >&2
    exit 2
}

case "$#" in
    0)
        assets=$work/assets
        sh "$root/algodown/package.sh" --development v0.0.0-test "$assets"
        ;;
    1|2|3)
        case "$1" in /*) assets=$1 ;; *) assets=$PWD/$1 ;; esac
        case "$#:${2:-}" in
            1:) ;;
            2:--emit-only) emit_only=yes ;;
            3:--emit-to) if [ -z "$3" ]; then usage; fi; generated=$3 ;;
            *) usage ;;
        esac
        ;;
    *)
        usage
        ;;
esac

(
    cd "$assets"
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum -c SHA256SUMS
    else
        shasum -a 256 -c SHA256SUMS
    fi
)

unset MDCODE_PACK_DIR MDCODE_EXTERNAL_PACK_DIR
bare="$work/compiler only"
selected="$work/selected packs"
all="$work/full bundle"
mkdir "$bare" "$selected" "$all"
set -- "$assets/algodown-"*-core.tar.gz
test "$#" -eq 1
tar -xzf "$1" -C "$bare"
tar -xzf "$1" -C "$selected"
cmp "$root/LICENSE" "$bare/LICENSE"
cmp "$root/THIRD_PARTY_NOTICES.md" "$bare/THIRD_PARTY_NOTICES.md"
spec=$root/docs/examples/01_hello_world.md
for name in algodown mdcode mdc md; do "$bare/$name" check "$spec"; done
test ! -e "$bare/packs"
if "$bare/algodown" build "$spec" --target c -o "$work/missing" > "$work/log" 2>&1; then
    printf 'A compiler-only archive found a C generator\n' >&2
    exit 1
fi
grep -F "error: generator 'c' is not installed" "$work/log"
test ! -e "$work/missing"

set -- "$assets/algodown-"*-generator-c.tar.gz
test "$#" -eq 1
tar -tzf "$1" | grep -Fqx THIRD_PARTY_NOTICES.md
tar -xzf "$1" -C "$selected"
ln -s "$selected/algodown" "$work/algodown"
(
    cd "$work"
    ./algodown targets > selected.txt
    grep -Eq '^c +pack present +Tier 1$' selected.txt
    grep -Eq '^bash +pack missing +Tier 2$' selected.txt
    grep -Eq '^asm +pack missing +Experimental ' selected.txt
    ./algodown build "$spec" --target c -o generated
)
# Every name, found on PATH or through a link elsewhere, uses the packs beside algodown.
mkdir "$work/links"
for name in algodown mdcode mdc md; do
    ln -s "$selected/$name" "$work/links/$name"
    for directory in "$selected" "$work/links"; do
        test "$(cd "$work" && PATH="$directory:$PATH" && "$name" run "$spec" --target c -o "run $name")" = 'Hello, world!'
    done
done
# The C backend writes its runtime, mdc.c, beside the program and builds it as the pack's `algodown run` does.
"${CC:-cc}" -std=c11 -O1 -w -fwrapv -ffp-contract=off "$work/generated/hello_world.c" "$work/generated/mdc.c" -lm \
    -o "$work/program"
"$work/program" > "$work/output"
printf 'Hello, world!\n' > "$work/expected"
diff -u "$work/expected" "$work/output"

set -- "$assets/algodown-"*-all.tar.gz
test "$#" -eq 1
tar -xzf "$1" -C "$all"
for page in LICENSE THIRD_PARTY_NOTICES.md CHANGELOG.md README.md; do cmp "$root/$page" "$all/$page"; done
# The bundle holds the compiler under its four names, every pack and those four pages, and nothing else.
{
    printf '%s\n' algodown mdcode mdc md LICENSE THIRD_PARTY_NOTICES.md CHANGELOG.md README.md
    sed 's|.*|packs/algodown-&.so|' "$root/algodown/built-targets.txt"
} | LC_ALL=C sort > "$work/contents"
tar -tzf "$1" | LC_ALL=C sort | diff -u "$work/contents" -
cmp "$root/algodown/sbom.spdx.json" "$assets/sbom.spdx.json"
grep -Fq ' ./sbom.spdx.json' "$assets/SHA256SUMS"
MDCODE_TEST_INSTALL="$all" sh "$root/algodown/tests/conformance.sh" --emit-to "$generated"
# MDCODE_REQUIRE_ALL=1 names every target, so a missing toolchain fails instead of being skipped.
if [ "$emit_only" = no ]; then
    if [ "${MDCODE_REQUIRE_ALL:-}" = 1 ]; then
        # shellcheck disable=SC2046
        sh "$root/algodown/tests/conformance.sh" --run-from "$generated" $(cat "$root/algodown/built-targets.txt")
    else
        sh "$root/algodown/tests/conformance.sh" --run-from "$generated"
    fi
fi
printf 'Compiler-only, selected-pack, and full-bundle installs passed.\n'
