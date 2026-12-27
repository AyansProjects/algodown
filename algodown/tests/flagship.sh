#!/bin/sh
# Offline E1 and E4 checks. Use --source-zip on hosts without wheel tooling.
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
cd "$root"
work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-flagship.XXXXXXXX")
trap 'rm -rf "$work"' EXIT
unset ALGODOWN_PACK_DIR ALGODOWN_EXTERNAL_PACK_DIR
# The first Python 3.11 or newer, unless PYTHON names one. Checked before the builds, which take a minute.
suitable() { "$1" -c 'import sys; sys.exit(sys.version_info < (3, 11))' > /dev/null 2>&1; }
python=${PYTHON:-}
if [ -z "$python" ]; then
    for candidate in python3 python3.11 python3.12 python3.13 python3.14 python3.15; do
        if suitable "$candidate"; then python=$candidate; break; fi
    done
fi
if [ -z "$python" ] || ! suitable "$python"; then
    printf 'This check needs Python 3.11 or newer%s. Set PYTHON to its command.\n' "${python:+, and $python is not}" >&2
    exit 1
fi
for tool in node npm go cargo; do
    if ! command -v "$tool" > /dev/null; then
        printf 'This check builds packages for four languages and needs %s, which is not installed.\n' "$tool" >&2
        printf 'docs/examples/flagship/sensor_core/README.md lists what it needs. The other suites run without it.\n' >&2
        exit 1
    fi
done
case " $* " in
    *' --source-zip '*) ;;
    *)
        if ! "$python" -c 'import pip, setuptools; raise SystemExit(int(setuptools.__version__.split(".")[0]) < 77)' \
            > /dev/null 2>&1; then
            printf 'Building a wheel needs pip and setuptools 77 or newer in %s.\n' "$python" >&2
            printf 'Add them there, set PYTHON to another Python, or pass --source-zip to skip the wheel.\n' >&2
            exit 1
        fi ;;
esac
mkdir "$work/algodown"
for source in "$root/algodown/"*; do
    test "${source##*/}" = build || ln -s "$source" "$work/algodown/"
done
ln -s "$root/docs" "$work/docs"

# Run the tutorial verbatim with no existing compiler or packs.
awk '/^## Count even numbers in C, Python and JavaScript$/ { section = 1 }
     section && /^```sh$/ { code = 1; next }
     code && /^```$/ { exit }
     code { print }' docs/tutorial.md > "$work/tutorial.sh"
test -s "$work/tutorial.sh"
(cd "$work" && sh -eux tutorial.sh) > "$work/actual"
cat "$work/actual"
printf 'Even numbers: 3\nEven numbers: 3\nEven numbers: 3\n' > "$work/expected"
cmp "$work/expected" "$work/actual"
compiler="$work/algodown/build/algodown"
"$compiler" test docs/examples/15_count_even.md --target c python javascript -o "$work/count-even"
sh algodown/build.sh generators "$work/algodown/build/packs" typescript go rust
"$python" -B algodown/tests/sensor_core.py --compiler "$compiler" "$@"
