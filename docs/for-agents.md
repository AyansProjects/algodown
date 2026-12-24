# Writing mdcode as an AI agent

Use the [target tiers](../README.md#target-tiers) and check the
[toolchains](../mdcode/README.md#files-and-tools) before choosing a pack.
Numbered English steps are a fixed grammar written in English form. Open-ended English is rejected.
The [language](language.md) page lists the forms. Review native code before running it.

For two tables with a shared dimension, start with the [delivery
example](examples/17_deliveries.md). Name the common dimension in
both rows of the input table. Use the exact profile and a CPU pack.
[Vectors and matrices](language.md#vectors-and-matrices) has the rules.

## Compiler interface

Use `mdcode/build/mdcode` in place of `mdcode` when running from the repository root. The [compiler
guide](../mdcode/README.md#commands) describes each command, and the [diagnostic gallery](diagnostics.md) shows its errors.

```text
mdcode check [--json|--json=v2] SPEC [--target ID] [--profile exact|fast]
mdcode test SPEC [--target ID ...] [-o DIRECTORY] [--profile exact|fast]
mdcode fmt [--check] SPEC
mdcode build SPEC [--target TARGET] [-o DIRECTORY] [--profile exact|fast] [--library]
mdcode run SPEC [--target TARGET] [-o DIRECTORY] [--profile exact|fast] [-- ARGUMENT ...]
mdcode import PYTHON_SOURCE [--from python] [--source-message SYMBOL=POSITION] [--catalog LOCALE=FILE] [--bundle] -o DIRECTORY
mdcode targets [--require-installed]
mdcode --help
```

Use `build SPEC --library --target ID -o DIRECTORY` to emit an importable
module for `python`, `typescript`, `go` or `rust`. Use a full-language spec
with functions and no Main, Native, Data or deployment sections. Start a
public Go function with an uppercase letter. Use a fresh directory for
each target. The [sensor package generator](examples/flagship/sensor_core/generate_packages.py)
adds the manifests, documentation and tests in a separate step.
See the [package results](examples/flagship/sensor_core/results.json).

Read `version` before processing `diagnostics`. In the
[v2 schema](../mdcode/schema/diagnostics-v2.schema.json), each item carries
`code`, `file`, `line`, `col_start`, `col_end`, `severity`, `message`, `hint` and
`edits`. Use [codes](diagnostics.md#code-index) to classify failures.
Existing clients can request [v1](../mdcode/schema/diagnostics-v1.schema.json)
with `--json`. It omits `code`.
Check the [target list](../README.md#target-tiers) before relying on a given pack.

- **Tier 1** — `c`, `go`, `java`, `javascript`, `matlab`, `python`, `rust`, `typescript`
- **Tier 2** — `bash`, `cpp`, `csharp`, `dart`, `gdscript`, `julia`, `kotlin`, `lua`, `mojo`, `objc`, `perl`, `php`, `powershell`, `r`, `ruby`, `scala`, `swift`, `zig`
- **Experimental** — `asm`, `glsl`, `hlsl`

## Runnable template

Start with numbered English steps. Use an input table and a `Gives` sentence
for each function. Save this as `spec.mdcode` in the repository root.
Use the [source grammar](../mdcode/schema/grammar.md) for accepted
forms. Work out the answer by hand and put it under `## Output`.

````markdown
---
project: double_number
mdcode: 0.1
---

## Functions

### double number

| input | type         |
|-------|--------------|
| value | whole number |

Gives a whole number.

1. Return *value* × 2.

## Main

1. Print double number(21).

## Output

```text
42
```
````

From the repository root, build the compiler and C pack, then check, build, and run the spec. The program prints `42`. On Windows, use the [PowerShell commands](../mdcode/README.md#windows).

```sh
sh mdcode/build.sh compiler mdcode/build
sh mdcode/build.sh generators mdcode/build/packs c
mdcode/build/mdcode check spec.mdcode
mdcode/build/mdcode fmt --check spec.mdcode
mdcode/build/mdcode test spec.mdcode --target c -o mdcode/build/tests
mdcode/build/mdcode build spec.mdcode --target c -o mdcode/build/examples/double
cc -std=c11 mdcode/build/examples/double/double_number.c mdcode/build/examples/double/mdc.c -lm -o mdcode/build/examples/double/program
mdcode/build/examples/double/program
```

For automated feedback, `mdcode check --json=v2 spec.mdcode` returns the
[diagnostic list and possible edits](diagnostics.md).
Check again after applying edits, then run `mdcode test` against the original
expected answer. Use `mdcode fmt spec.mdcode` to preview a clean copy.

`-o` selects the output directory. The C backend writes the project file
and its runtime. Keep those files together. Other targets can use fixed
entry names such as `main.go` or `Main.java`. `mdcode targets` reports installed
generator packs. The target compiler or interpreter is a separate tool.

For this spec, `mdcode/build/mdcode run spec.mdcode --target c -o mdcode/build/examples/double`
also builds and executes the program. A scalar-generator spec needs
`build -o DIRECTORY` and a separate target-toolchain command.

Fenced `mdcode` blocks can express the same program. See the side-by-side
syntax in the [language](language.md#steps) page.

## Port an existing program

1. Run the upstream implementation and save representative inputs and expected output.
2. For Python, run `mdcode import SOURCE -o DIRECTORY` and read
   `import_report.md`. It distinguishes translated code from retained code. When porting by hand, use typed scalar functions, Boolean conditions, and `//` for integer division. Keep the upstream license and attribution.
3. Run `check`, then `build`, and inspect the exit status and diagnostics at each step. Run the generated output directly with the target toolchain.
4. Compare stdout and exit status with the original. Include relevant edge cases such as negative values, integer limits, or Unicode length.

Check whether the generated Main was translated or is a no-op. Add calls to imported routines when verifying a partial port. For an adapter with explicit state, pass the state recorded in the import report and compare against the original in that state. For integer adapters, exercise the declared signed 64-bit input domain and keep message bindings explicit. [Importer limits and workflow](../mdcode/README.md#port-existing-code)

## Not in this release

Data documents, deployment with `runs on:` or `build --deploy`, whole-package cross-module resolution, `import --verify`, training, serving,
`rpc` and `mcp` are outside the standalone workflow.
