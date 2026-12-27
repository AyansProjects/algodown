#!/bin/sh
# Usage: [ALGODOWN_COMPILER=...] [ALGODOWN_PACK_DIR=...] sh source-mapping.sh [output directory]
set -eu
tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ "$#" = 0 ]; then
    work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-mapping.XXXXXXXX")
    trap 'rm -rf "$work"' EXIT
else
    work=$1
    mkdir "$work"
fi
mkdir "$work/no-tools"
ALGODOWN_COMPILER=${ALGODOWN_COMPILER:-$tests/../build/algodown}
cp "$tests/flow_english.md" "$work/steps café.md"
cp "$tests/flow.md" "$work/fenced café.md"
# Host Functions selects the scalar generator without moving any source lines.
sed 's/^## Functions$/## Host Functions/' "$tests/flow.md" > "$work/scalar café.md"

# Require the exact comment immediately above the corresponding generated construct.
sample() {
    awk -v ref="$mark $name:$1" -v pattern="$2" '
        { sub(/^[[:space:]]+/, "") }
        prev == ref && $0 ~ pattern { print FILENAME ":" FNR, ref, "=>", $0; found = 1 }
        { prev = $0 }
        END { if (!found) { print "Missing mapping:", ref, pattern; exit 1 } }
    ' "$source"
}

for target in c python javascript typescript go rust matlab java; do
    case $target in python) mark='#' ;; matlab) mark='%' ;; *) mark='//' ;; esac
    for form in steps fenced scalar; do
        name="$form café.md"
        dir="$work/$target/$form"
        for run in first repeat; do
            PATH="$work/no-tools" "$ALGODOWN_COMPILER" build "$work/$name" --target "$target" -o "$dir/$run"
        done
        diff -r "$dir/first" "$dir/repeat"
        source=
        for file in "$dir/first/"*; do
            case $file in *.json|*.mod) continue ;; esac
            head -n 1 "$file" | grep -F "$name" >/dev/null
            if grep -F "$mark $name:" "$file" >/dev/null; then source=$file; fi
        done
        test -n "$source"
        if [ "$form" = steps ]; then
            sample 8 'while|for'
            sample 11 'even'
            sample 12 '25'
            sample 13 'large'
            sample 14 'break'
            sample 16 'odd'
        else
            sample 25 'negative'
            sample 26 '==| = '
            sample 27 'zero'
            sample 29 'positive'
            sample 48 'continue'
            sample 50 'break'
        fi
        printf '%s %s mappings and byte comparison passed\n' "$target" "$form"
    done
done

# A blank line separates the loop and the update in this fused scalar operation.
name="parallel café.md"
mark=//
sed '11G' "$tests/parallel.md" > "$work/$name"
for run in first repeat; do
    PATH="$work/no-tools" "$ALGODOWN_COMPILER" build "$work/$name" --target c -o "$work/parallel/$run"
done
diff -r "$work/parallel/first" "$work/parallel/repeat"
source="$work/parallel/first/parallel.c"
sample 11 '^[{]$'
sample 13 'md_parallel_total [+]='
sample 25 'md_parallel_total [+]='
printf 'c parallel mappings and byte comparison passed\n'
