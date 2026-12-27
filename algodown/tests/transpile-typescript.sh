#!/bin/sh
set -eu

if [ "$#" -ne 3 ]; then
    printf 'Usage: sh algodown/tests/transpile-typescript.sh GENERATED_DIRECTORY OUTPUT_DIRECTORY TYPESCRIPT_TOOL_DIRECTORY\n' >&2
    exit 2
fi

generated=$1
output=$2
modules=$3/node_modules
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
node=${ALGODOWN_TEST_NODE:-node}

for program in "$generated/typescript"/*; do
    if [ ! -d "$program" ]; then continue; fi
    name=${program##*/}
    destination=$output/javascript/$name
    mkdir -p "$destination"
    if [ -f "$program/package.json" ]; then
        cp "$program/package.json" "$destination/"
    fi
    "$node" "$modules/typescript/bin/tsc" --strict --noEmitOnError --target es2022 \
        --module nodenext --rewriteRelativeImportExtensions \
        --typeRoots "$modules/@types" --types node --outDir "$destination" "$program"/*.ts
done

sh "$root/algodown/tests/conformance.sh" --run-from "$output" javascript
