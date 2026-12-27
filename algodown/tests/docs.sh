#!/bin/sh
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"

for page in docs/*.md; do
    grep -Fq "(${page#docs/})" docs/llms.txt || {
        printf 'docs/llms.txt omits %s\n' "$page" >&2
        exit 1
    }
done
printf 'docs/llms.txt index passed.\n'

work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-docs.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
mkdir "$work/algodown"
for source in "$root/algodown/"*; do
    test "${source##*/}" = build || ln -s "$source" "$work/algodown/"
done
ln -s "$root/docs" "$work/docs"
unset ALGODOWN_PACK_DIR ALGODOWN_EXTERNAL_PACK_DIR

run_quick_start() {
    awk -v heading="$2" '
        $0 == heading { section = 1 }
        section && /^```(bash|sh)$/ { code = 1; next }
        code && /^```$/ { exit }
        code { print }
    ' "$1" > "$work/quick-start.sh"
    test -s "$work/quick-start.sh"
    (cd "$work" && sh -eu quick-start.sh) > "$work/output"
    lines=$(printf '%s\n' "$3" | wc -l | tr -d ' ')
    test "$(tail -n "$lines" "$work/output")" = "$3"
}

extract_fence() {
    awk -v heading="$2" -v opening="$3$4" -v closing="$3" '
        BEGIN { section = heading == "" }
        $0 == heading { section = 1 }
        section && $0 == opening { block = 1; next }
        block && $0 == closing { exit }
        block { print }
    ' "$1"
}

run_quick_start README.md '## Build from source' 'Even numbers: 3
Even numbers: 3
Even numbers: 3'
ALGODOWN_COMPILER="$work/algodown/build/algodown" sh algodown/tests/release-claims.sh
ALGODOWN_COMPILER="$work/algodown/build/algodown" sh algodown/tests/english-grammar.sh
ALGODOWN_COMPILER="$work/algodown/build/algodown" sh algodown/tests/semantics.sh
ALGODOWN_COMPILER="$work/algodown/build/algodown" python3 -B algodown/tests/diagnostics.py
run_quick_start algodown/README.md '## Linux and macOS' 'Hello, world!'

extract_fence docs/for-agents.md '## Runnable template' '````' markdown > "$work/spec.md"
test -s "$work/spec.md"
run_quick_start docs/for-agents.md '## Runnable template' '42'
run_quick_start algodown/README.md '## Port existing code' '42'

tutorial=docs/tutorial.md
for example in hello zoo; do
    case "$example" in
        hello) heading='## 1. A first program' ;;
        zoo) heading='## 2. Classes, records and interfaces' ;;
    esac
    extract_fence "$tutorial" "$heading" '````' algodown > "$work/$example.md"
    test -s "$work/$example.md"
    expected=$(extract_fence "$tutorial" "$heading" '```' output)
    test -n "$expected"
    run_quick_start "$tutorial" "$heading" "$expected"
done
{
    printf '%s\n' '---' 'project: hello_fenced' '---' ''
    extract_fence "$tutorial" '## 1. A first program' '````' markdown
} > "$work/hello-fenced.md"
extract_fence "$tutorial" '## 1. A first program' '```' output > "$work/expected"
(cd "$work" && algodown/build/algodown run hello-fenced.md --target c -o algodown/build/tutorial-fenced) > "$work/output"
cmp "$work/expected" "$work/output"
printf 'README, tutorial, Python import, and AI agent quick starts passed.\n'

# Read the hand-written result independently of the compiler.
for spec in docs/examples/0*.md docs/examples/1[04567]_*.md docs/examples/algorithms/[0-9]*.md; do
    extract_fence "$spec" '## Output' '```' text > "$work/expected"
    test -s "$work/expected" || { echo "No expected result in $spec" >&2; exit 1; }
    (cd "$work" && algodown/build/algodown run "$spec" --target c -o "algodown/build/examples/${spec##*/}") > "$work/output"
    cmp "$work/expected" "$work/output" || { echo "Output differs for $spec" >&2; exit 1; }
done
printf 'All 31 examples with expected output passed on C.\n'
