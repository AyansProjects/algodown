# Targets

Algodown writes source code for the languages below. To run a program, you also need that language's own tools.
`algodown targets` lists the packs you have.

- **Tier 1** requires flagship runs, conformance in public CI and generated code committed for inspection. Bugs block the next alpha.
- **Tier 2** requires conformance in public CI. Flagship runs are optional and bugs do not block the next alpha.
- **Experimental** covers generation only. Execution is unclaimed and bugs do not block the next alpha.

The [README](../README.md#target-tiers) lists the tier of each target, and the
[compiler guide](../algodown/README.md#files-and-tools) the files each one writes and the tools used to run them.

**GLSL and HLSL** — Shader source generation and C host generation only. GPU execution is not verified in this release.

**ASM** — Native assembly generation is experimental and architecture-specific.

## Language versions

Generated code runs on these versions and later. The versions in the last column ran the
[conformance fixtures](../algodown/conformance/) that apply, on macOS arm64 on 22 December 2026.

| Target | Oldest version | Ran |
|---|---|---|
| `python` | 3.9 | 3.9, 3.11, 3.12, 3.13, 3.14, 3.15, 3.16 alpha 3 |
| `go` | 1.18, or 1.22 with `## Native:` Go | 1.18, 1.27 |
| `bash` | 3.2 | 3.2, 5.3 |
| `ruby` | 2.6 | 2.6, 4.0 |
| `lua` | 5.3 | 5.3, 5.4, 5.5 |
| `perl` | 5.34 | 5.34 |
| `javascript` | Node 18; 20.16 for input and files | 18, 22, 26 |
| `typescript` | Node 22.18 | 22, 26 |
| `php` | 8.1 | 8.6 |
| `cpp` | C++20 with `<concepts>` | see the [known issues](known-issues.md) |

## How each construct maps

| Algodown | C | C++ | Rust | Go | Java | C# | Swift | TypeScript |
|---|---|---|---|---|---|---|---|---|
| class | struct with a header, method tables | class, `shared_ptr`, `virtual` | struct in `Rc<RefCell<>>` + trait | struct + interface | class | class | class | class |
| abstract method | table slot, panics if called | pure virtual | trait method | interface method | `abstract` | `abstract` | `fatalError` stub | `abstract` |
| record | struct + generated equality | struct with `==` | `Clone` struct, value equality | struct + generated equality | `record` | `sealed record` | struct, value equality | class + equality |
| interface | method table looked up by key | abstract class | trait | interface | interface | interface | protocol | interface |
| enum | `enum` + name table | `enum class` | enum | typed int constants | enum | enum | enum | class with static members |
| `T \| None` | `NULL` pointer or tagged `mdc_val` | `std::optional` | `Option<T>` | `Option[T]` | `null` | `Maybe<T>` | `T?` | `T \| null` |
| `list[T]` | `mdc_list` of tagged `mdc_val` | `std::vector` | `Vec` | slice | `ArrayList` | `List` | `Array` | `Array` |
| `dict[K, V]` | `mdc_dict` (ordered) | `mdc::Dict` (ordered) | `mdc::Dict` (ordered) | `Dict` (ordered) | `LinkedHashMap` | `OrderedDictionary` | ordered map | `Map` |
| `int` | `int64_t` | `int64_t` | `i64` | `int64` | `long` | `long` | `Int` | `bigint` |
| `set[T]` | `mdc_set` (ordered hash) | `std::set` | `HashSet` | `*Set[T]` | `HashSet` | `HashSet` | `Set` | `Set` |
| `tuple[A, B]` | generic record `Tuple2` | generic record `Tuple2` | generic record `Tuple2` | generic struct `Tuple2` | record `Tuple2` | record `Tuple2` | struct `Tuple2` | class `Tuple2` |
| `Callable[[A], R]` | `mdc_fn*` (function + captured values) | `std::function<R(A)>` | `Rc<dyn Fn(A) -> R>` | `func(A) R` | `Mdc.F1<A, R>` | `Func<A, R>` / `Action<A>` | `(A) -> R` | `(p0: A) => R` |
| `lambda x: e` | lifted `static` function + `MDC_FN(...)` | `[=](A x) -> R { return e; }` | `Rc::new(move \|x: A\| -> R { e })` | `func(x A) R { return e }` | `(A x) -> e` | `(A x) => e` | `{ (x: A) -> R in e }` | `(x: A): R => e` |
| `raise` / `except` | `setjmp` / `longjmp` | exceptions | `Result` and `?` | `error` returns | exceptions | exceptions | `throws` / `do-catch` | exceptions |
| `Mut[list[T]]` | the `mdc_list*` itself | `std::vector<T>&` | `&mut Vec<T>` | `*[]T` | the list itself | the list itself | `inout` | the array itself |
| generics `[T]` | tagged `mdc_val`, boxed at the boundary | templates | generics | generics | generics | generics | generics | generics |

## Exit status

| Situation | Output | Status |
|---|---|---|
| normal end | | 0 |
| uncaught `Error` | `error: message` on stderr | 1 |
| bug (index, key, division by zero, `assert`) | `error: ...` on stderr | non-zero |
| stopped with Ctrl+C under `algodown run` | | 130 |
| killed by another signal under `algodown run` (Linux, macOS) | | 128 + the signal |
| stopped by an exception under `algodown run` (Windows: a stack overflow, an access violation) | `error: PROGRAM stopped with exception 0x...` on stderr | 1 |
| negative exit status under `algodown run` (Windows) | `error: PROGRAM exited with status -N (0x...)` on stderr | 1 |

## Native code by language

A [`## Native:` section](language.md#native-code) can hold code for each target, or link files.

| Language | Inline block | Linked files |
|---|---|---|
| Python | pasted into the module | copied with their folders; the first is imported (`from lib.legacy import checksum`) |
| C | pasted after the prototypes (`static` functions) | headers are `#include`d; `.c` files are compiled with the program |
| C++ | pasted after the declarations | headers are `#include`d; `.cpp` files are compiled with the program |
| Rust | pasted into `main.rs` | each `.rs` file is a `mod`; the first one's functions are `use`d |
| TypeScript | pasted into the module | the first `.ts` file is imported |
| Java | static methods in the main class; `import` lines move to the top | copied next to the code, compiled with it |
| Go | pasted into `main.go`; `import` lines move to the top | copied next to the code (same package) |
| C# | static methods in the program class; `using` lines move to the top | copied next to the code, compiled with it |
| Swift | pasted into `main.swift` | copied next to the code, compiled with it |

## Features by target

<!-- matrix: start -->
Generated by [`conformance_report.py`](../algodown/tests/conformance_report.py), 2026-12-21, local run, not public CI. Do not edit it by hand.

**supported**: the target accepts the feature's fixture. **unsupported**: the compiler rejects it with a message. **experimental**: code is generated, and running it is not claimed.

Not run in this report, because their tools were missing: `swift`, `objc`, `mojo`. See the [known issues](known-issues.md).

Fixtures that did not pass in this report: `input_output` on `lua`, `input_output` on `matlab`. The [known issues](known-issues.md) explain them.

### Tier 1

| Feature | `c` | `python` | `javascript` | `typescript` | `go` | `rust` | `java` | `matlab` |
|---|---|---|---|---|---|---|---|---|
| Classes, records, enums and collections | supported | supported | supported | supported | supported | supported | supported | supported |
| Conditions, loops, `match` and `try` | supported | supported | supported | supported | supported | supported | supported | supported |
| Overflow, slices and boundary values | supported | supported | supported | supported | supported | supported | supported | supported |
| Elementary maths functions | supported | supported | supported | supported | supported | supported | supported | supported |
| Left-to-right evaluation | supported | supported | supported | supported | supported | supported | supported | supported |
| Shortest exact float printing | supported | supported | supported | supported | supported | supported | supported | supported |
| IEEE float arithmetic | supported | supported | supported | supported | supported | supported | supported | supported |
| Nested expressions and side effects | supported | supported | supported | supported | supported | supported | supported | supported |
| Generic functions and operators | supported | supported | supported | supported | supported | supported | supported | supported |
| Input, arguments and text files | supported | supported | supported | supported | supported | supported | supported | supported |
| Object references and interfaces | supported | supported | supported | supported | supported | supported | supported | supported |
| `## Native:` code | supported | supported | supported | supported | supported | supported | supported | supported |
| Nested collections | supported | supported | supported | supported | supported | supported | supported | supported |
| Rounding and integer functions | supported | supported | supported | supported | supported | supported | supported | supported |
| Numbers from text | supported | supported | supported | supported | supported | supported | supported | supported |
| `range` at the integer limits | supported | supported | supported | supported | supported | supported | supported | supported |
| `range` loops | supported | supported | supported | supported | supported | supported | supported | supported |
| Strings, sorting and formatting | supported | supported | supported | supported | supported | supported | supported | supported |
| Names and scopes | supported | supported | supported | supported | supported | supported | supported | supported |
| Vectors and matrices | supported | supported | supported | supported | supported | supported | supported | supported |
| Errors and constants | supported | supported | supported | supported | supported | supported | supported | supported |
| Optional values and tuples | supported | supported | supported | supported | supported | supported | supported | supported |
| Pure numeric functions | supported | supported | supported | supported | supported | supported | supported | supported |
| Parallel integer reductions | supported | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported |

### Tier 2

| Feature | `cpp` | `bash` | `ruby` | `lua` | `csharp` | `kotlin` | `swift` | `scala` | `dart` |
|---|---|---|---|---|---|---|---|---|---|
| Classes, records, enums and collections | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Conditions, loops, `match` and `try` | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Overflow, slices and boundary values | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Elementary maths functions | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Left-to-right evaluation | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Shortest exact float printing | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| IEEE float arithmetic | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Nested expressions and side effects | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Generic functions and operators | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Input, arguments and text files | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Object references and interfaces | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| `## Native:` code | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Nested collections | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Rounding and integer functions | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Numbers from text | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| `range` at the integer limits | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| `range` loops | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Strings, sorting and formatting | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Names and scopes | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Vectors and matrices | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Errors and constants | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Optional values and tuples | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Pure numeric functions | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Parallel integer reductions | supported | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported |

### Tier 2 (continued)

| Feature | `objc` | `php` | `perl` | `julia` | `powershell` | `zig` | `r` | `gdscript` | `mojo` |
|---|---|---|---|---|---|---|---|---|---|
| Classes, records, enums and collections | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Conditions, loops, `match` and `try` | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Overflow, slices and boundary values | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Elementary maths functions | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Left-to-right evaluation | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Shortest exact float printing | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| IEEE float arithmetic | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Nested expressions and side effects | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Generic functions and operators | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Input, arguments and text files | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Object references and interfaces | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| `## Native:` code | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Nested collections | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Rounding and integer functions | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Numbers from text | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| `range` at the integer limits | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| `range` loops | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Strings, sorting and formatting | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Names and scopes | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Vectors and matrices | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Errors and constants | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Optional values and tuples | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Pure numeric functions | supported | supported | supported | supported | supported | supported | supported | supported | supported |
| Parallel integer reductions | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported | unsupported |

### Experimental

| Feature | `glsl` | `hlsl` | `asm` |
|---|---|---|---|
| Classes, records, enums and collections | unsupported | unsupported | experimental |
| Conditions, loops, `match` and `try` | unsupported | unsupported | unsupported |
| Overflow, slices and boundary values | unsupported | unsupported | unsupported |
| Elementary maths functions | unsupported | unsupported | unsupported |
| Left-to-right evaluation | unsupported | unsupported | unsupported |
| Shortest exact float printing | experimental | experimental | unsupported |
| IEEE float arithmetic | experimental | experimental | unsupported |
| Nested expressions and side effects | unsupported | unsupported | unsupported |
| Generic functions and operators | unsupported | unsupported | unsupported |
| Input, arguments and text files | unsupported | unsupported | unsupported |
| Object references and interfaces | unsupported | unsupported | unsupported |
| `## Native:` code | unsupported | unsupported | unsupported |
| Nested collections | experimental | experimental | unsupported |
| Rounding and integer functions | experimental | experimental | unsupported |
| Numbers from text | experimental | experimental | unsupported |
| `range` at the integer limits | unsupported | unsupported | experimental |
| `range` loops | unsupported | unsupported | experimental |
| Strings, sorting and formatting | unsupported | unsupported | unsupported |
| Names and scopes | unsupported | unsupported | unsupported |
| Vectors and matrices | unsupported | unsupported | unsupported |
| Errors and constants | unsupported | unsupported | unsupported |
| Optional values and tuples | unsupported | unsupported | experimental |
| Pure numeric functions | experimental | experimental | experimental |
| Parallel integer reductions | unsupported | unsupported | unsupported |
<!-- matrix: end -->

## Source 0.2 preview

These are runs of `algodown test` on macOS arm64 on 29 December 2026. Each cell counts the test cases that passed: the compiler
read and checked the document, the pack generated the program, and the program ran.
On the same day, 20 packs gave the same counts on Windows 11 x64: all but `cpp`, `matlab`, `typescript`, `swift`, `objc` and
`mojo`. In Ubuntu 26.04, `cpp`, `go`, `rust`, `perl`, `bash` and `matlab`, with Octave, did too.
To repeat them, build the compiler and the 26 packs, then run `python3 -B algodown/tests/v02_targets.py`. It stops with an error
if a case fails or this table differs.

| Pack | Arithmetic | Mechanics | Search | Sorting | Statistics | Weather | Collision | External | Names | Behavior |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| c | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| cpp | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| python | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| bash | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| javascript | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| typescript | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| go | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| rust | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| ruby | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| lua | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| java | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| csharp | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| kotlin | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| swift | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| scala | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| dart | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| objc | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| php | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| perl | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| julia | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| powershell | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| zig | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| r | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| matlab | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| gdscript | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |
| mojo | 9 | 6 | 6 | 4 | 1 | 4 | 3 | 1 | 1 | 46 |

| Column | What it covers |
|---|---|
| Arithmetic | Equations, expressions and steps for one function; rows of cases; a test with a loop |
| Mechanics | Cases from a CSV file, units that are converted, tolerances, an expected error, and the Output section |
| Search, Sorting | Limits, repeated values, and a companion file with tests |
| Statistics | A dataset with a filter and a mean |
| Weather | A dataset with missing values, and a CSV file read when the program runs |
| Collision | Equations with units, and conservation checks |
| External | A function written in the target's language |
| Names | Names that a target reserves, and loops over temporary values |
| Behavior | 46 cases of the test runner. 19 are wrong on purpose and count when they are reported as failed |

`build --library` works for Python, TypeScript, Go and Rust, as before 0.2. The table does not cover the experimental assembly
and shader packs. The [0.2 guide](algodown-0.2.md) describes the limits.
