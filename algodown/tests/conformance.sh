#!/bin/sh
set -eu

mode=all
require_all=no
artifacts=
usage() {
    printf 'Usage: %s [--emit-to DIRECTORY | --run-from DIRECTORY [TARGET ...] | --require-all]\n' "$0" >&2
    exit 2
}

case $# in
    0) ;;
    1)
        if [ "$1" != "--require-all" ]; then usage; fi
        require_all=yes
        ;;
    *)
        artifacts=$2
        case "$1" in
            --emit-to)
                if [ "$#" -ne 2 ]; then usage; fi
                mode=emit
                ;;
            --run-from)
                mode=run
                shift 2
                ;;
            *) usage ;;
        esac
        ;;
esac

root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
targets=$(sh "$root/algodown/build.sh" targets)
if [ "$mode" = run ] && [ "$#" -gt 0 ]; then
    for target in "$@"; do
        if ! grep -Fxq -- "$target" "$root/algodown/built-targets.txt"; then
            printf 'Unknown native test target: %s\n' "$target" >&2
            exit 2
        fi
    done
    targets=$*
fi

work=$(mktemp -d "${TMPDIR:-/tmp}/algodown-native.XXXXXXXX")
# The program run_scalar is running: `set -e` stops this script when it fails, and this says which one it was.
running=
trap 'status=$?
    if [ "$status" != 0 ] && [ -n "$running" ]; then printf "%s stopped with status %s\n" "$running" "$status" >&2; fi
    rm -rf "$work"' EXIT
compiler=$work/algodown
packs="$work/installed packs"
mkdir "$packs" "$work/no-tools"
artifacts=${artifacts:-"$work/generated"}
cc=${CC:-cc}
cxx=${CXX:-c++}
openmp_flag=
if [ "${ALGODOWN_TEST_OPENMP:-0}" = 1 ]; then openmp_flag=-fopenmp; fi
# ALGODOWN_SANITIZE=address,undefined: build.sh instruments the compiler and packs, and the generated C and C++
# programs are built the same way, so the C runtime is checked too. Leak reports are off: the compiler and the
# C runtime are short-lived processes that leave freeing to the operating system.
sanitize_flags=
if [ -n "${ALGODOWN_SANITIZE:-}" ]; then
    sanitize_flags="-fsanitize=$ALGODOWN_SANITIZE -fno-sanitize-recover=all -fno-omit-frame-pointer -g"
    ASAN_OPTIONS=${ASAN_OPTIONS:-detect_leaks=0:abort_on_error=0}
    UBSAN_OPTIONS=${UBSAN_OPTIONS:-print_stacktrace=1}
    export ASAN_OPTIONS UBSAN_OPTIONS
    # Programs here run with a bare PATH, so name the symbolizer up front for readable reports.
    if [ -z "${ASAN_SYMBOLIZER_PATH:-}" ]; then
        for symbolizer in llvm-symbolizer /opt/homebrew/opt/llvm/bin/llvm-symbolizer /usr/local/opt/llvm/bin/llvm-symbolizer; do
            if found=$(command -v "$symbolizer"); then
                ASAN_SYMBOLIZER_PATH=$found
                export ASAN_SYMBOLIZER_PATH
                break
            fi
        done
    fi
fi

native() {
    PATH="$work/no-tools" ALGODOWN_PACK_DIR="$packs" "$compiler" "$@"
}

# Each program gets its own folder, $artifacts/TARGET/PROJECT: a backend writes its runtime and fixed file
# names (main.go, Main.java, ...) beside the program.
generate() {
    spec=$1
    PATH="$work/no-tools" ALGODOWN_PACK_DIR= "$compiler" check "$spec" --profile exact
    project=$(sed -n 's/^project:[[:space:]]*//p' "$spec" | head -n 1)
    for target in ${2:-$targets}; do
        native build "$spec" --profile exact --target "$target" -o "$artifacts/$target/$project"
    done
}

# The fixtures whose functions use text or print: GPU targets must reject them at that line.
cpu_targets() {
    printf '%s\n' $targets | grep -Fxv -e glsl -e hlsl | tr '\n' ' '
}

generate_cpu() {
    spec=$1
    gpu_line=$2
    generate "$spec" "$(cpu_targets)"
    for target in $targets; do
        case "$target" in glsl|hlsl) ;; *) continue ;; esac
        if native build "$spec" --profile exact --target "$target" -o "$work/gpu-rejected" > "$work/log" 2>&1; then
            printf 'Expected the %s generator to reject %s\n' "$target" "$spec" >&2
            exit 1
        fi
        # A backend reports the line, as the reference does; a scalar generator adds column 1.
        grep -F -e "$(basename "$spec"):$gpu_line: error:" -e "$(basename "$spec"):$gpu_line:1: error:" "$work/log"
        test ! -e "$work/gpu-rejected" || test -z "$(ls -A "$work/gpu-rejected")"
    done
}

# compile_c DIRECTORY PROJECT PROGRAM: builds a generated C program. A scalar generator's is one file, built with
# every warning as an error; the C backend's has its runtime, mdc.c, beside it and builds as its pack does.
compile_c() {
    if [ -e "$1/mdc.c" ]; then
        "$cc" -std=c11 -O1 -w -fwrapv -ffp-contract=off $sanitize_flags "$1/$2.c" "$1/mdc.c" -lm -o "$3"
    else
        "$cc" -std=c11 -pedantic -Wall -Wextra -Werror $sanitize_flags "$1/$2.c" -lm -o "$3"
    fi
}

expect_rejected() {
    if native check "$1" > "$work/log" 2>&1; then
        printf 'Expected the checker to reject %s\n' "$1" >&2
        exit 1
    fi
    grep -F "$2" "$work/log"
}

expect_unavailable() {
    feature=$1
    shift
    result=0
    native "$@" > "$work/log" 2>&1 || result=$?
    test "$result" = 2
    grep -F "error: $feature is unavailable in the standalone compiler" "$work/log"
    grep -F '  hint: ' "$work/log"
}

check_output_paths() {
    spec="$root/docs/examples/01_hello_world.md"
    output="$work/new parent/résumé/c"
    native build "$spec" --target c -o "$output"
    native build "$spec" --target c -o "$output"
    test -s "$output/hello_world.c"
    printf 'keep me\n' > "$work/file"
    if native build "$spec" --target c -o "$work/file/nested" > "$work/log" 2>&1; then
        printf 'Expected a file in the output path to prevent generation\n' >&2
        exit 1
    fi
    test "$(cat "$work/file")" = 'keep me'
    grep -F "$work/file/nested: error:" "$work/log"
}

check_diagnostics() {
    expect_rejected "$root/algodown/tests/type_error.md" \
        "type_error.md:9:9: error: 'one' is str, but int is needed here"

    expect_unavailable 'import --verify' import example.py --verify c
    expect_unavailable 'algodown lang' lang list
    expect_unavailable 'check --explain' check spec.md --explain

    if native build "$root/algodown/tests/type_error.md" --target c -o "$work/invalid" > "$work/log" 2>&1; then
        echo "Expected build to reject an invalid spec" >&2
        exit 1
    fi
    test ! -e "$work/invalid"

    if PATH="$work/no-tools" ALGODOWN_PACK_DIR= "$compiler" build \
        "$root/docs/examples/01_hello_world.md" --target c -o "$work/missing" > "$work/log" 2>&1; then
        echo "Expected build to require the optional C generator" >&2
        exit 1
    fi
    grep -F "error: generator 'c' is not installed" "$work/log"
    test ! -e "$work/missing"

    mkdir "$work/incompatible"
    cat > "$work/old-pack.c" <<'OLD_PACK'
#include "generator.h"
ALGODOWN_GENERATOR_EXPORT const MdGenerator *algodown_generator_v8(void) {
    static const MdGenerator old = {.abi = 8};
    return &old;
}
OLD_PACK
    "$cc" -std=c11 -pedantic -Wall -Wextra -Werror -fPIC -shared \
        -I "$root/algodown/core" "$work/old-pack.c" -o "$work/incompatible/algodown-c.so"
    if PATH="$work/no-tools" ALGODOWN_PACK_DIR="$work/incompatible" "$compiler" build \
        "$root/docs/examples/01_hello_world.md" --target c -o "$work/wrong-abi" > "$work/log" 2>&1; then
        echo "Expected build to reject an incompatible generator" >&2
        exit 1
    fi
    grep -F "error: incompatible generator 'c'" "$work/log"
    test ! -e "$work/wrong-abi"

    cat > "$work/shared-state.md" <<'SPEC'
---
project: shared_state
---
## Main
```algodown
total = 0
for i in parallel_range(10):
    total += total + i
```
SPEC
    expect_rejected "$work/shared-state.md" 'parallel_range term cannot read the accumulator'
    if native build "$root/algodown/tests/parallel.md" --target python -o "$work/parallel-python" > "$work/log" 2>&1; then
        echo "Expected the Python generator to reject parallel_range" >&2
        exit 1
    fi
    grep -F "error: native generator 'python' does not support parallel_range" "$work/log"
    test ! -e "$work/parallel-python"
}

check_python_import() {
    python_source="$work/python source"
    mkdir -p "$python_source/é"
    cat > "$python_source/é/program.py" <<'PY'
from __future__ import annotations

def double(value: int) -> int:
    """A Python docstring retained in the source copy."""
    return value * 2

def total(count: int) -> int:
    result = 0
    for i in range(count):
        result += double(i)
    return result

def label(value: str, /, before: str = "[", *, after: str = "]") -> str:
    return before + value + after

def echo(value: str) -> str:
    print(value)
    return value

if __name__ == "__main__":
    print(f"total={total(7)}")
    print(label("default"))
    print(label("ordered", after=echo("}"), before=echo("{")))
PY
    cat > "$python_source/partial.py" <<'PY'
from math import fabs as abs

def incompatible(x: int) -> int:
    return "a string"

def depends(x: int) -> int:
    return incompatible(x)

def shadowed(x: int) -> int:
    return abs(x)

def retained(x: int) -> int:
    return x + 1
PY
    printf 'def broken(:\n' > "$python_source/broken.py"
    ln -s "$python_source" "$python_source/loop"
    imported="$work/python import/results"
    native import "$python_source" --from python -o "$imported/"
    for file in é/program.py partial.py broken.py; do
        cmp "$python_source/$file" "$imported/original/$file"
    done
    grep -F 'Files inspected: 3' "$imported/import_report.md"
    grep -F 'Top-level functions translated: 5 of 8' "$imported/import_report.md"
    grep -F 'Files with translated Main: 1' "$imported/import_report.md"
    grep -F 'retained whole file:' "$imported/import_report.md"
    grep -F 'retained `incompatible`: return value does not match' "$imported/import_report.md"
    grep -F 'retained `depends`: unknown function or unsupported call' "$imported/import_report.md"
    grep -F "retained \`shadowed\`: call to 'abs' depends on a retained binding" "$imported/import_report.md"
    test ! -e "$imported/specs/broken.md"
    native check "$imported/specs/partial.md"
    native build "$imported/specs/é/program.md" --target c -o "$work/python-program"
    compile_c "$work/python-program" py_program "$work/translated"
    printf 'total=42\n[default]\n}\n{\n{ordered}\n' > "$work/import-expected"
    "$work/translated" > "$work/import-actual"
    diff -u "$work/import-expected" "$work/import-actual"
    if native import "$python_source" -o "$imported" > "$work/log" 2>&1; then
        printf 'Expected import to preserve an existing output directory\n' >&2
        exit 1
    fi
    grep -F 'choose a new directory' "$work/log"
}

check_python_lookup_import() {
    cat > "$work/lookup.py" <<'PY'
import threading as storage

state = storage.local()
table = {"a": "earlier", "a": "last", "": "empty key"}
mutable = {"a": "original"}
aliased = {"a": "original"}
alias = aliased

def direct(code: str) -> str:
    return table.get(code, "direct fallback")

def from_state() -> str:
    try:
        return table[state.code]
    except (KeyError, AttributeError):
        return "state fallback"

def uses_old_signature() -> str:
    return from_state()

def unchecked() -> str:
    try:
        return table[state.code]
    except KeyError:
        return "no attribute fallback"

def unsafe(code: str) -> str:
    return mutable.get(code, "fallback")

def escaped(code: str) -> str:
    return aliased.get(code, "fallback")

mutable["a"] = "changed"
PY
    result="$work/lookup-import"
    native import "$work/lookup.py" -o "$result"
    grep -F 'Top-level functions with emitted code: 2 of 6' "$result/import_report.md"
    grep -F 'adapted `from_state` as `from_state_for_key(key: str)`' "$result/import_report.md"
    for symbol in uses_old_signature unchecked; do
        grep -F "retained \`$symbol\`:" "$result/import_report.md"
    done
    for symbol in unsafe escaped; do
        grep -F "retained \`$symbol\`: lookup table has a write or an escaping reference" "$result/import_report.md"
    done
    cmp "$work/lookup.py" "$result/original/lookup.py"
    spec="$work/lookup.md"
    sed '/^## Main$/,$d' "$result/specs/lookup.md" > "$spec"
    cat >> "$spec" <<'ALGODOWN'
## Main

```algodown
print(direct("a"), direct("missing"))
print(from_state_for_key("a"), from_state_for_key(""), from_state_for_key("missing"))
```
ALGODOWN
    native build "$spec" --target c -o "$result/c"
    compile_c "$result/c" py_lookup "$result/program"
    printf 'last direct fallback\nlast empty key state fallback\n' > "$result/expected.txt"
    "$result/program" > "$result/actual.txt"
    diff -u "$result/expected.txt" "$result/actual.txt"
}

check_python_callback_import() {
    cat > "$work/callbacks.py" <<'PY'
from collections.abc import Callable

def algodown_dispatch_int_0(value: int) -> str:
    return f"integer: {value}"

def format_float(value: float) -> str:
    return f"float: {value / 2.0}"

def choose_formatter() -> Callable[[int], str]:
    return algodown_dispatch_int_0

def apply_int(formatter: Callable[[int], str], value: int) -> str:
    return formatter(value)

def apply_float(formatter: Callable[[float], str], value: int) -> str:
    return formatter(value)

print(apply_int(choose_formatter(), 7))
print(apply_float(format_float, 7))
PY
    result="$work/callback-import"
    native import "$work/callbacks.py" -o "$result"
    grep -F 'Top-level functions translated: 5 of 5' "$result/import_report.md"
    spec="$result/specs/callbacks.md"
    native build "$spec" --target c -o "$result/generated"
    compile_c "$result/generated" py_callbacks "$result/program"
    printf 'integer: 7\nfloat: 3.5\n' > "$result/expected.txt"
    "$result/program" > "$result/actual.txt"
    diff -u "$result/expected.txt" "$result/actual.txt"

    sed 's/apply_float(format_float, 7)/apply_float(choose_formatter(), 7)/' "$spec" > "$work/invalid-callback.md"
    expect_rejected "$work/invalid-callback.md" 'argument type does not match the parameter type'
}

check_python_optional_import() {
    cat > "$work/optional.py" <<'PY'
def md_optional_unwrap_text(value: bool) -> bool:
    return value

def maybe_text(value: None | str, enabled: bool) -> str | None:
    if not enabled:
        return None
    return value

def maybe_int(value: int | None) -> int | None:
    return value

def absent() -> None:
    pass

def narrowed_value(value: int | None) -> int:
    if value is None:
        return -1
    return value + 1

def narrowed_loop(value: int | None) -> int:
    steps = 0
    while value is not None and 0 < value < 10:
        steps += value
        value = None
    return steps

def narrowed_branch(value: str | None) -> int:
    if value is None or len(value) == 0:
        return 0
    else:
        return len(value + "!")

text: str | None = absent()
absent()
print(text is None, maybe_text('', True) is not None, f"<{maybe_text('café 😀', True)}>")
text = maybe_text('ignored', False)
print(text, maybe_int(-9223372036854775808), md_optional_unwrap_text(True))
print(narrowed_value(None), narrowed_value(2), narrowed_loop(3), narrowed_branch('ok'), narrowed_branch(None))
PY
    result="$work/optional-import"
    native import "$work/optional.py" -o "$result"
    grep -F 'Top-level functions translated: 7 of 7' "$result/import_report.md"
    spec="$result/specs/optional.md"
    native build "$spec" --target c -o "$result/generated"
    compile_c "$result/generated" py_optional "$result/program"
    printf 'True True <café 😀>\nNone -9223372036854775808 True\n-1 3 3 3 0\n' > "$result/expected.txt"
    "$result/program" > "$result/actual.txt"
    diff -u "$result/expected.txt" "$result/actual.txt"

    cat > "$work/unwrap-none.md" <<'SPEC'
---
project: unwrap_none
---
## Main
```algodown
value: bool | None = None
print(unwrap(value))
```
SPEC
    native build "$work/unwrap-none.md" --target c -o "$result/unwrap"
    compile_c "$result/unwrap" unwrap_none "$result/failure"
    status=0
    "$result/failure" > "$work/log" 2>&1 || status=$?
    test "$status" -eq 1
    grep -F 'ValueError: cannot unwrap None' "$work/log"

    cat > "$work/loop-narrowing.md" <<'SPEC'
---
project: loop_narrowing
---
## Main
```algodown
value: int | None = 1
while value > 0:
    value = None
```
SPEC
    expect_rejected "$work/loop-narrowing.md" "can't order int | None and int with \`>\`"

    cat > "$work/english-loop-narrowing.md" <<'SPEC'
---
project: english_loop_narrowing
---
## Functions
```algodown
def optional_number() -> int | None:
    return 1
```
## Main

1. Let *current* be optional_number().
2. If *current* is not nothing:
   1. While *current* > 0:
      1. Let *current* be nothing.
SPEC
    expect_rejected "$work/english-loop-narrowing.md" "english-loop-narrowing.md:13:4: error: can't order int | None and int with \`>\`"
}

check_python_tuple_import() {
    cat > "$work/tuples.py" <<'PY'
def note(text: str) -> str:
    print(text)
    return text

def describe(text: str) -> tuple[str, tuple[int, bool], float, int | None]:
    return text, (-9223372036854775808, False), 3.25, None

def empty() -> tuple[()]:
    print("empty evaluated")
    return ()

values = describe("0:café 😀 é")
text, (number_flag), fraction, maybe = values
number, flag = number_flag
print(len(values), text, number, flag, fraction == 3.25, maybe is None)
print(values[1][-1], len(empty()))
left, right = note("left"), note("right")
left, right = right, left
print(left, right, (note("single"),)[0])
PY
    result="$work/tuple-import"
    native import "$work/tuples.py" -o "$result"
    grep -F 'Top-level functions translated: 3 of 3' "$result/import_report.md"
    spec="$result/specs/tuples.md"
    native build "$spec" --target c -o "$result/generated"
    compile_c "$result/generated" py_tuples "$result/program"
    cat > "$result/expected.txt" <<'OUTPUT'
4 0:café 😀 é -9223372036854775808 False True True
empty evaluated
False 0
left
right
single
right left single
OUTPUT
    "$result/program" > "$result/actual.txt"
    diff -u "$result/expected.txt" "$result/actual.txt"

    sed 's/values\[1\]/values[4]/' "$spec" > "$work/tuple-index.md"
    expect_rejected "$work/tuple-index.md" 'tuple index is out of range'
    sed 's/number, flag = number_flag/number, = number_flag/' "$spec" > "$work/tuple-unpack.md"
    expect_rejected "$work/tuple-unpack.md" 'unpacking needs a fixed-size tuple with the same number of items'
}

check_python_error_import() {
    cat > "$work/recovery.py" <<'PYFIX'
def reject(value: int) -> int:
    if value == 1:
        raise ValueError("invalid café: 😀")
    if value == 2:
        raise TypeError("wrong type")
    if value == 3:
        raise FileNotFoundError("missing catalog")
    if value == 4:
        raise OverflowError()
    return value

def choose(value: int) -> int:
    try:
        return reject(value)
    except ValueError:
        return -1
    except (TypeError, ArithmeticError) as problem:
        print("[" + str(problem) + "]")
        return -2

def recover(value: int) -> int:
    try:
        return choose(value)
    except OSError as missing:
        print(str(missing))
        return -3

def recover_(value: int) -> int:
    return value + 1

def retry(value: int) -> int:
    result = 0
    try:
        result = reject(value)
    except ValueError:
        print("handled")
    else:
        print("success")
    return result

def relay(value: int) -> int:
    try:
        return reject(value)
    except ValueError:
        raise

def outer(value: int) -> int:
    try:
        return relay(value)
    except ValueError as text:
        print(str(text))
        return -4

print(recover(0), recover(1), recover(2), recover(3), recover(4), recover_(9))
print(retry(0), retry(1), outer(1), outer(0))
try:
    reject(1)
except ValueError:
    print("main handled")
PYFIX
    result="$work/error-import"
    native import "$work/recovery.py" --bundle -o "$result"
    grep -F 'Top-level functions translated: 7 of 7' "$result/import_report.md"
    grep -F 'Files with translated Main: 1' "$result/import_report.md"
    cmp "$work/recovery.py" "$result/original/recovery.py"
    spec="$result/specs/recovery.md"
    native check "$result/bundle.md"
    native build "$spec" --target c -o "$result/c"
    compile_c "$result/c" py_recovery "$result/program"
    cat > "$result/expected.txt" <<'OUTPUT'
[wrong type]
missing catalog
[]
0 -1 -2 -3 -2 10
success
handled
invalid café: 😀
0 0 -4 0
main handled
OUTPUT
    "$result/program" > "$result/actual.txt"
    diff -u "$result/expected.txt" "$result/actual.txt"

    mixed="$work/recovery-mixed.md"
    sed '/^## Main$/,$d' "$spec" > "$mixed"
    cat >> "$mixed" <<'SPEC'
## Functions

```algodown
def twice(n: int) -> int:
    return n * 2
```

SPEC
    sed -n '/^## Main$/,$p' "$spec" >> "$mixed"
    sed 's/return n \* 2/return reject(n)/' "$mixed" > "$work/recovery-cross-call.md"
    for shader in glsl hlsl; do
        if ! printf '%s\n' $targets | grep -Fxq "$shader"; then continue; fi
        native build "$mixed" --target "$shader" -o "$result/$shader"
        case "$shader" in glsl) extension=glsl ;; hlsl) extension=hlsli ;; esac
        grep -F 'int64_t twice(' "$result/$shader/py_recovery.$extension"
        grep -F 'int64_t recover(' "$result/$shader/py_recovery.c"
        expect_build_rejected "$work/recovery-cross-call.md" "$shader" 'GPU function cannot call host function'
    done

    cat > "$work/other_errors.py" <<'PYFIX'
def inspect(value: int) -> str:
    try:
        raise ValueError("example")
    except ValueError as caught:
        return repr(caught)

def cleanup(ok: bool) -> int:
    try:
        return 1
    finally:
        print(ok)

def rebound(ValueError: int) -> int:
    raise ValueError("example")
PYFIX
    native import "$work/other_errors.py" -o "$work/retained-errors"
    report="$work/retained-errors/import_report.md"
    grep -F 'needs a supported built-in exception' "$report"
    grep -F 'try with finally is unsupported' "$report"
    grep -F 'a caught exception can only be used as str(error) inside its handler' "$report"
}

check_python_integer_import() {
    cat > "$work/words.py" <<'PY'
from example.locale import source_text as text

def label(value, style: str = "plain") -> str:
    import math as numbers
    try:
        if not numbers.isfinite(float(value)):
            return "nonfinite"
        value = int(value)
    except (ValueError, TypeError):
        return str(value)
    if style == "plain":
        choices = (text("x"), text("y"))
    else:
        choices = (text("a"), text("b"))
    if value % 7 in (0, 1):
        return f"{value}{choices[0]}"
    return f"{value}{choices[value % 2]}"

def digits(value) -> str:
    import math
    try:
        if not math.isfinite(float(value)):
            return "nonfinite"
        value = int(value)
    except (TypeError, ValueError):
        return str(value)
    if not 0 <= value < 2:
        return str(value)
    return (text("zero"), text("one"))[value]

def unbounded(value) -> str:
    import math
    try:
        if not math.isfinite(float(value)):
            return "nonfinite"
        value = int(value)
    except (TypeError, ValueError):
        return str(value)
    return ("zero", "one")[value]
PY
    result="$work/integer-import"
    native import "$work/words.py" -o "$work/no-message-binding"
    test ! -e "$work/no-message-binding/specs/words.md"
    native import "$work/words.py" --source-message example.locale.source_text=1 -o "$result"
    grep -F 'Top-level functions adapted for integer inputs: 2' "$result/import_report.md"
    grep -F 'Top-level functions with float and numeric text adapters: 2' "$result/import_report.md"
    grep -F 'adapted `label` as `label_int(value: int, style: str = "plain")`' "$result/import_report.md"
    grep -F 'retained `unbounded`:' "$result/import_report.md"
    cmp "$work/words.py" "$result/original/words.py"
    spec="$work/words.md"
    sed '/^## Main$/,$d' "$result/specs/words.md" > "$spec"
    cat >> "$spec" <<'ALGODOWN'
## Main

```algodown
print(label_int(-1), label_int(8, "other"), label_int(3, "other"))
print(digits_int(-1), digits_int(0), digits_int(1), digits_int(2))
print(digits_float(1.875, ""), digits_float(-1.5, ""))
print(digits_text("١", ""), digits_text("1.0", ""), digits_text("-Infinity", ""))
infinity = 1.0e308 * 2.0
print(digits_float(infinity, ""), digits_float(-infinity, ""), digits_float(infinity - infinity, ""))
print(utf8_byte("é", 0), utf8_byte("é", 1), utf8_byte("é", -1), utf8_byte("", 0))
```
ALGODOWN
    native build "$spec" --target c -o "$result/c"
    compile_c "$result/c" py_words "$result/program"
    printf '%s\n' '-1y 8a 3b' '-1 zero one 2' 'one -1' 'one 1.0 nonfinite' \
        'nonfinite nonfinite nonfinite' '195 169 -1 -1' > "$result/expected.txt"
    "$result/program" > "$result/actual.txt"
    diff -u "$result/expected.txt" "$result/actual.txt"
}

expect_build_rejected() {
    if native build "$1" --target "$2" -o "$work/rejected" > "$work/log" 2>&1; then
        printf 'Expected the %s generator to reject %s\n' "$2" "$1" >&2
        exit 1
    fi
    # A backend reports the line alone, as the reference does; a scalar generator adds column 1.
    grep -F -e "$3" -e "$(printf '%s' "$3" | sed 's/^\([^:]*:[0-9]*\):1:/\1:/')" "$work/log"
}

# A program the GPU targets reject: their functions take and return numbers only, and can't recurse.
check_gpu_diagnostics() {
    cat > "$work/gpu_recursion.md" <<'SPEC'
---
project: gpu_recursion
---
## Functions
```algodown
def down(n: int) -> int:
    if n <= 0:
        return 0
    return up(n - 1)

def up(n: int) -> int:
    return down(n)
```
## Main
```algodown
print(down(3))
```
SPEC
    cat > "$work/gpu_float.md" <<'SPEC'
---
project: gpu_float
---
## Functions
```algodown
def half(x: float) -> float:
    return x // 2.0
```
## Main
```algodown
print(half(7.0))
```
SPEC
    cat > "$work/gpu_host_call.md" <<'SPEC'
---
project: gpu_host_call
---
## Host Functions
```algodown
def host_step(n: int) -> int:
    return n + 1
```
## Functions
```algodown
def device_step(n: int) -> int:
    return host_step(n)
```
## Main
```algodown
print(device_step(7))
```
SPEC
    cat > "$work/gpu_io.md" <<'SPEC'
---
project: gpu_io
---
## Functions

### file status

Gives a whole number.

1. If the file "status.txt" exists, return 1.
2. Return 0.

## Main

1. Print file status().
SPEC
    for target in glsl hlsl; do
        expect_build_rejected "$work/gpu_recursion.md" "$target" \
            'gpu_recursion.md:6:1: error: `down` calls itself (through down -> up -> down); GPUs have no recursion'
        grep -F '  hint: write it as a loop' "$work/log"
        expect_build_rejected "$work/gpu_float.md" "$target" \
            'gpu_float.md:7:1: error: `//` of floats has no exact equivalent for doubles in GLSL and HLSL'
        expect_build_rejected "$work/gpu_host_call.md" "$target" 'GPU function cannot call host function `host_step`'
        case "$target" in glsl) shader=GLSL ;; hlsl) shader=HLSL ;; esac
        expect_build_rejected "$work/gpu_io.md" "$target" \
            "gpu_io.md:10:1: error: \`file_exists()\` isn't available in $shader functions"
    done

    # A rejected build keeps what an earlier build wrote to the same directory.
    native build "$root/algodown/tests/gpu.md" --target glsl -o "$work/kept"
    grep -F 'twice(' "$work/kept/gpu.glsl"
    if grep -F 'describe_twice' "$work/kept/gpu.glsl"; then
        echo 'A host function was exported to the shader' >&2
        exit 1
    fi
    cp "$work/kept/gpu.glsl" "$work/gpu-before.glsl"
    if native build "$work/gpu_recursion.md" --target glsl -o "$work/kept" > "$work/log" 2>&1; then
        echo "Expected the GLSL generator to reject recursion" >&2
        exit 1
    fi
    cmp "$work/kept/gpu.glsl" "$work/gpu-before.glsl"
    test "$(ls -A "$work/kept" | wc -l | tr -d ' ')" = 3
}

check_external_pack() {
    external="$work/external packs"
    mkdir "$external"
    cat > "$work/textdemo.c" <<'TEXT_PACK'
#include "generator.h"
#include <string.h>

static bool emit(const MdProgram *program, const MdOutput *output) {
    if (program->main.past - program->main.first != 1) return false;
    const MdStatement *statement = &program->statements[program->main.first];
    if (statement->kind != MD_PRINT || statement->value.first_argument == SIZE_MAX) return false;
    const MdArgument *argument = &program->arguments[statement->value.first_argument];
    const MdExpr *expr = &program->expressions[argument->expression];
    if (argument->next != SIZE_MAX || expr->kind != MD_STRING) return false;
    return output->write(output->context, expr->value.text, strlen(expr->value.text)) &&
        output->write(output->context, "\n", 1);
}

ALGODOWN_GENERATOR_EXPORT const MdGenerator *ALGODOWN_GENERATOR_SYMBOL(void) {
    static const MdGenerator pack = {ALGODOWN_GENERATOR_ABI, "textdemo", ".txt", emit, false, false};
    return &pack;
}
TEXT_PACK
    "$cc" -std=c11 -pedantic -Wall -Wextra -Werror -fPIC -shared \
        -I "$root/algodown/core" "$work/textdemo.c" -o "$external/algodown-textdemo.so"
    cp "$external/algodown-textdemo.so" "$external/algodown-c.so"
    awk '1; NR == 2 { print "language: textdemo" }' \
        "$root/docs/examples/01_hello_world.md" > "$work/external.md"
    PATH="$work/no-tools" ALGODOWN_PACK_DIR= ALGODOWN_EXTERNAL_PACK_DIR="$external" \
        "$compiler" targets > "$work/list"
    grep -F 'textdemo     external pack present' "$work/list"
    PATH="$work/no-tools" ALGODOWN_PACK_DIR= ALGODOWN_EXTERNAL_PACK_DIR="$external" \
        "$compiler" check "$work/external.md"
    PATH="$work/no-tools" ALGODOWN_PACK_DIR= ALGODOWN_EXTERNAL_PACK_DIR="$external" \
        "$compiler" build "$work/external.md" -o "$work/text-output"
    printf 'Hello, world!\n' > "$work/hello.txt"
    diff -u "$work/hello.txt" "$work/text-output/hello_world.txt"

    if PATH="$work/no-tools" ALGODOWN_PACK_DIR= ALGODOWN_EXTERNAL_PACK_DIR="$external" \
        "$compiler" build "$work/external.md" --target c -o "$work/shadowed" > "$work/log" 2>&1; then
        echo "Expected the external pack directory to respect reserved target names" >&2
        exit 1
    fi
    grep -F "error: generator 'c' is not installed" "$work/log"
    test ! -e "$work/shadowed"

    if PATH="$work/no-tools" ALGODOWN_PACK_DIR= ALGODOWN_EXTERNAL_PACK_DIR="$external" \
        "$compiler" build "$root/algodown/tests/floats.md" --target textdemo -o "$work/unsupported" > "$work/log" 2>&1; then
        echo "Expected the demo generator to reject float" >&2
        exit 1
    fi
    grep -F "error: native generator 'textdemo' does not yet support float" "$work/log"
    test ! -e "$work/unsupported"
}

if [ "$mode" != run ]; then
    if [ -n "${ALGODOWN_TEST_INSTALL:-}" ]; then
        compiler=$ALGODOWN_TEST_INSTALL/algodown
        packs=$ALGODOWN_TEST_INSTALL/packs
    else
        sh "$root/algodown/build.sh" compiler "$work"
        sh "$root/algodown/build.sh" generators "$packs" $targets
    fi
    if [ "$require_all" = yes ]; then
        native targets --require-installed
    fi

    mkdir -p "$artifacts"
    generate "$root/docs/examples/01_hello_world.md"
    generate "$root/algodown/tests/scalars.md"
    generate "$root/algodown/tests/scalars_english.md"
    generate_cpu "$root/algodown/tests/flow.md" 23
    generate "$root/algodown/tests/flow_english.md"
    generate "$root/algodown/tests/text.md"
    generate "$root/algodown/tests/scalar_stops.md" "$(cpu_targets)"
    generate_cpu "$root/algodown/tests/constants.md" 16
    generate_cpu "$root/algodown/tests/floats.md" 15
    generate_cpu "$root/algodown/conformance/basics.md" 30
    # The rest of the conformance fixtures use text, classes or natives: CPU targets only. Beyond the scalar
    # subset, asm writes its assembly through the C compiler, so it alone sees one on PATH.
    mkdir -p "$work/c-tools"
    ln -sf "$(command -v "$cc")" "$work/c-tools/cc"
    for fixture in "$root"/algodown/conformance/*.md; do
        case "$fixture" in */basics.md) continue ;; esac
        generate "$fixture" "$(cpu_targets | tr ' ' '\n' | grep -Fxv asm | tr '\n' ' ')"
        if printf '%s\n' $targets | grep -Fqx asm; then
            fixture_project=$(sed -n 's/^project:[[:space:]]*//p' "$fixture" | head -n 1)
            PATH="$work/c-tools" ALGODOWN_PACK_DIR="$packs" "$compiler" build "$fixture" --profile exact --target asm \
                -o "$artifacts/asm/$fixture_project"
        fi
    done
    generate "$root/algodown/tests/gpu.md"
    generate "$root/algodown/tests/parallel.md" "c cpp"
    if printf '%s\n' $targets | grep -Fxq python; then generate "$root/algodown/tests/python_versions.md" python; fi
    check_output_paths
    check_diagnostics
    check_python_import
    check_python_lookup_import
    check_python_callback_import
    check_python_optional_import
    check_python_tuple_import
    check_python_error_import
    check_python_integer_import
    if printf '%s\n' $targets | grep -Fxq glsl && printf '%s\n' $targets | grep -Fxq hlsl; then
        check_gpu_diagnostics
    fi
    check_external_pack
    ALGODOWN_COMPILER="$compiler" sh "$root/algodown/tests/grammar.sh"
    ALGODOWN_COMPILER="$compiler" ALGODOWN_PACK_DIR="$packs" sh "$root/algodown/tests/interface.sh"
    ALGODOWN_COMPILER="$compiler" ALGODOWN_PACK_DIR="$packs" sh "$root/algodown/tests/source-mapping.sh"
    ALGODOWN_COMPILER="$compiler" ALGODOWN_PACK_DIR="$packs" sh "$root/algodown/tests/library.sh"
    printf 'Native emission and diagnostic checks passed.\n'
fi

missing_tool() {
    printf 'Missing execution tool for %s: %s\n' "$target" "$*" >&2
    printf '  hint: install it (docs/targets.md lists the version each target needs), or run this script\n' >&2
    printf '        without target names and without --require-all to skip the targets that are not installed\n' >&2
    exit 1
}

# tool NAME...: the first NAME on PATH (a compiler beside an interpreter the target already found).
tool() {
    for candidate in "$@"; do
        if command -v "$candidate"; then return 0; fi
    done
    missing_tool "$@"
}

# A program a backend wrote, with its runtime beside it: built and run in its folder with the commands the
# pack gives `algodown run`. `set -e` is off in here, so the program built before this one goes first: a build that
# fails then leaves nothing to run, instead of the last target's program with the right output.
run_backend() {
    rm -f "$work/program" "$work/program.jar"
    case "$target" in
        c|glsl|hlsl)
            if [ "$target" = glsl ]; then
                "$test_glslang" -V "$name.comp" -o "$work/shader.spv" > "$work/log" 2>&1 || { cat "$work/log" >&2; exit 1; }
            elif [ "$target" = hlsl ] && [ -n "$test_dxc" ]; then
                "$test_dxc" -T cs_6_0 -E main "$name.hlsl" -Fo "$work/shader.dxil" > "$work/log" 2>&1 ||
                    { cat "$work/log" >&2; exit 1; }
            elif [ "$target" = hlsl ]; then
                "$test_glslang" -D -Dint64_t=int -V -S comp -e main "$name.hlsl" -o "$work/shader.spv" \
                    > "$work/log" 2>&1 || { cat "$work/log" >&2; exit 1; }
            fi
            "$cc" -std=c11 -O1 -w -fwrapv -ffp-contract=off $sanitize_flags "$name.c" mdc.c -lm -o "$work/program"
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
        cpp)
            "$cxx" -std=c++20 -O1 -w -ffp-contract=off $sanitize_flags "$name.cpp" -o "$work/program"
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
        asm)
            natives=
            if [ -e natives.s ]; then natives=natives.s; fi
            "$cc" "$name.s" mdc.s $natives -lm -o "$work/program"
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
        bash) PATH="$work/bash-tools" BASH_ENV= "$test_bash" "$name.sh" "$@" ;;
        python) PYTHONIOENCODING=utf-8 "$test_python" "$name.py" "$@" ;;
        javascript) "$test_node" "$name.js" "$@" ;;
        typescript) "$test_node" --no-warnings "$name.ts" "$@" ;;
        go)
            GOFLAGS=-mod=mod "$test_go" build -o "$work/program" .
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
        rust)
            "$test_rust" --edition 2021 -O -A warnings main.rs -o "$work/program"
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
        ruby) PATH="$work/ruby-tools" "$test_ruby" "$name.rb" "$@" ;;
        lua) PATH="$work/no-tools" "$test_lua" "$name.lua" "$@" ;;
        java)
            rm -rf "$work/classes"
            # Use the javac beside the java that passed `need`, so a keg-only JDK doesn't pair with a stub.
            javac=$(dirname "$test_java")/javac
            if [ ! -x "$javac" ]; then javac=$(tool javac); fi
            "$javac" -nowarn -d "$work/classes" ./*.java
            "$test_java" -cp "$work/classes" Main "$@"
            ;;
        csharp)
            DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 \
                "$test_dotnet" build "$name.csproj" -c Release -o "$work/csharp-bin" --nologo -v q > "$work/log" 2>&1 ||
                { cat "$work/log" >&2; exit 1; }
            DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 "$test_dotnet" "$work/csharp-bin/$name.dll" "$@"
            ;;
        kotlin)
            "$test_kotlinc" -nowarn -include-runtime -d "$work/program.jar" ./*.kt 2> "$work/log" ||
                { cat "$work/log" >&2; exit 1; }
            "$test_java" -jar "$work/program.jar" "$@"
            ;;
        swift)
            "$test_swiftc" -O -o "$work/program" ./*.swift
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
        scala)
            "$test_scalac" -nowarn -d "$work/program.jar" ./*.scala
            "$test_scala" run --server=false -q -cp "$work/program.jar" --main-class Main -- "$@"
            ;;
        dart) "$test_dart" run main.dart "$@" ;;
        objc)
            if [ "$(uname -s)" = Darwin ]; then
                "$cc" -O1 -w -fwrapv -ffp-contract=off main.m mdc.m -fobjc-arc -framework Foundation -lm \
                    -o "$work/program"
            else
                "$test_objc_clang" $("$test_gnustep" --objc-flags) -idirafter "$("$cc" -print-file-name=include)" \
                    -w -ffp-contract=off main.m mdc.m $("$test_gnustep" --base-libs) -lm -o "$work/program"
            fi
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
        php) "$test_php" -d display_errors=stderr "$name.php" "$@" ;;
        perl) PATH="$work/no-tools" "$test_perl" "$name.pl" "$@" ;;
        julia) "$test_julia" --startup-file=no "$name.jl" "$@" ;;
        powershell) "$test_pwsh" -NoLogo -NoProfile -NonInteractive -File "$name.ps1" "$@" ;;
        zig)
            "$test_zig" build-exe main.zig -lc -O ReleaseSafe -femit-bin="$work/program"
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
        r) "$test_rscript" --vanilla "$name.R" "$@" ;;
        matlab) "$test_octave" --no-gui --quiet --norc main.m "$@" 2> "$work/log" || { cat "$work/log" >&2; exit 1; } ;;
        gdscript)
            # Godot treats the working folder as the project and may write there: give it a scratch one.
            rm -rf "$work/godot" && cp -R . "$work/godot"
            (cd "$work/godot" && "$test_godot" --headless --no-header --script main.gd -- "$@")
            ;;
        mojo)
            if [ -n "${MODULAR_HOME:-$mojo_home}" ]; then
                MODULAR_HOME=${MODULAR_HOME:-$mojo_home} \
                    "$test_mojo" build --disable-warnings --fp-mode contract=off -I . main.mojo -o "$work/program"
            else
                "$test_mojo" build --disable-warnings --fp-mode contract=off -I . main.mojo -o "$work/program"
            fi
            PATH="$work/no-tools" "$work/program" "$@"
            ;;
    esac
}

expect_output() {
    name=$1
    expected=$2
    for target in ${3:-$targets}; do
        program=$artifacts/$target/$name
        layout=generator
        # Python and PowerShell embed their runtime in the program, so they have no separate mdc.* file.
        case "$target $name" in
            *' scalar_stops') ;;
            'python '*|'powershell '*) layout=backend ;;
        esac
        for runtime in "$program"/mdc* "$program"/Mdc*; do
            if [ -e "$runtime" ]; then layout=backend; fi
        done
        if [ "$layout" = backend ]; then
            # Beside the expected output: NAME.in is fed to standard input, the lines of NAME.args are the
            # program's arguments, and NAME.err is the error line a program that stops with status 1 prints.
            stem=${expected%.txt}
            input=/dev/null
            if [ -e "$stem.in" ]; then input=$stem.in; fi
            set --
            if [ -e "$stem.args" ]; then
                while IFS= read -r argument || [ -n "$argument" ]; do set -- "$@" "$argument"; done < "$stem.args"
            fi
            status=0
            (cd "$program" && run_backend "$@") < "$input" > "$work/actual" 2> "$work/stderr" || status=$?
            if ! diff -u "$expected" "$work/actual"; then
                cat "$work/stderr" >&2
                printf 'Output differs for %s on %s\n' "$name" "$target" >&2
                exit 1
            fi
            if [ -e "$stem.err" ]; then
                # Godot stops immediately with OS.kill on a fatal runtime error (SIGKILL on Unix).
                expected_status=1
                if [ "$target" = gdscript ]; then expected_status=137; fi
                if [ "$status" != "$expected_status" ] || ! grep -qxF -- "$(cat "$stem.err")" "$work/stderr"; then
                    cat "$work/stderr" >&2
                    printf '%s on %s should stop with status %s and: %s\n' "$name" "$target" "$expected_status" "$(cat "$stem.err")" >&2
                    exit 1
                fi
            elif [ "$status" != 0 ]; then
                cat "$work/stderr" >&2
                printf '%s on %s stopped with status %s\n' "$name" "$target" "$status" >&2
                exit 1
            fi
            continue
        fi
        if [ "$name" = scalar_stops ]; then
            # In a subshell: run_scalar may exit, which would end this script with its message in that file.
            status=0
            (run_scalar) 2> "$work/stderr" || status=$?
            first=$(grep -v '^[[:space:]]*$' "$work/stderr" | head -n 1) || :
            case "$status $first" in
                0' '*) ;;
                *' error: '*' by zero') if diff -u "$expected" "$work/actual"; then continue; fi ;;
            esac
            cat "$work/stderr" >&2
            printf '%s on %s should stop with one line, error: ... by zero, not status %s\n' "$name" "$target" "$status" >&2
            exit 1
        fi
        running="$name on $target"
        run_scalar
        running=
        if ! diff -u "$expected" "$work/actual"; then
            printf 'Output differs for %s on %s\n' "$name" "$target" >&2
            exit 1
        fi
    done
}

# A program a scalar generator wrote: one file (and a shader beside it on the GPU targets). Uses expect_output's
# program, name and target.
run_scalar() {
    rm -f "$work/program" "$work/program.jar"
    case "$target" in
        c)
            "$cc" -std=c11 -pedantic -Wall -Wextra -Werror -ffp-contract=off $sanitize_flags \
                ${openmp_flag:+"$openmp_flag"} \
                "$program/$name.c" -lm -o "$work/program"
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        cpp)
            "$cxx" -std=c++20 -pedantic -Wall -Wextra -Werror -ffp-contract=off $sanitize_flags \
                ${openmp_flag:+"$openmp_flag"} \
                "$program/$name.cpp" -lm -o "$work/program"
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        bash)
            bash_tools=$work/no-tools
            case "$name" in floats|basics|gpu) bash_tools=$work/bash-tools ;; esac
            PATH="$bash_tools" BASH_ENV= "$test_bash" "$program/$name.sh" > "$work/actual"
            ;;
        python)
            PYTHONIOENCODING=utf-8 "$test_python" "$program/$name.py" > "$work/actual"
            ;;
        javascript) "$test_node" "$program/$name.js" > "$work/actual" ;;
        typescript) "$test_node" "$program/$name.ts" > "$work/actual" ;;
        go)
            "$test_go" build -o "$work/program" "$program/$name.go"
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        rust)
            "$test_rust" --edition=2021 -D warnings "$program/$name.rs" -o "$work/program"
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        ruby) PATH="$work/ruby-tools" "$test_ruby" --disable-gems "$program/$name.rb" > "$work/actual" ;;
        lua) PATH="$work/no-tools" "$test_lua" "$program/$name.lua" > "$work/actual" ;;
        java) "$test_java" "$program/$name.java" > "$work/actual" ;;
        csharp)
            # A project per program, so any .NET SDK from 8 on builds it.
            rm -rf "$work/csharp" && mkdir "$work/csharp"
            cp "$program/$name.cs" "$work/csharp/"
            printf '%s\n' '<Project Sdk="Microsoft.NET.Sdk">' '  <PropertyGroup>' \
                '    <OutputType>Exe</OutputType>' "    <TargetFramework>net$dotnet_major.0</TargetFramework>" \
                '    <Nullable>enable</Nullable>' '    <TreatWarningsAsErrors>true</TreatWarningsAsErrors>' \
                '  </PropertyGroup>' '</Project>' > "$work/csharp/program.csproj"
            DOTNET_CLI_TELEMETRY_OPTOUT=1 DOTNET_NOLOGO=1 \
                "$test_dotnet" run --project "$work/csharp/program.csproj" > "$work/actual"
            ;;
        kotlin)
            "$test_kotlinc" -nowarn "$program/$name.kt" -include-runtime -d "$work/program.jar" 2> "$work/log" ||
                { cat "$work/log" >&2; exit 1; }
            "$test_java" -jar "$work/program.jar" > "$work/actual"
            ;;
        swift)
            "$test_swiftc" -O "$program/$name.swift" -o "$work/program"
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        scala) "$test_scala" run --server=false -q "$program/$name.scala" > "$work/actual" ;;
        dart) "$test_dart" run "$program/$name.dart" > "$work/actual" ;;
        objc)
            if [ "$(uname -s)" = Darwin ]; then
                "$cc" -fobjc-arc -framework Foundation -Wall -Wextra -Werror -ffp-contract=off \
                    "$program/$name.m" -o "$work/program"
            else
                # Clang with GNUstep: GCC has no @autoreleasepool, which clang lowers to NSAutoreleasePool
                # for GNUstep's runtime. Distributions keep that runtime's headers in GCC's own include
                # directory, searched last. The generated code doesn't need ARC.
                "$test_objc_clang" $("$test_gnustep" --objc-flags) -idirafter "$("$cc" -print-file-name=include)" \
                    -ffp-contract=off "$program/$name.m" \
                    $("$test_gnustep" --base-libs) -lm -o "$work/program"
            fi
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        php) "$test_php" "$program/$name.php" > "$work/actual" ;;
        perl) PATH="$work/no-tools" "$test_perl" "$program/$name.pl" > "$work/actual" ;;
        julia) "$test_julia" --startup-file=no "$program/$name.jl" > "$work/actual" ;;
        powershell)
            "$test_pwsh" -NoLogo -NoProfile -NonInteractive -File "$program/$name.ps1" > "$work/actual"
            ;;
        zig)
            (cd "$work" && "$test_zig" build-exe "$program/$name.zig" -lc -femit-bin="$work/program")
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        r) "$test_rscript" --vanilla "$program/$name.R" > "$work/actual" ;;
        matlab)
            (cd "$program" && "$test_octave" --no-gui --quiet --norc --eval "$name") > "$work/actual" \
                2> "$work/log" || { cat "$work/log" >&2; exit 1; }
            ;;
        gdscript)
            # Godot treats the working folder as the project and may write there: give it a scratch one.
            rm -rf "$work/godot" && mkdir "$work/godot"
            cp "$program/$name.gd" "$work/godot/"
            (cd "$work/godot" && "$test_godot" --headless --no-header --script "$name.gd") > "$work/actual"
            ;;
        glsl|hlsl)
            # The shader is checked by its compiler; `## Main` runs on the CPU in the C program beside it.
            if [ "$target" = glsl ]; then
                (cd "$program" && "$test_glslang" -V "$name.comp" -o "$work/shader.spv") > "$work/log" 2>&1 ||
                    { cat "$work/log" >&2; exit 1; }
            elif [ -n "$test_dxc" ]; then
                # The check shader type-checks the library; compiling the library itself, every function
                # exported, generates and validates DXIL for each function.
                (cd "$program" && "$test_dxc" -T cs_6_0 -E main "$name.hlsl" -Fo "$work/shader.dxil" &&
                    "$test_dxc" -T lib_6_3 -default-linkage external "$name.hlsli" -Fo "$work/library.dxil") \
                    > "$work/log" 2>&1 || { cat "$work/log" >&2; exit 1; }
            else
                # glslang's HLSL reader has no 64-bit ints: this checks syntax and types, not widths.
                (cd "$program" && "$test_glslang" -D -Dint64_t=int -Duint64_t=uint -V -S comp -e main \
                    "$name.hlsl" -o "$work/shader.spv") > "$work/log" 2>&1 || { cat "$work/log" >&2; exit 1; }
            fi
            "$cc" -std=c11 -pedantic -Wall -Wextra -Werror -ffp-contract=off $sanitize_flags \
                "$program/$name.c" -lm -o "$work/program"
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        asm)
            # The generator writes assembly for the machine it was built on; the C toolchain assembles it.
            "$cc" "$program/$name.s" -lm -o "$work/program"
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
        mojo)
            if [ -n "${MODULAR_HOME:-$mojo_home}" ]; then
                MODULAR_HOME=${MODULAR_HOME:-$mojo_home} \
                    "$test_mojo" build --disable-warnings "$program/$name.mojo" -o "$work/program"
            else
                "$test_mojo" build --disable-warnings "$program/$name.mojo" -o "$work/program"
            fi
            PATH="$work/no-tools" "$work/program" > "$work/actual"
            ;;
    esac
}

find_tool() {
    for tool in "$@"; do
        if command -v "$tool"; then return 0; fi
    done
    missing_tool "$@"
}

# C must have its compiler. The others run where their toolchain is installed and are skipped otherwise, unless
# they were named on the command line or --require-all was given.
strict=$require_all
if [ "$mode" = run ] && [ "$#" -gt 0 ]; then strict=yes; fi

# need VARIABLE TOOL...: sets VARIABLE to the first TOOL found. When none is, a strict run stops
# and any other run skips the target (status 1).
need() {
    variable=$1
    shift
    for tool in "$@"; do
        if found=$(command -v "$tool"); then
            # macOS ships /usr/bin/java as a stub that exits with "Unable to locate a Java Runtime" when no
            # JDK is installed; a java that can't print its version counts as missing.
            case $tool in
                java|*/java) "$found" -version > /dev/null 2>&1 || continue ;;
            esac
            eval "$variable=\$found"
            return 0
        fi
    done
    if [ "$strict" = no ]; then skip; return 1; fi
    missing_tool "$@"
}

skip() {
    skipped="$skipped $target"
    run_targets=$(printf '%s\n' $run_targets | grep -Fxv -- "$target" | tr '\n' ' ')
}

if [ "$mode" != emit ]; then
    skipped=
    run_targets=$targets
    for target in $targets; do
        case "$target" in
            c) cc=$(find_tool "$cc") ;;
            cpp) need cxx "$cxx" || : ;;
            bash)
                if need test_bash "${ALGODOWN_TEST_BASH:-bash}"; then
                    test_awk=$(find_tool "${ALGODOWN_TEST_AWK:-awk}")
                    mkdir -p "$work/bash-tools"
                    ln -sf "$test_awk" "$work/bash-tools/awk"
                fi
                ;;
            python) need test_python "${PYTHON:-python3}" || : ;;
            javascript|typescript) need test_node "${ALGODOWN_TEST_NODE:-node}" || : ;;
            go) need test_go "${ALGODOWN_TEST_GO:-go}" || : ;;
            rust) need test_rust "${ALGODOWN_TEST_RUSTC:-rustc}" || : ;;
            ruby)
                if need test_ruby "${ALGODOWN_TEST_RUBY:-ruby}"; then
                    # The Ruby of macOS runs uname when it starts.
                    mkdir -p "$work/ruby-tools"
                    ln -sf "$(find_tool uname)" "$work/ruby-tools/uname"
                fi
                ;;
            lua)
                if [ -n "${ALGODOWN_TEST_LUA:-}" ]; then
                    need test_lua "$ALGODOWN_TEST_LUA" || :
                else
                    need test_lua lua5.4 lua5.5 lua || :
                fi
                ;;
            java) need test_java "${ALGODOWN_TEST_JAVA:-java}" || : ;;
            csharp)
                if need test_dotnet "${ALGODOWN_TEST_DOTNET:-dotnet}"; then
                    dotnet_major=$("$test_dotnet" --version | cut -d. -f1)
                fi
                ;;
            kotlin)
                if need test_kotlinc "${ALGODOWN_TEST_KOTLINC:-kotlinc}"; then
                    need test_java "${ALGODOWN_TEST_JAVA:-java}" || :
                fi
                ;;
            swift) need test_swiftc "${ALGODOWN_TEST_SWIFTC:-swiftc}" || : ;;
            scala)
                # The two tools `algodown run` uses. Scala CLI alone has no scalac.
                if need test_scalac "${ALGODOWN_TEST_SCALAC:-scalac}"; then
                    need test_scala "${ALGODOWN_TEST_SCALA:-scala}" || :
                fi
                ;;
            dart) need test_dart "${ALGODOWN_TEST_DART:-dart}" || : ;;
            objc)
                if [ "$(uname -s)" = Darwin ]; then
                    cc=$(find_tool "$cc")
                elif need test_gnustep gnustep-config; then
                    need test_objc_clang "${ALGODOWN_TEST_OBJC_CLANG:-clang}" || :
                fi
                ;;
            php) need test_php "${ALGODOWN_TEST_PHP:-php}" || : ;;
            perl) need test_perl "${ALGODOWN_TEST_PERL:-perl}" || : ;;
            julia) need test_julia "${ALGODOWN_TEST_JULIA:-julia}" || : ;;
            powershell) need test_pwsh "${ALGODOWN_TEST_PWSH:-pwsh}" || : ;;
            zig) need test_zig "${ALGODOWN_TEST_ZIG:-zig}" || : ;;
            r) need test_rscript "${ALGODOWN_TEST_RSCRIPT:-Rscript}" || : ;;
            matlab) need test_octave "${ALGODOWN_TEST_OCTAVE:-octave-cli}" octave || : ;;
            gdscript) need test_godot "${ALGODOWN_TEST_GODOT:-godot}" || : ;;
            glsl)
                if need test_glslang "${ALGODOWN_TEST_GLSLANG:-glslangValidator}"; then cc=$(find_tool "$cc"); fi
                ;;
            hlsl)
                test_dxc=$(command -v "${ALGODOWN_TEST_DXC:-dxc}" || :)
                if [ -n "$test_dxc" ] || need test_glslang "${ALGODOWN_TEST_GLSLANG:-glslangValidator}"; then
                    cc=$(find_tool "$cc")
                fi
                ;;
            asm) cc=$(find_tool "$cc") ;;
            mojo)
                if need test_mojo "${ALGODOWN_TEST_MOJO:-mojo}"; then
                    # A pixi or conda install finds its standard library through MODULAR_HOME.
                    mojo_home=$(dirname -- "$(dirname -- "$test_mojo")")/share/max
                    if [ ! -d "$mojo_home" ]; then mojo_home=; fi
                fi
                ;;
        esac
    done
    targets=$run_targets
    if [ -n "$skipped" ]; then
        printf 'Skipped (toolchain not installed):%s\n' "$skipped"
    fi
    printf 'Hello, world!\n' > "$work/hello.txt"
    expect_output hello_world "$work/hello.txt"
    expect_output scalars "$root/algodown/tests/scalars.txt"
    expect_output scalars_english "$root/algodown/tests/scalars.txt"
    expect_output flow_english "$root/algodown/tests/flow_english.txt"
    expect_output text "$root/algodown/tests/text.txt"
    expect_output gpu "$root/algodown/tests/gpu.txt"
    cpu=$(cpu_targets)
    if [ -n "$cpu" ]; then
        expect_output scalar_stops "$root/algodown/tests/scalar_stops.txt" "$cpu"
        expect_output flow "$root/algodown/tests/flow.txt" "$cpu"
        expect_output constants "$root/algodown/tests/constants.txt" "$cpu"
        expect_output floats "$root/algodown/tests/floats.txt" "$cpu"
        expect_output basics "$root/algodown/conformance/basics.txt" "$cpu"
        for fixture in "$root"/algodown/conformance/*.md; do
            case "$fixture" in */basics.md) continue ;; esac
            fixture_name=$(sed -n 's/^project:[[:space:]]*//p' "$fixture" | head -n 1)
            expect_output "$fixture_name" "${fixture%.md}.txt" "$cpu"
        done
    fi
    for target in $targets; do
        case "$target" in
            c|cpp) expect_output parallel "$root/algodown/tests/parallel.txt" "$target" ;;
            bash)
                "$test_bash" "$root/algodown/tests/bash-runtime.sh"
                # The Bash of the system may need another module of the runtime than the one on PATH.
                if [ -x /bin/bash ] && [ "$test_bash" != /bin/bash ]; then
                    /bin/bash "$root/algodown/tests/bash-runtime.sh"
                fi
                ;;
            python) expect_output python_versions "$root/algodown/tests/python_versions.txt" python ;;
        esac
    done
    # Each language with version modules picks the right ones. Three at a time: each builds its own pack.
    set --
    for target in $targets; do
        case "$target" in
            python) set -- "$@" "$target" "$test_python" ;;
            bash) set -- "$@" "$target" "$test_bash" ;;
            ruby) set -- "$@" "$target" "$test_ruby" ;;
            lua) set -- "$@" "$target" "$test_lua" ;;
            perl) set -- "$@" "$target" "$test_perl" ;;
            go) set -- "$@" "$target" "$test_go" ;;
        esac
    done
    if [ "$#" -gt 0 ]; then
        printf '%s\0' "$@" | xargs -0 -n 2 -P 3 sh "$root/algodown/tests/version-modules.sh"
    fi
    printf 'Native target execution checks passed.\n'
fi

# Source 0.2: documents that must be accepted or rejected, test runs, and libraries. The script is in Python.
if [ "$mode" = all ]; then
    set --
    for target in $run_targets; do
        case "$target" in c|python|javascript) set -- "$@" "$target" ;; esac
    done
    if v02_python=$(command -v "${PYTHON:-python3}"); then
        ALGODOWN_COMPILER="$compiler" ALGODOWN_PACK_DIR="$packs" "$v02_python" -B "$root/algodown/tests/v02.py" "$@"
    elif [ "$require_all" = yes ]; then
        target='the source 0.2 checks'
        missing_tool "${PYTHON:-python3}"
    else
        printf 'Skipped the source 0.2 checks: they need Python 3.\n'
    fi
fi

# The inputs that once crashed a parser under the fuzzer (algodown/tests/parser/regressions), run once each with
# the C compiler alone, so a fixed crash stays fixed.
sh "$root/algodown/tests/fuzz/parsers.sh" --replay
