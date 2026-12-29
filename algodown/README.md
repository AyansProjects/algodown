# The Algodown compiler

A standalone C11 compiler with one shared library, a **pack**, for each target language. Checking needs the compiler
alone. Generating needs the target's pack, and running needs the target's own tools. For a guided first run, follow
the [tutorial](../docs/tutorial.md).

- [Linux and macOS](#linux-and-macos) · [Windows](#windows)
- [Commands](#commands) · [Add it to your PATH](#add-it-to-your-path) · [Files and tools](#files-and-tools)
- [Port existing code](#port-existing-code)
- [How the compiler is organised](#how-the-compiler-is-organised) · [Add a generator](#add-a-generator)

## Linux and macOS

Run these commands from the repository root. Start with the compiler to check
the example, then build the C pack to generate and run it.

```sh
sh algodown/build.sh compiler algodown/build
algodown/build/algodown check docs/examples/01_hello_world.md

sh algodown/build.sh generators algodown/build/packs c
algodown/build/algodown build docs/examples/01_hello_world.md --target c -o algodown/build/hello
cc -std=c11 algodown/build/hello/hello_world.c algodown/build/hello/mdc.c -lm -o algodown/build/hello/hello
algodown/build/hello/hello
```

Pass target IDs to `algodown/build.sh generators`. Use `sh algodown/build.sh targets`
to list generator sources in this checkout and `algodown/build/algodown targets` to
see which pack files are installed. Set a default with `language:` in a spec
or select a target with `--target`.

Use an explicit `-o DIRECTORY` to build into a fresh output directory. Both
`build` and `run` create missing directories. The full-language backend
defaults to `build/<target>` beside the spec when `-o` is omitted.

```sh
algodown/build/algodown run docs/examples/01_hello_world.md --target c -o algodown/build/hello-run
```

Pack files must match the compiler's ABI: rebuild all installed packs when you upgrade the compiler.

## Windows

These instructions need Visual Studio's C++ tools and a Developer PowerShell
for **x64**. The default developer shell may target x86. These commands,
the [Windows smoke test](tests/windows.ps1) and the [package test](tests/packages.ps1)
passed locally on Windows 11 x64 with MSVC 14.52.

If the shell answers that running scripts is disabled on this system, which is
the default in Windows PowerShell 5.1, allow them in this window first. The
setting ends when you close it.

```powershell
Set-ExecutionPolicy -Scope Process Bypass
```

```powershell
& .\algodown\build.ps1 -Component compiler -Destination algodown\build
& .\algodown\build\algodown.exe check docs\examples\01_hello_world.md
& .\algodown\build.ps1 -Component generators -Destination algodown\build\packs -Targets powershell
& .\algodown\build\algodown.exe run docs\examples\01_hello_world.md --target powershell -o algodown\build\hello
```

The PowerShell target runs its programs with PowerShell 7.5 or later where it
is installed, and otherwise with the Windows PowerShell 5.1 that comes with
Windows. Once Algodown is built, this needs nothing else installed, not even
Python. In 5.1, `algodown run` passes `-ExecutionPolicy Bypass` to the process
that runs your program, and to nothing else. To run the generated script
yourself, use the same option.

```powershell
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File algodown\build\hello\hello_world.ps1
```

To generate C instead, build the C pack, then generate the program.

```powershell
& .\algodown\build.ps1 -Component generators -Destination algodown\build\packs -Targets c
& .\algodown\build\algodown.exe build docs\examples\01_hello_world.md --target c -o algodown\build\hello-c
```

`algodown run --target c` uses `cc`, `gcc` or `clang`, and otherwise `cl.exe`
from the developer shell. `algodown run --target cpp` does not use `cl.exe`.
The smoke test also runs every conformance fixture and the CPU fixtures as C and
as C++, and the [semantics fixture](../docs/semantics.md#executable-fixture) as C,
through `cl.exe`.

To build this example by hand from the MSVC developer shell, compile the
generated C program and runtime with `cl.exe`.

```powershell
Push-Location .\algodown\build\hello-c
try {
    & cl.exe /nologo /std:c11 /utf-8 /w /D_CRT_SECURE_NO_WARNINGS /Fe:hello.exe hello_world.c mdc.c
    if ($LASTEXITCODE -eq 0) { & .\hello.exe }
} finally {
    Pop-Location
}
```

### Verify source 0.2 on Windows

[Source 0.2](../docs/algodown-0.2.md) passed these checks on Windows 11 x64 with MSVC 14.52 on 29 December 2026, on C, Python
and PowerShell. To repeat them, use an x64 Developer PowerShell in the repository root, with Python 3.9 or later on `PATH`.
Node.js adds JavaScript.

```powershell
& .\algodown\build.ps1 -Component compiler -Destination algodown\build
& .\algodown\build.ps1 -Component generators -Destination algodown\build\packs -Targets c, python, powershell, javascript
& .\algodown\build\algodown.exe test docs\examples\v02\mechanics.md --target c python powershell -o algodown\build\lab
python -B algodown\tests\v02.py c python powershell
```

The last line must be `0.2 checks passed on c, python, powershell`. Then run the whole
[Windows smoke test](tests/windows.ps1), which includes these checks.

```powershell
& .\algodown\tests\windows.ps1
```

## Commands

`algodown --help` lists every command and option, and `algodown --version`
prints the version. A spec's name normally ends in `.md`. Any other ending,
or none, works the same.

Use `build SPEC --library --target ID -o DIRECTORY` to emit an importable
module for `python`, `typescript`, `go` or `rust`. Use a full-language spec
with functions and no Main, Native, Data or deployment sections. Start a
public Go function with an uppercase letter. Use a fresh directory for
each target. The [sensor package generator](../docs/examples/flagship/sensor_core/generate_packages.py)
adds the manifests, documentation and tests in a separate step.

Use `check --json=v2` for [stable diagnostic codes](../docs/diagnostics.md#code-index).
Plain `check --json` keeps the [v1 format](schema/diagnostics-v1.schema.json).
Both write to standard output. Checking and formatting need only the compiler.
Use `check --target cpp` with a spec to check compatibility with C++.
A single `--profile` overrides the document's valid profile for this
command. The scalar generator and targets other than C and C++ require
`exact`.

With [source 0.2](../docs/algodown-0.2.md), use `test SPEC --list`, `test SPEC --filter TEXT`
and `test SPEC --json` to inspect or run independent cases. Combine these with `--target c python javascript`.
A library may contain associated tests in its source. The generated module leaves them out.
`fmt` also renumbers the steps of tests. `check SPEC --as-0.2` shows what would change in a 0.1 document.

For an Output comparison, `test` runs the full-language program once per selected target. It reads the
first plain, `text` or `output` fence under `## Output`, or a sibling file
with the spec extension replaced by `.txt`. A spec that is itself a `.txt`
file needs the `## Output` fence. The built-in answer uses Markdown
line endings (LF). A sibling file is read literally. Program status must be
zero and stdout must match byte for byte, including the final newline.
Choose targets together or repeat `--target`. With none specified, `test`
uses `language:` or C. Automatic builds go in `build/TARGET` beside the spec
for exact and `build/fast/TARGET` for fast. With `test -o DIRECTORY`,
DIRECTORY replaces `build`. With `build -o` or `run -o`, the chosen directory
is the destination itself. Programs inherit stdin and the working
directory, just as with `run`. Only run programs you trust.

`fmt` validates a spec and prints it with LF line endings and a final newline.
In 0.1 full-language specs it normalises front matter spacing, core heading
spacing, step numbering and indentation. It preserves prose, fenced code and
expected output. It does not translate one notation to the other.
`fmt --check` returns 0 for an already formatted document and 1 if it needs
changes or has errors. Redirect output to a different file to review it.

`build` emits source. `run` invokes the chosen target's toolchain for
full-language backend output. Give scalar-generator specs an explicit
`-o` with `build`, then invoke the target toolchain directly.
`targets` reports pack files, and `--require-installed` checks the
first-party inventory.

`import` reads Python scripts and folders, emits checked specs and
preserves originals. Compare the output with the source program and inspect
the import report. See [porting existing code](#port-existing-code).

### Add it to your PATH

Keep `algodown` beside `packs`, as the build and the release archives do, and add that folder to your `PATH`:

```sh
export PATH="$PWD/algodown/build:$PATH"
algodown run docs/examples/01_hello_world.md --target c -o algodown/build/hello-run
```

```powershell
$env:PATH = "$PWD\algodown\build;$env:PATH"
algodown run docs\examples\01_hello_world.md --target powershell -o algodown\build\hello
```

Both last until you close the terminal.

## Files and tools

What each pack writes for [Count even numbers](../docs/examples/15_count_even.md), and a version of the tools that ran
it. Keep the runtime files beside the entry file. Other versions work too: see [language
versions](../docs/targets.md#language-versions).

| ID | Tier | Files for this example | Local tools |
|---|---|---|---|
| `c` | Tier 1 | `count_even.c`, `mdc.h`, `mdc.c` | Apple Clang 21.0.0 |
| `cpp` | Tier 2 | `count_even.cpp`, `mdc.hpp` | Apple Clang++ 21.0.0 |
| `python` | Tier 1 | `count_even.py` | CPython 3.15.2 |
| `bash` | Tier 2 | `count_even.sh`, `mdc.sh`, `mdc_bash_3_2.sh`, `mdc_bash_4_2.sh`, `mdc_float.awk` | Bash 5.3.20 + system awk |
| `javascript` | Tier 1 | `count_even.js`, `mdc.js`, `package.json` | Node 26.14.0 |
| `typescript` | Tier 1 | `count_even.ts`, `mdc.ts`, `package.json` | Node 26.14.0 (type stripping) |
| `go` | Tier 1 | `main.go`, `mdc.go`, `go.mod` | Go 1.27.4 |
| `rust` | Tier 1 | `main.rs`, `mdc.rs` | rustc 1.100.1 |
| `ruby` | Tier 2 | `count_even.rb`, `mdc.rb` | Ruby 4.0.9 |
| `lua` | Tier 2 | `count_even.lua`, `mdc.lua` | Lua 5.5.1 |
| `java` | Tier 1 | `Main.java`, `Mdc.java` | OpenJDK 27.0.1.1 |
| `csharp` | Tier 2 | `Program.cs`, `Mdc.cs`, `count_even.csproj` | .NET SDK 11.0.100 |
| `kotlin` | Tier 2 | `Main.kt`, `Mdc.kt` | Kotlin 2.5.0 + OpenJDK 27.0.1.1 |
| `swift` | Tier 2 | `main.swift`, `mdc.swift` | Apple Swift 6.4.2 |
| `scala` | Tier 2 | `Main.scala`, `Mdc.scala` | Scala 3.10.1 / Scala CLI 1.19.0 |
| `dart` | Tier 2 | `main.dart`, `mdc.dart` | Dart 3.13.5 |
| `objc` | Tier 2 | `main.m`, `mdc.h`, `mdc.m` | Apple Clang 21.0.0 + Foundation |
| `php` | Tier 2 | `count_even.php`, `Mdc.php` | PHP 8.6.0 |
| `perl` | Tier 2 | `count_even.pl`, `Mdc.pm` | Perl 5.34.1 |
| `julia` | Tier 2 | `count_even.jl`, `mdc.jl` | Julia 1.13.4 |
| `powershell` | Tier 2 | `count_even.ps1` (the runtime follows the program in the same file) | PowerShell 7.7.0; Windows PowerShell 5.1 |
| `zig` | Tier 2 | `main.zig`, `mdc.zig` | Zig 0.17.1 |
| `r` | Tier 2 | `count_even.R`, `mdc.R` | Rscript 4.6.2 |
| `matlab` | Tier 1 | `Program.m`, `main.m`, `Mdc.m`, `MdcDict.m`, `MdcEnum.m`, `MdcList.m`, `MdcObject.m`, `MdcSet.m` | GNU Octave 11.3.0 |
| `gdscript` | Tier 2 | `main.gd`, `mdc.gd` | Godot 4.8 |
| `mojo` | Tier 2 | `main.mojo`, `mdc.mojo` | Mojo 1.2.0 |
| `glsl` | Experimental | `count_even.c`, `count_even_shader.h`, `mdc.h`, `mdc.c`, `count_even.glsl`, `count_even.comp` | glslangValidator 16.7.0 + Apple Clang 21.0.0 |
| `hlsl` | Experimental | `count_even.c`, `count_even_shader.h`, `mdc.h`, `mdc.c`, `count_even.hlsli`, `count_even.hlsl` | glslangValidator 16.7.0 (int substitution) + Apple Clang 21.0.0 |
| `asm` | Experimental | `count_even.s`, `mdc.s` | Apple Clang 21.0.0 / native ARM64 |

- `matlab` runs on GNU Octave and on MATLAB.
- GLSL and HLSL — Shader source generation and C host generation only. GPU execution is not verified in this release.
- ASM — Native assembly generation is experimental and architecture-specific.

## Port existing code

Use the Python importer for annotated scalar code. Review retained code and compare the results yourself.

With the compiler and C pack from the quick start, try this from the
repository root. The imported program prints `42`.

```sh
cat > algodown/build/example.py <<'PY'
def double(value: int) -> int:
    return value * 2

print(double(21))
PY
algodown/build/algodown import algodown/build/example.py --from python -o algodown/build/imported
algodown/build/algodown check algodown/build/imported/specs/example.md
algodown/build/algodown run algodown/build/imported/specs/example.md --target c -o algodown/build/imported-c
```

`algodown run` and `algodown test` take specs that the full backends build.
For a spec that needs the scalar generator, build with an explicit output
directory. To run scalar C output, compile its `<project>.c` with
`cc -std=c11 <project>.c -lm -o program`. When the output includes `mdc.c`,
compile it alongside the project file.

Choose a fresh output directory outside the source tree. `--from python`
is optional. For a folder, the importer visits Python files recursively and
preserves their relative paths. It writes:

- `specs/` with one checked `.md` file per module with eligible code.
- `original/` with exact copies of the input Python files.
- `import_report.md` with counts, source lines, and reasons for retaining code.
- `bundle.md` when `--bundle` is supplied.

The importer handles scalar top-level statements and a conventional
`if __name__ == "__main__":` guard. Functions need `int`, `float`, `bool`,
`str`, an optional scalar such as `str | None`, `None`, a fixed-size
tuple such as `tuple[str, str]`, or one of the two supported
`Callable` signatures as parameter and return annotations. Use `from typing import Callable` or
`from collections.abc import Callable`. The importer can keep calls between
supported functions in the same module, including calls to annotated
callback parameters. Check each emitted spec and inspect the report for omissions.

The importer can lower explicit raises of supported built-in exceptions
such as `ValueError`, `TypeError`, and `FileNotFoundError`. A raise takes
zero arguments or a string message. The fixtures include ordered typed handlers,
tuples of exception types, `try` with `else`, and bare re-raise within a
handler. Bound exception objects can be read with `str(error)`. A direct
return at the end of the protected block can return a scalar. The import
report retains code that needs `finally`, richer exception objects, or
control flow that the native backend cannot represent.

The importer can turn a lookup in a read-only module-level dictionary of
literal strings into scalar comparisons. It recognizes `table.get(key, default)`
and an indexed lookup with an explicit `KeyError` fallback. For a lookup
key read from `threading.local()` with an `AttributeError` fallback, it
emits a `name_for_key(key: str)` adapter and records the original state read
in the report. Pass the original state's string value, or an unmatched
string to select the fallback when the state is unset. Visible writes
and references that could expose the table to mutation keep the original
Python implementation in the report.

For a recognized finite-number check followed by `int(value)`, the
importer can emit a `name_int` adapter for signed 64-bit integers. It
lowers literal text tuple lookups when it can prove the index is in range
and expands literal integer membership tests into comparisons. When it
can also resolve the non-finite return values, it emits three more
adapters. `name_int_locale`, `name_float`, and `name_text` take the
locale key as their last argument. They keep the source function's
literal text defaults. `name_float` truncates finite floats toward zero.
Check decimal parsing against your own inputs.

Check the report for retained files and a no-op Main.
To verify a partial port, add calls to the imported
routines in Main and compare the result with upstream using the same inputs.
Check scalar type widths, integer division, Unicode length, stdout, and
exit status. Keep the upstream license and attribution.

## How the compiler is organised

```mermaid
flowchart LR
  spec[Markdown spec] --> front[C front end]
  front --> ir[Checked program]
  ir --> pack[Selected generator pack]
  pack --> source[Target source]
  source --> tools[Target toolchain]
```

| Layer | Responsibility |
|---|---|
| Front end | `algodown/core/markdown.c`, `spec.c` and `pyparse.c` are the Markdown, document and fenced-code parsers. `english.c` and `mathtex.c` turn sections written as English steps and `$...$` maths into code on the steps' own lines. `check.c` checks program types and `ir.c` lowers it to the checked module. `frontend.c` checks the scalar subset that the generators read. |
| Vectors and matrices | [The checker](core/tensor.c) records shape arguments on interned IR types. It resolves dimensions per call and adds guards for runtime sizes. It then replaces tensor operations with calls to [ordinary checked loops](core/runtime/tensors.md) before selecting a pack. |
| Python import | `algodown/core/import_python.c` reads Python with the native AST parser, uses the checker to validate candidates, and keeps originals with a coverage report. |
| Checked program | `algodown/core/ir.h` defines the checked module. `algodown/core/generator.h` defines the generator and backend ABIs and the host services offered to backends. `algodown/core/pack.h`, `backend.h` and `kit.c` hold helpers shared by packs. |
| CLI and host | `algodown/core/algodown.c` handles commands, pack discovery and emission. `algodown/core/host.c` handles platform details. |
| Languages | In `algodown/languages/<id>/`, `backend.c` writes backend source for eligible programs, `generator.c` writes it for scalar programs, and runtime templates may be shared with C. Both build into one pack, a shared library installed on its own. |
| Standard library | `algodown/stdlib/` contains portable library specs and expected results. |
| Conformance | `algodown/conformance/` and `algodown/tests/` define expected outputs, errors, and installation behavior. |

The compiler owns the language's meaning and its diagnostics. A pack owns the target's syntax and its runtime. Every
target that supports a feature must give the same expected output. A combination that a target can't express is
an error at the spec's line, with a hint where possible.

## Add a generator

`generator.h` defines the local generator ABI, version 12. The compiler checks
the program before it loads the requested pack from the `packs` directory
beside the executable. Set `ALGODOWN_PACK_DIR` to use another directory. The
generator reads the checked program and writes through the `MdOutput` the
compiler passes to `emit()`:

- `write` appends to the open file, which starts as `<project><extension>`.
- `next_file` starts another file, `<project><suffix>`, for a target that needs
  several. The `glsl` and `hlsl` generators write a shader library, a compute
  shader that checks it, and the C program that runs `## Main`.
- `error` rejects the program with a compile error at a spec line and an
  optional hint. Use it for what the target can't express; `MdFunction.line`
  gives each function's line.

Use a pack built for the same machine and ABI. Include a negative test
for failed generation and check the previous output before replacing it.

To add a target, build a shared library named `algodown-<target>.so` that
exports `ALGODOWN_GENERATOR_SYMBOL` (`algodown_generator_v12`) and returns a descriptor for that target.
Install it in the directory named by `ALGODOWN_EXTERNAL_PACK_DIR`. Run
`algodown targets` to see the installed name. Windows loading was not run.
Use a new name for a third-party pack. Built-in target names are reserved.
The [conformance script](tests/conformance.sh) verifies this workflow with
a separately built sample pack.

### Backends

Each first-party pack also exports a backend: `MdBackend` in `generator.h`,
backend ABI version 5, symbol `algodown_backend_v1`. The backend reads the whole
checked module from `core/ir.h`. The backend writes files through
`MdFiles`, which carries the following callbacks.

- `file`, which adds a generated file;
- `error`, which rejects the program at a spec line;
- `host`, a set of compiler services: finding programs, environment
  variables, capturing output, scratch folders, reading and writing files,
  and running a command in a folder.

The sources for a language live in `languages/<id>/`:

- `generator.c`, the scalar generator;
- `backend.c`, the full backend;
- `runtime/`, where present: the files copied beside generated programs. Keep their MIT notices.

`asm`, `glsl` and `hlsl` reuse the C backend, which `C_BACKEND_AS_LIBRARY`
turns into a library, and copy the C runtime. `glsl` and `hlsl` share
`languages/glsl/gpu.c`. Both build scripts take the runtime of these three
from `languages/c/runtime`.

### Version modules

Where versions of a language need different code, the difference goes in a version module: a file in
`algodown/languages/<id>/runtime/`, named after the first version it is for, such as
`mdc_bash_4_2.sh` or `mdc_python_3_9.py`. The rest of the
runtime is the core, and does not change for a new version. A program uses each module that is not newer than the
language running it, oldest first, so a new release uses the modules there are until it needs its own.

Only Bash has modules today: `mdc_bash_3_2.sh`, and `mdc_bash_4_2.sh` with what is different from 4.2 on. Python, Go, Ruby, Lua and Perl
accept them too, and need none so far.

To add one:

1. Add the file, with only what changes. The build and the pack find it by its name.
2. Write it for its language:

   | Target | A module |
   |---|---|
   | `bash` | defines functions again. The top of `mdc.sh` lists the ones meant for this. |
   | `python` | defines the program's `_mdc_` helpers again. It has no strings of several lines, because it is indented into the program. |
   | `ruby` | defines methods of `Mdc` again, as `def Mdc.name` |
   | `perl` | starts with `package Mdc;`, defines subs again and ends with `1;` |
   | `lua` | is `return function(mdc) ... end` and sets fields of `mdc` |
   | `go` | starts with `//go:build go<major>.<minor>` and `package main`. Go can't define a function twice, so a function that has to differ moves out of `mdc.go` into one file for each side. |

3. Run `sh algodown/tests/version-modules.sh <id> <tool>`, then the conformance checks with that version of the tool.

A Bash or Python program carries its modules in one file, so every version must be able to read all of them. Put
syntax that an older version rejects inside `eval` or `exec`. For Bash, also run
`<that bash> algodown/tests/bash-runtime.sh`.

### Release archives

```sh
sh algodown/package.sh --development v0.0.0-test algodown/dist/preview
sh algodown/tests/packages.sh algodown/dist/preview
```

Use a new destination directory for each package build.

## Not in this release

Data documents, deployment with `runs on:` or `build --deploy`, training, serving, automatic English conversion, automatic import verification,
automatic native wrapping of retained code and non-Python importers are outside this alpha.
