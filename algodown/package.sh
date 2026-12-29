#!/bin/sh
set -eu
# macOS gives a link the mode the umask leaves, and the archive records it.
umask 022

usage() {
    printf 'Usage: sh algodown/package.sh [--development] vVERSION DESTINATION\n' >&2
    exit 2
}

development=no
if [ "${1:-}" = --development ]; then
    development=yes
    shift
fi
if [ "$#" -ne 2 ]; then usage; fi
version=$1
case "$version" in
    v[0-9]*) ;;
    *) usage ;;
esac
case "$version" in *[!A-Za-z0-9.-]*) usage ;; esac

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
if [ "$development" = no ] && ! grep -Fq "\"versionInfo\": \"${version#v}\"" "$root/algodown/sbom.spdx.json"; then
    printf 'algodown/sbom.spdx.json describes another version than %s\n' "$version" >&2
    exit 1
fi
os=$(uname -s | tr '[:upper:]' '[:lower:]')
case "$os" in darwin|linux) ;; *) printf 'Unsupported packaging host: %s\n' "$os" >&2; exit 1 ;; esac
arch=$(uname -m)
case "$arch" in arm64|aarch64) arch=arm64 ;; x86_64) arch=x64 ;; esac
name=algodown-$version-$os-$arch
if [ "$development" = yes ]; then name=$name-development; fi
case "$2" in /*) destination=$2 ;; *) destination=$PWD/$2 ;; esac
if [ -e "$destination" ] || [ -L "$destination" ]; then
    printf 'Destination already exists: %s\n' "$destination" >&2
    exit 1
fi
parent=$(dirname -- "$destination")
mkdir -p "$parent"
workspace=$(mktemp -d "$parent/.algodown-package.XXXXXXXX")
trap 'rm -rf "$workspace"' EXIT

payload=$workspace/payload
assets=$workspace/assets
mkdir -p "$assets" "$payload/packs"
targets=$(sh "$root/algodown/build.sh" targets)
sh "$root/algodown/build.sh" compiler "$payload"
sh "$root/algodown/build.sh" generators "$payload/packs" $targets
if [ "$development" = no ] && [ "$("$payload/algodown" --version)" != "algodown ${version#v}" ]; then
    printf 'MD_COMPILER_VERSION in algodown/core/source_version.h is another version than %s\n' "$version" >&2
    exit 1
fi
if [ "$development" = no ]; then
    ALGODOWN_PACK_DIR="$payload/packs" "$payload/algodown" targets --require-installed
fi
cp "$root/LICENSE" "$payload/LICENSE"
# The compiler and the packs hold code ported from other projects; their notices ship in every archive.
cp "$root/THIRD_PARTY_NOTICES.md" "$payload/THIRD_PARTY_NOTICES.md"
cp "$root/README.md" "$payload/README.md"
cp "$root/CHANGELOG.md" "$payload/CHANGELOG.md"

# Keep AppleDouble files and machine-local extended attributes out of archives. The same files give the same
# archive: fixed times, modes, owner and order, and no name or time in the gzip header.
export COPYFILE_DISABLE=1
find "$payload" -type f -exec chmod 644 {} +
chmod 755 "$payload" "$payload/packs" "$payload/algodown" "$payload/packs/"*
TZ=UTC find "$payload" -exec touch -h -t 202601010000 {} +
if tar --version 2>/dev/null | grep -q 'GNU tar'; then
    owner='--owner=0 --group=0 --numeric-owner --format=ustar'
else
    owner='--uid 0 --gid 0 --numeric-owner --format ustar'
fi
# archive NAME FILE...
archive() {
    output=$assets/$1.tar
    shift
    # shellcheck disable=SC2086
    tar -cf "$output" $owner -C "$payload" "$@"
    gzip -n9 "$output"
}
notices='LICENSE THIRD_PARTY_NOTICES.md'
packs=
for target in $targets; do
    archive "$name-generator-$target" $notices "packs/algodown-$target.so"
    packs="$packs packs/algodown-$target.so"
done
archive "$name-core" algodown $notices README.md CHANGELOG.md
archive "$name-all" algodown $notices README.md CHANGELOG.md $packs
cp "$root/algodown/sbom.spdx.json" "$assets/sbom.spdx.json"

(
    cd "$assets"
    if command -v sha256sum >/dev/null 2>&1; then
        sha256sum ./*.tar.gz ./sbom.spdx.json
    else
        shasum -a 256 ./*.tar.gz ./sbom.spdx.json
    fi
) > "$assets/SHA256SUMS"

# Only the invocation that creates the destination may install artifacts there.
mkdir "$destination"
mv "$assets"/* "$destination"
printf 'Wrote %s\n' "$destination"
