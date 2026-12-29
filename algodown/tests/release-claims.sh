#!/bin/sh
# Check the working tree, including untracked release copy. Extra paths are
# treated as draft release pages, so an announcement can be checked offline.
set -eu
export LC_ALL=C
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-claims.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
fail() { printf '%s\n' "$*" >&2; exit 1; }

# Strip inline emphasis, keep word boundaries and catch line-wrapped claims.
scan() {
    file=$1
    test -f "$file" || fail "Missing release copy: $file"
    awk '
        !NF { if (p) print p; p=""; next }
        { gsub(/[`*]/,""); gsub(/<[^>]*>/," "); gsub(/[[:space:]]+/," "); sub(/^ /,""); sub(/ $/,"")
          gsub(/__/,"")
          p = p ? p " " $0 : $0 }
        END { if (p) print p }
    ' "$file" > "$work/text"
    if grep -Ein "$banned" "$work/text" >&2; then
        fail "Prohibited alpha claim in $file"
    else
        test "$?" -eq 1 || fail "Cannot scan $file"
    fi
}

# These restrictions apply to public copy, not compiler test inputs. Match dataset names as whole words.
banned='production[- ](ready|use)|write once,? +run anywhere|29 (supported |target )?languages|29 supported targets|all 29 (languages|targets)|ai[- ]native'
banned="$banned|small[- ](language[- ])?models?|local[- ](language[- ])?models?|(^|[^a-z])(muse|meta)([^a-z]|$)"
banned="$banned|(^|[^a-z0-9])(humaneval|mbpp|evalplus|uci|m4|indian pines|pavia|salinas|kennedy space center|kaggle|hugging[ -]?face)([^a-z0-9]|$)|scikit-learn (bundled )?datasets"
banned="$banned|(runs?|executes?|supports?|tested|works|passes|available|whole language) (on |in |across |for )?(all 29 targets|every (language|target))"
banned="$banned|gpu execution is verified|verified gpu execution|runs on (a |the )?gpu|(^|[^a-z])(erased|unlearned|removed from the model)([^a-z]|$)"
check_page() {
    scan "$1"
    awk '
        /^(```|~~~)/ {
            if (!fence) { match($0,/^`+|^~+/); fence=substr($0,1,RLENGTH) }
            else if ($0==fence) fence=""
        }
        !fence && /^##? / {
            excluded=($0=="## Not in this release")
        }
        excluded { next }
        { s=tolower($0); gsub(/[`*]/,"",s); gsub(/<[^>]*>/," ",s) }
        s ~ /## (model|api)|(^|[^a-z])(model|api) sections?|(^|[^a-z])(rpc|mcp)([^a-z]|$)|gpu dispatch|automatic.*english|to-english|notebook generation|model training/ { exit 1 }
        s ~ /## data|data (document|section)|runs on:|--deploy/ { exit 1 }
    ' "$1" || fail "Misplaced feature in $1"
}
for file do check_page "$file"; done
cd "$root"
for file in README.md algodown/README.md CHANGELOG.md CONTRIBUTING.md EVIDENCE.md; do check_page "$file"; done
for file in *[Rr][Ee][Ll][Ee][Aa][Ss][Ee]*.md *[Aa][Nn][Nn][Oo][Uu][Nn][Cc]*.md *.html; do
    if test -f "$file"; then check_page "$file"; fi
done
for dir in website site public releases announcements; do
    if test -d "$dir"; then
        find "$dir" -type f \( -name '*.md' -o -name '*.mdx' -o -name '*.html' -o -name '*.txt' \) > "$work/pages"
        while IFS= read -r file; do check_page "$file"; done < "$work/pages"
    fi
done

find docs -name build -prune -o -type f \( -name '*.md' -o -name '*.txt' -o -name '*.html' \) -print > "$work/pages"
while IFS= read -r file; do
    case "$file" in
        docs/language.md|docs/targets.md|docs/tutorial.md|docs/for-agents.md|docs/llms.txt) check_page "$file" ;;
        *) scan "$file" ;;
    esac
done < "$work/pages"

lead='Algodown turns one Markdown algorithm specification into tested code in multiple languages.'
scope='This alpha is for pure-logic algorithm and library cores. It is not a general-purpose application language, not a sandbox, and not production-certified.'
english='Numbered English steps are a fixed grammar written in English form. Open-ended English is rejected.'
shader='Shader source generation and C host generation only. GPU execution is not verified in this release.'
asm='Native assembly generation is experimental and architecture-specific.'
awk -v lead="$lead" -v scope="$scope" '
    BEGIN { RS="" }
    NR==1 && /^<picture>\n/ && /\n<\/picture>$/ { skip=1; next }
    NR==1+skip && ($0=="# Algodown" || $0=="# Algodown (A!)") { ++skip; next }
    !first { first=$0; next }
    !second { second=$0 }
    END { exit !(first==lead && second==scope) }
' README.md || fail "The opening paragraphs must match the alpha specification exactly."
for line in "$english" "$shader" "$asm"; do
    grep -Fq "$line" README.md || fail "README missing: $line"
done

# Pin the release boundary. Native examples are distinct from CLI commands.
awk '
    /^## / { section=$0 }
    section=="## Not in this release" { print }
' README.md > "$work/excluded" || fail "Misplaced feature in README.md"
for label in '## Model' '## API' 'rpc' 'mcp' 'automatic conversion of fenced code into English' 'Direct GPU dispatch' \
    'Data documents' 'runs on:' '--deploy'; do
    grep -Fq -e "$label" "$work/excluded" || fail "Missing from Not in this release: $label"
done

# Claims link to a worked example, a document or a CI job, never to a run log.
if grep -En '\]\([^)]*(evidence/|\.log)' README.md EVIDENCE.md >&2; then fail "A claim links to a run log"; fi

# Independent oracle for the fixed first-party tiers. Comparing all rows also
# catches duplicates, omissions and target swaps that preserve the counts.
{
    for id in c go java javascript matlab python rust typescript; do echo "$id Tier 1"; done
    for id in bash cpp csharp dart gdscript julia kotlin lua mojo objc perl php powershell r ruby scala swift zig; do echo "$id Tier 2"; done
    for id in asm glsl hlsl; do echo "$id Experimental"; done
} > "$work/tiers"
cut -d' ' -f1 "$work/tiers" | sort > "$work/ids"
sort algodown/built-targets.txt > "$work/built"
diff -u "$work/ids" "$work/built"
awk -F'|' '
    /^## / { table=($0=="## Target tiers") }
    table && /^\| `/ { gsub(/[` ]/,"",$2); sub(/ *$/,"",$3); print $2 $3 }
    /^\| (Done|Needs testing|Yet to start) / { exit 1 }
' README.md > "$work/readme"
diff -u "$work/tiers" "$work/readme"
sort "$work/tiers" > "$work/sorted"
awk -F'|' '
    /^\| ID \| Tier \|/ { table=1; next }
    !/^\|/ { table=0 }
    table && /^\| `/ { gsub(/[` ]/,"",$2); sub(/ *$/,"",$3); print $2 $3 }
' algodown/README.md > "$work/guide"
sort "$work/guide" > "$work/guide-sorted"
diff -u "$work/sorted" "$work/guide-sorted"

compiler=${ALGODOWN_COMPILER:-}
if test -z "$compiler"; then
    sh algodown/build.sh compiler "$work"
    compiler="$work/algodown"
fi
mkdir "$work/empty"
export ALGODOWN_PACK_DIR="$work/empty"
unset ALGODOWN_EXTERNAL_PACK_DIR
"$compiler" targets > "$work/list"
awk -v shader="$shader" -v asm="$asm" '
    $2!="pack" || $3!="missing" { exit 1 }
    $4=="Experimental" {
        id=$1
        sub(/^.*Experimental  /,"")
        if ($0 != (id=="asm" ? asm : shader)) exit 1
        print id " Experimental"; next
    }
    NF!=5 { exit 1 }
    { print $1, $4, $5 }
' "$work/list" > "$work/cli" || fail "Unexpected targets output"
diff -u "$work/tiers" "$work/cli"
status=0
"$compiler" targets --require-installed > "$work/required" 2> "$work/error" || status=$?
test "$status" -eq 1 || fail "Missing packs must fail --require-installed"
cmp "$work/list" "$work/required"
grep -Fq '0 of 29 required generator packages are present' "$work/error"
# The command, the bill of materials and the changelog name the same version.
version=$(sed -n 's/^ *"versionInfo": "\([^"]*\)".*/\1/p' algodown/sbom.spdx.json | sed -n 1p)
printf 'algodown %s\n' "$version" > "$work/version"
"$compiler" --version | tr -d '\r' | diff -u "$work/version" -
awk -v version="$version" '$1 == "##" && $2 == version { found=1 } END { exit !found }' CHANGELOG.md || fail "CHANGELOG.md has no section for $version"
status=0
"$compiler" --version extra > "$work/extra" 2> "$work/error" || status=$?
test "$status" -eq 2 && test ! -s "$work/extra" || fail "--version must reject an argument"
printf 'Alpha wording, exclusions, target tiers and version passed.\n'
