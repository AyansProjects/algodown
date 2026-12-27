#!/bin/sh
set -eu

if [ "$#" -ne 2 ]; then
    printf 'Usage: sh algodown/tests/emit-without-python.sh SOURCE_DIRECTORY OUTPUT_DIRECTORY\n' >&2
    exit 2
fi

source_dir=$(CDPATH= cd -- "$1" && pwd)
mkdir -p "$2"
output_dir=$(CDPATH= cd -- "$2" && pwd)

docker run --rm --network none \
    --mount "type=bind,source=$source_dir,target=/src,readonly" \
    --mount "type=bind,source=$output_dir,target=/generated" \
    -e "ALGODOWN_OUTPUT_OWNER=$(id -u):$(id -g)" \
    gcc:14-bookworm sh -ec '
        purge() {
            dpkg --force-depends --purge "$@" >> /tmp/algodown-purge.log 2>&1 ||
                { cat /tmp/algodown-purge.log >&2; exit 1; }
        }
        purge python3-distutils python3-lib2to3 python3
        purge python3.11
        purge python3-minimal
        purge python3.11-minimal
        if command -v python || command -v python3 || command -v python3.11; then
            echo "A Python interpreter is present in the generation environment" >&2
            exit 1
        fi

        sh /src/algodown/tests/conformance.sh --emit-to /generated
        chown -R "$ALGODOWN_OUTPUT_OWNER" /generated
    '
