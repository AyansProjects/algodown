#!/bin/sh
# Check the shared productions, reviewed parsers and executable examples.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
compiler=${ALGODOWN_COMPILER:-"$root/algodown/build/algodown"}
case "$compiler" in /*) ;; *) compiler=$root/$compiler ;; esac
doc=docs/english-grammar.md
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-english.XXXXXXXX")
trap 'rm -rf "$work"' EXIT

productions() {
    awk '
        /^## English steps$/ { section++; next }
        section && !finished && /^```ebnf$/ { block=1; next }
        block && /^```$/ { block=0; finished=1; next }
        block { print; lines++ }
        END { if (section!=1 || !finished || !lines) exit 1 }
    ' "$1"
}
productions "$doc" > "$work/guide"
productions algodown/schema/grammar.md > "$work/schema"
diff -u "$work/schema" "$work/guide"

# These are change detectors, not proofs of coverage. Any parser edit
# requires review against both the grammar and the cases below. Normalize
# CRLF so a Windows checkout alone does not force a new review.
reviewed() {
    actual=$(LC_ALL=C tr -d '\r' < "$1" | cksum)
    if [ "$actual" != "$2" ]; then
        echo "Review $1 against the English grammar and fixtures ($actual)" >&2
        exit 1
    fi
}
reviewed algodown/core/english.c '2469376466 110872'
reviewed algodown/core/mathtex.c '1662000165 13752'
reviewed algodown/core/frontend.c '3186999889 123038'
echo 'English productions match the schema and reviewed parser revisions.'

# Extract the literal examples from the guide, preserving all line breaks.
awk -v dir="$work" '
    file {
        if ($0 == closemark) { close(file); file=""; next }
        print > file; next
    }
    /^````algodown$/ {
        file=dir "/example" ++examples ".md"; closemark="````"; next
    }
    /^```scalar$/ { file=dir "/legacy.md"; closemark="```"; next }
    /^```prefix$/ { file=dir "/prefix"; prefix++; closemark="```"; next }
    /^```reject [a-z_]+\.md$/ {
        if (pending || names[$2]++) exit 1
        pending=$2; file=dir "/" pending ".input"; closemark="```"; next
    }
    /^```diagnostic$/ {
        if (!pending) exit 1
        file=dir "/" pending ".expected"; pending=""; closemark="```"; rejects++
    }
    END { if (file || pending || prefix!=1 || examples<4 || rejects<10) exit 1 }
' "$doc"

# Running inside the scratch directory confines the file I/O example.
(
    cd "$work"
    "$compiler" build legacy.md --target c -o "$work/scalar"
    "${CC:-cc}" -std=c11 scalar/legacy.c -lm -o scalar/program
    scalar/program > scalar/actual
    printf '3 1 49 14\n' | cmp - scalar/actual
    echo 'Scalar compatibility output matched.'
    for spec in example*.md; do
        grep -Fxq '## Output' "$spec"
        "$compiler" test "$spec" --target c -o "$work/build-${spec%.md}" < /dev/null
    done
    cases=0
    for input in *.md.input; do
        spec=${input%.input}
        cat prefix "$input" > "$spec"
        status=0
        "$compiler" check "$spec" > stdout 2> stderr || status=$?
        printf '%s check exit %s\n' "$spec" "$status"
        cat stderr
        test "$status" = 1
        test ! -s stdout
        diff -u "$spec.expected" stderr
        cases=$((cases + 1))
    done
    printf '%s rejected phrasings matched the complete diagnostics.\n' "$cases"
)
