#!/bin/sh
set -eu

usage() {
    printf '%s\n' 'Usage: sh algodown/build.sh compiler DIRECTORY' \
        '       sh algodown/build.sh generators DIRECTORY TARGET [TARGET ...]' \
        '       sh algodown/build.sh headers DIRECTORY' \
        '       sh algodown/build.sh targets' >&2
    exit 2
}

root=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
if [ "$#" -eq 1 ] && [ "$1" = targets ]; then
    cat "$root/built-targets.txt"
    exit 0
fi
if [ "$#" -lt 2 ]; then usage; fi
component=$1
destination=$2
shift 2
case "$destination" in /*) ;; *) destination=$PWD/$destination ;; esac
cc=${CC:-cc}
# MDCODE_SANITIZE=address,undefined (any -fsanitize= list) builds the compiler and packs instrumented, with
# debug info, and stops at the first report.
sanitize_flags=
if [ -n "${MDCODE_SANITIZE:-}" ]; then
    sanitize_flags="-fsanitize=$MDCODE_SANITIZE -fno-sanitize-recover=all -fno-omit-frame-pointer -g -O1"
fi

case "$component" in
    compiler | headers)
        if [ "$#" -ne 0 ]; then usage; fi
        ;;
    generators)
        if [ "$#" -eq 0 ]; then usage; fi
        for target in "$@"; do
            if ! grep -Fxq -- "$target" "$root/built-targets.txt"; then
                printf 'error: no native generator source for %s\n' "$target" >&2
                exit 1
            fi
        done
        ;;
    *) usage ;;
esac

mkdir -p "$destination"
temporary=
runtime=
trap 'if [ -n "$temporary" ]; then unlink "$temporary"; fi
      if [ -n "$runtime" ]; then
          if [ -e "$runtime/embed" ]; then unlink "$runtime/embed"; fi
          if [ -e "$runtime/source.h" ]; then unlink "$runtime/source.h"; fi
          if [ -e "$runtime/tensor_source.h" ]; then unlink "$runtime/tensor_source.h"; fi
          if [ -e "$runtime/value_source.h" ]; then unlink "$runtime/value_source.h"; fi
          if [ -e "$runtime/stdlib_source.h" ]; then unlink "$runtime/stdlib_source.h"; fi
          if [ -e "$runtime/runtime_files.h" ]; then unlink "$runtime/runtime_files.h"; fi
          for object in "$runtime"/*.o; do if [ -e "$object" ]; then unlink "$object"; fi; done
          rmdir "$runtime"
      fi' EXIT

prepare() {
    temporary=$(mktemp "$destination/.mdcode.XXXXXXXX")
}

install_file() {
    mv -f "$temporary" "$destination/$1"
    temporary=
}

prepare_embed() {
    if [ -z "$runtime" ]; then
        runtime=$(mktemp -d "$destination/.mdcode-runtime.XXXXXXXX")
        "$cc" -std=c11 -pedantic -Wall -Wextra -Werror "$root/core/embed.c" -o "$runtime/embed"
    fi
}

# write_headers DIRECTORY: the compiler's generated headers (embedded runtime specs and the standard library).
# `headers` writes them alone, for builds of the core outside this script (the parser fuzzers).
write_headers() {
    prepare_embed
    "$runtime/embed" md_import_numeric_source "$root/core/runtime/import_numeric.mdcode" > "$1/source.h"
    "$runtime/embed" md_import_format_source "$root/core/runtime/import_format.mdcode" >> "$1/source.h"
    "$runtime/embed" md_import_notation_source "$root/core/runtime/import_notation.mdcode" >> "$1/source.h"
    "$runtime/embed" md_import_time_source "$root/core/runtime/import_time.mdcode" >> "$1/source.h"
    "$runtime/embed" md_import_list_source "$root/core/runtime/import_list.mdcode" >> "$1/source.h"
    "$runtime/embed" md_optional_source "$root/core/runtime/optional.mdcode" > "$1/value_source.h"
    "$runtime/embed" md_tensor_source "$root/core/runtime/tensors.md" > "$1/tensor_source.h"
    "$runtime/embed" md_tuple_source "$root/core/runtime/tuple.mdcode" >> "$1/value_source.h"
    # The standard library: each stdlib/<name>.md, and the table stdlib.c reads them from (sorted by name).
    : > "$1/stdlib_source.h"
    table='static const struct { const char *name; const char *text; } md_stdlib_modules[] = {'
    for module in "$root"/stdlib/*.md; do
        stem=$(basename "$module" .md)
        "$runtime/embed" "md_stdlib_$stem" "$module" >> "$1/stdlib_source.h"
        table="$table {\"$stem\", md_stdlib_$stem},"
    done
    printf '%s\n};\n' "$table" >> "$1/stdlib_source.h"
}

if [ "$component" = headers ]; then
    write_headers "$destination"
    exit 0
fi

if [ "$component" = compiler ]; then
    prepare
    prepare_embed
    write_headers "$runtime"
    "$cc" -std=c11 -pedantic -Wall -Wextra -Werror $sanitize_flags \
        -I "$runtime" \
        "$root/core/algodown.c" "$root/core/frontend.c" "$root/core/host.c" \
        "$root/core/import_python.c" "$root/core/import_python_integer.c" \
        "$root/core/import_python_catalog.c" "$root/core/import_python_format.c" \
        "$root/core/pyparse.c" "$root/core/pyunparse.c" "$root/core/pyunicode.c" "$root/core/util.c" \
        "$root/core/driver.c" "$root/core/data.c" "$root/core/deploy.c" "$root/core/spec.c" "$root/core/markdown.c" "$root/core/errors.c" \
        "$root/core/check.c" "$root/core/tensor.c" "$root/core/check_stmt.c" "$root/core/check_expr.c" "$root/core/stdlib.c" \
        "$root/core/english.c" "$root/core/mathtex.c" "$root/core/ir.c" "$root/core/kit.c" \
        -ldl -lm -o "$temporary"
    install_file algodown
    # mdcode, mdc and md are the same command. A link finds the packs beside algodown; a file system without links
    # gets a copy.
    for name in mdcode mdc md; do
        rm -f "$destination/$name"
        ln -s algodown "$destination/$name" 2>/dev/null || cp "$destination/algodown" "$destination/$name"
    done
    exit 0
fi

# Each supported language lives in languages/<id>/: generator.c (programs of scalars), backend.c (the whole
# language) and runtime/, the files its programs use, embedded in the pack.
runtime_table() {
    prepare_embed
    : > "$runtime/runtime_files.h"
    table='static const BkRuntimeFile md_runtime_files[] = {'
    count=0
    # A pack that writes its program through another pack embeds that pack's runtime: Assembly, GLSL and HLSL
    # build C.
    case "$1" in
        asm | glsl | hlsl) from=c ;;
        *) from=$1 ;;
    esac
    if [ -d "$root/languages/$from/runtime" ]; then
        for file in $(cd "$root/languages/$from/runtime" && find . -type f | LC_ALL=C sort); do
            file=${file#./}
            "$runtime/embed" "md_runtime_$count" "$root/languages/$from/runtime/$file" >> "$runtime/runtime_files.h"
            table="$table {\"$file\", md_runtime_$count, sizeof md_runtime_$count - 1},"
            count=$((count + 1))
        done
    fi
    printf '%s {0, 0, 0}};\n#define MD_RUNTIME_FILE_COUNT %s\n' "$table" "$count" >> "$runtime/runtime_files.h"
}

build_generator() {
    target=$1
    flags="-std=c11 -pedantic -Wall -Wextra -Werror -fPIC $sanitize_flags"
    set -- "$root/languages/$target/generator.c"
    if [ ! -f "$root/languages/$target/backend.c" ]; then
        "$cc" $flags -shared "$@" -o "$temporary"
        return
    fi
    # The scalar generator and the backend are compiled apart (each embeds its own files) and linked as one pack.
    runtime_table "$target"
    "$cc" $flags -I "$runtime" -c "$@" -o "$runtime/generator.o"
    set -- "$root/languages/$target/backend.c" "$root/core/backend.c" "$root/core/kit.c" "$root/core/ir.c" \
        "$root/core/util.c" "$root/core/pyunparse.c" "$root/core/pyunicode.c" "$root/core/dynamic.c"
    objects=0
    for file in "$@"; do
        "$cc" $flags -I "$runtime" -c "$file" -o "$runtime/backend$objects.o"
        objects=$((objects + 1))
    done
    set -- "$runtime/generator.o"
    i=0
    while [ "$i" -lt "$objects" ]; do
        set -- "$@" "$runtime/backend$i.o"
        i=$((i + 1))
    done
    "$cc" $sanitize_flags -shared "$@" -lm -o "$temporary"
    for file in "$@"; do unlink "$file"; done
}

for target in "$@"; do
    prepare
    build_generator "$target"
    install_file "algodown-$target.so"
done
