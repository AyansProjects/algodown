#!/bin/sh
# Exercise the C frontend alone, including complete documents embedded in the grammar.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
compiler=${MDCODE_COMPILER:-algodown/build/algodown}
work=$(mktemp -d "${TMPDIR:-/tmp}/mdcode-grammar.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
accept=0
reject=0
check_spec() {
    "$compiler" check "$1" > /dev/null
    accept=$((accept + 1))
}
reject_spec() {
    status=0
    "$compiler" check "$1" > "$work/log" 2>&1 || status=$?
    if [ "$status" != 1 ] || ! grep -Fq -- "$2" "$work/log"; then
        echo "Expected rejection of $1 containing '$2'" >&2
        cat "$work/log" >&2
        exit 1
    fi
    reject=$((reject + 1))
}
awk -v dir="$work" '
    /^````mdcode$/ { dest = dir "/document " ++n ".md"; next }
    /^````$/ && dest { close(dest); dest = ""; next }
    dest { print > dest }
    END { if (dest || n < 2) exit 1 }
' algodown/schema/grammar.md
find docs/examples -type f \( -name '*.md' -o -name '*.mdcode' -o -name '*.mdc' \) ! -name README.md > "$work/paths"
# Only these four generated documents are package metadata. Check each
# explicitly so a missing changelog or a new, unclassified spec cannot slip by.
for target in go python rust typescript; do
    file="docs/examples/flagship/generated/sensor_core/$target/CHANGELOG.md"
    if ! grep -Fxq '## 0.1.0-alpha.1' "$file"; then
        echo "Expected a package version heading in $file" >&2
        exit 1
    fi
    printf '%s\n' "$file"
done > "$work/changelogs"
grep -Fvx -f "$work/changelogs" "$work/paths" > "$work/specs"
while IFS= read -r spec; do check_spec "$spec"; done < "$work/specs"
check_spec algodown/tests/data/meters/spec.md
for project in churn maintenance hvac; do
    reject_spec "algodown/tests/data/$project/spec.md" "remote sources are unsupported"
done
for spec in "$work"/*.md algodown/conformance/*.md; do check_spec "$spec"; done
for spec in algodown/tests/parser/reject/*.md; do
    case "${spec##*/}" in
        bad_math.md) reason='maths ends too early' ;;
        bad_type.md) reason="don't understand the type" ;;
        data_bound.md) reason='bound `0x10` is not a number' ;;
        invalid_expression.md) reason='syntax error' ;;
        missing_body.md) reason='indented' ;;
        not_a_number.md) reason="'1,000' is not a whole number" ;;
        number_out_of_range.md) reason="'1e400' is outside the range of a number" ;;
        unknown_step.md) reason="don't understand the step" ;;
        unknown_variable.md) reason='unknown name' ;;
        wrong_fence.md) reason='old tag' ;;
        *) echo "Missing expected error for $spec" >&2; exit 1 ;;
    esac
    reject_spec "$spec" "$reason"
done
printf 'Grammar checks passed (%s accepted, %s expected errors).\n' "$accept" "$reject"
