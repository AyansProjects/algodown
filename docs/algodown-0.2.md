# Algodown 0.2 preview

Source 0.2 lets one Markdown document explain an idea, define it, check it against data and run it. Headings own what is
under them, functions can be equations, and tests are tables, steps or sentences.

Write `algodown: 0.2` in the front matter to use it. A document without that line is read as 0.1, and so is one that says
`algodown: 0.1`. The source version is separate from the version of the compiler, your project and the packs.

- **Start:** [a first experiment](#a-first-experiment) · [syntax on one page](#syntax-on-one-page)
- **Write:** [headings](#heading-ownership) · [functions](#function-definitions) · [units](#units) · [data](#datasets) ·
  [external code](#external-code)
- **Check:** [tests](#tests) · [tables of cases](#tables-of-cases) · [numbers](#comparing-numbers) ·
  [errors](#expected-errors) · [running tests](#running-tests)
- **Publish and move:** [libraries](#libraries-and-host-programs) · [migration from 0.1](#migration-from-01) ·
  [status and limits](#status-and-limits)

Automated tests run every complete document on this page.

## A first experiment

Save this as `experiment.md`.

````markdown
---
project: experiment
algodown: 0.2
---

# Newton's second law

The acceleration of a body is proportional to the force on it and inversely proportional to its mass.

## Function: acceleration

| input | type | unit |
|---|---|---|
| force | number | N |
| mass | number | kg |

Gives a number in m/s².

1. If *mass* ≤ 0.0:
   1. Raise "Mass must be positive".
2. Return *force* / *mass*.

### Tests

| case | force | mass | expected |
|---|---|---|---|
| Positive force | 10 | 2 | 5 |
| No force | 0 | 5 | 0 |
| Negative force | -6 | 3 | -2 |

### Test: Invalid mass

Check that acceleration(10.0, 0.0) raises "Mass must be positive".

### Test: Precision

Check that acceleration(1.0, 3.0) = 0.333333 ± 0.000001.

## Main

1. Print acceleration(10.0, 2.0).

## Output

```text
5.0
```
````

Build the [compiler and packs](../algodown/README.md), then run these commands.

```text
algodown check experiment.md
algodown test experiment.md --list
algodown test experiment.md --target c python javascript
algodown run experiment.md --target python
```

`test` reports six results on each target: three rows, two named tests and the Output comparison. Change the expected value
`5` in the first row to `6` and run it again. That row fails and shows its inputs, the expected value, the actual value and
the difference. The other five still run and pass.

[Mechanics](examples/v02/mechanics.md) goes further: it reads [measurements](examples/v02/grams.csv) in grams, and the
compiler converts them to the kilograms that the function asks for.

## Syntax on one page

| To write | Use |
|---|---|
| A function | `## Function: name`, an input table, `Gives a number.`, then a body |
| A body | numbered steps, or `Defined by *x* × *x*.`, or `$$name(x) = x^2$$`, or an `algodown` fence |
| A unit | a `unit` column, and `Gives a number in m/s².` |
| Constants | `## Constants` with the columns `name` and `value`, and `type` or `unit` if needed |
| A named test | `## Test: name`, then steps or one `Check that ….` sentence |
| Tests of one function | `### Tests` or `### Test: name` under it, or `## Tests: name` elsewhere |
| A table of cases | columns named like the inputs, and `expected` or `error` |
| Cases in a file | ``From `cases.csv`.`` in place of the table |
| A tolerance | `= 9.81 ± 0.01`, `is within 0.01 of 9.81`, `is within 1% of 9.81` |
| An expected error | `Check that f(0.0) raises "message".` |
| Raising an error | `1. Raise "message".` |
| A dataset | `## Data: name`, a schema table, and rows or ``From `file.csv`.`` |
| Data read at run time | `Let *rows* be the CSV data from "file.csv".` |
| Another language's code | `## External: name`, a signature, and `` - python: `file.py` `` |
| Tests in another file | `name.test.md` with `tests_for: name.md` |

The [source grammar](../algodown/schema/grammar.md#source-02-additions) is the exact version.

## Heading ownership

A heading owns everything up to the next heading of the same or a smaller depth. Any depth works, and levels can be skipped.
What a heading means depends on its words and on the section that owns it.

| Owner | Heading under it | Meaning |
|---|---|---|
| The document, or a documentation section | Main, Output, Functions, Function, Constants, Class, Abstract class, Interface, Record, Enum, Native, External, Data, Tests, Test | A declaration |
| The document, or a documentation section | Other words | Documentation |
| Functions | A name | A function |
| Class, abstract class, record or interface | A name | A method |
| Function, method, External or class | Test, Tests | Its tests |
| Tests | A name, or Test | One test |
| Tests | Data | Data for the tests of that section |
| Function, method, test or Main | Other words | Documentation; the body ends here |
| Function, method, test or Main | Another declaration | An error that names both |

- A title and a subject such as `## Mechanics` group their declarations. They add nothing to the names.
- A title may be a keyword. `# Functions` is the title when it is the only `#` heading and what is under it can't belong to a
  Functions section. When both readings make sense, the compiler asks you to change the title.
- Keywords ignore case. Put one in backticks to use it as plain words: ``## `Main` ``.
- A heading in a quotation, a list or a fence is part of that block, and declares nothing.
- Explanatory equations, derivations with numbered lists, and code in other languages belong under a documentation heading
  such as `### Derivation`. They never run.
- Text that looks like a check and would not run is an error. A bulleted `- Check that …`, a task list item, a bold or quoted
  check, a second unnumbered sentence, a check under another heading inside a test, or an `assert` in a `python` fence can't
  pass unnoticed. An HTML comment may hold one.
- A step can go on in the next line, which starts with spaces up to the step's text. A line directly below a step that starts
  further left, or with a tab, is an error, because it would be ignored. Leave a line empty before a note.
- `## Model`, `## Webhook` and data pipelines are not part of 0.2.

To organize a scientific document, use one title, a subject for each topic, and put each function's theory and tests under
that function. Put checks that involve several functions in `## Tests` at the end.

## Function definitions

The three functions below compute the same thing.

````markdown
---
project: cubes
algodown: 0.2
---

# Three ways to cube a number

## Functions

### by steps

| input | type |
|---|---|
| x | number |

Gives a number.

1. Let *square* be *x* × *x*.
2. Return *square* × *x*.

### by expression

| input | type |
|---|---|
| x | number |

Gives a number.

Defined by *x* × *x* × *x*.

### by equation

| input | type |
|---|---|
| x | number |

Gives a number.

$$
\text{by equation}(x) = \frac{x^4}{x}
$$

#### Derivation

1. Start with $x^4$.
2. Divide by $x$, which must not be zero.

## Test: They agree

1. For each *x* in [-2.0, 1.0, 4.0]:
   1. Check that by_steps(*x*) = by_expression(*x*).
   2. Check that by_equation(*x*) = by_steps(*x*) ± 0.000001.
````

- A function, constant, class and enum can't share a name, and a constant is defined once.
- Spaces in a name become underscores in calls: `### by steps` is called as `by_steps(…)`.
- An equation's left side is the function's name with its inputs in order. The right side is the
  [math grammar](english-grammar.md), with powers, fractions, roots and calls. `\text{…}`, `\mathit{…}`, `\mathrm{…}` and
  `\operatorname{…}` hold a name of several letters. An equation can take several lines without a blank line.
- General LaTeX, such as an integral, is documentation. Put it above the function or under a heading of its own.
- A function has one definition. Two of them, or none, is an error.

## Units

Add a `unit` column to inputs, fields, constants and data, and write the result's unit after `Gives a number in`.

````markdown
---
project: energy
algodown: 0.2
---

# Kinetic energy

## Function: energy

| input | type | unit |
|---|---|---|
| mass | number | g |
| speed | number | km/h |

Gives a number in J.

Defined by 0.5 × *mass* × *speed*^2.

### Test: A two-kilogram ball at 36 km/h

Check that energy(2000.0, 36.0) = 100.0 ± 0.000001.
````

The compiler checks dimensions and inserts the factors, so the program itself works with plain numbers and has no unit
library. The factors appear in the generated code, and the units in its descriptions.

- **Symbols:** m, g, s, A, K, mol, cd, Hz, N, Pa, J, W, C, V, F, ohm or Ω, S, Wb, T, H, L, bar and rad, which take the
  prefixes p, n, µ or u, m, c, d, h, k, M, G and T. Also min, h, d, t, deg, `%` and `1`, which take none.
- **Combining:** `kg*m/s^2`, `kg·m/s²` and `J/(kg*K)`, read from left to right. Powers are whole numbers.
- **Plain numbers:** a number written in the text, or computed only from such numbers, takes the unit of its place.
- **Missing units:** an input without a unit may be used freely until it meets one that has a unit. Then it is an error, since
  nothing shows that the two agree. Write `1` for a quantity without a dimension.
- **What is followed:** variables, fields, methods, lists, loops, optional values, calls of your functions, and the built-in
  and library functions. `sqrt` halves the powers. `sin` and `exp` need a number without a dimension.
- **Rounding:** a conversion multiplies or divides a floating-point number, so compare converted values with a tolerance.
- **Not possible:** temperatures in °C or °F, which need an offset. Use K. Units are not carried through text, function
  values or the inside of native code.

## Datasets

````markdown
---
project: means
algodown: 0.2
---

# Mean of the positive readings

## Data: readings

From `readings.csv`.

| column | type | rule |
|---|---|---|
| station | text | required |
| value | number | -50..50 |

## Data: corrections

| column | type |
|---|---|
| station | text |
| offset | number or nothing |

| station | offset |
|---|---|
| 001 | 0.5 |
| 002 | |

## Function: positive mean

Gives a number.

1. Let *total* be 0.0.
2. Let *count* be 0.
3. For each *row* in *readings*:
   1. If *row*.value > 0.0:
      1. Increase *total* by *row*.value.
      2. Increase *count* by 1.
4. If *count* = 0, stop with the error "no positive readings".
5. Return *total* / *count*.

### Test: Known mean

Check that positive_mean() = 3.0.

## Test: Unknown corrections

1. Let *unknown* be 0.
2. For each *row* in *corrections*:
   1. If *row*.offset is nothing, increase *unknown* by 1.
3. Check that *unknown* = 1.
````

- The rows are a table in the document or a CSV file in its folder. Both follow the same rules, so you can move rows from
  one to the other.
- Without a schema, every value is text, exactly as written: `001` stays `001`.
- A schema has the columns `column` and `type`, and may have `unit` and `rule`. Types are `number`, `whole number`, `text`
  and `true or false`, each with `or nothing` when a cell may be empty. Rules are `required`, a range such as `0..100`, a
  bound such as `> 0`, and `one of a, b`. The data must have exactly the schema's columns.
  A bound for whole numbers can't be a number that a floating-point number would round, such as 2^53 + 1.
- `check` reads the file and reports a bad value with the file, line, record and column. Nothing is guessed or filled in.
- Each use of the name gives a new list of records. Host programs call `load_readings()`.
- The values become part of the program, up to 256 KiB for one dataset. Rebuild when the file changes. **Do not publish a
  program or library whose datasets hold confidential values.**
- Data under `## Tests` belongs to those tests. Other code can't use it, and it is left out of builds.

A file that is large, or that is chosen when the program runs, can be read then:

````markdown
---
project: runtime_data
algodown: 0.2
---

# Reading a file when the program runs

## Main

1. Let *rows* be the CSV data from "readings.csv".
2. Let *total* be 0.0.
3. For each *row* in *rows*:
   1. Let *value* be the value for "value" in *row*.
   2. Increase *total* by *value* as a number.
4. Print *total*.

## Output

```text
5.0
```
````

Every value is text until you convert it. This path is relative to the folder where the program starts, as in 0.1. Use
`read_text` or [native code](language.md#native-code) for other formats.

**CSV rules.** UTF-8 with an optional byte order mark; LF or CRLF; the last line end is optional. A quoted field may hold
commas, line ends and doubled quotes. Spaces are part of a value. Repeated or empty column names, a record with too few or too
many fields, a blank record between others, and a quote that is misplaced or never closed are errors.

## External code

`## External: name` binds a typed signature to code you already have. [Calibration](examples/v02/calibration.md) links the same
function in Python and in C.

```text
## External: calibrate

| input | type |
|---|---|
| raw | number |

Gives a number.

- python: `correction.py`
- c: `correction.h`
- c: `correction.c`
```

- A table with the columns `language` and `implementation` works in place of the list.
- Paths stay inside the document's folder. For C and C++, name the header first.
- A build for a language that isn't listed fails, and shows the signature to write.
- Tests under it run against each language's own implementation, so they show whether the implementations agree.
- It uses the same mechanism as [`## Native:`](language.md#native-code), which still works. Both also take code fences.

| You want to | Use |
|---|---|
| Call a library or your own code from a document | External or Native |
| Call a document's functions from a program | [`build --library`](#libraries-and-host-programs) |
| Run a separate tool | the host program, or native code that you review |

Linked code runs with your permissions, also in tests. Read the [security model](security-model.md) first.

## Tests

A test is a section with at least one check. It needs no Main, and Main doesn't run it.

````markdown
---
project: divisors
algodown: 0.2
---

# Greatest common divisor

## Function: gcd

| input | type |
|---|---|
| a | whole number |
| b | whole number |

Gives a whole number.

1. While *b* ≠ 0:
   1. Let *r* be *a* mod *b*.
   2. Set *a* to *b*.
   3. Set *b* to *r*.
2. Return *a*.

### Tests

| case | a | b | expected |
|---|---|---|---|
| Common factor | 48 | 18 | 6 |
| Zero | 7 | 0 | 7 |

### Test: The order does not matter

1. For each *a* from 1 to 9:
   1. For each *b* from 1 to 9:
      1. Check that gcd(*a*, *b*) = gcd(*b*, *a*); otherwise stop with "not symmetric".

## Tests

### One divides everything

Check that gcd(1, 12) = 1.

### Neighbours are coprime

```algodown
for n in range(1, 20):
    assert gcd(n, n + 1) == 1
```
````

- Write numbered steps, one `Check that ….` sentence, or an `algodown` fence with `assert`. A message after
  `; otherwise stop with` is optional, since a failure already names the test and shows the values.
- Tests under a function carry its name in reports: `gcd / Zero`. Two functions can have tests with the same name, but one
  function can't.
- A test in which no check runs, for example because its loop is empty, fails.
- A failed check can't be caught by `except`, so error handling in a test can't hide it.
- Each test is independent. A failure ends that test only. Files and network calls are not undone between tests.
- A loop over chosen or generated values samples a property. It doesn't prove it.

A **companion file** keeps tests apart. For `search.md` it is `search.test.md`, with `tests_for: search.md` and
`algodown: 0.2` in its front matter. It holds only tests and their data, and can use everything that the source declares.
Testing either file runs both. See [search](examples/v02/search.md) and [its companion](examples/v02/search.test.md).

## Tables of cases

Put the table in a function's `### Tests`, or in `## Tests: name`, or write ``From `cases.csv`.`` there. Each row is one test.
A column is an input of the function, in any order, or one of these:

| Column | Meaning |
|---|---|
| `expected` | the result |
| `error` | the exact message of the error that the call raises; leave `expected` empty |
| `case` | a name for the row; otherwise its line number is used |
| `tolerance` | how far a number may be from `expected` |
| `relative_tolerance` | the same as a fraction, so `0.01` is one percent |

- Leave out the column of an input that has a default to use the default.
- For a method, give the object's fields as `self.mass`. See [collision](examples/v02/collision.md).
- If an input is itself called `expected`, write its column as `input.expected`.
- Cells are values, never expressions: decimal numbers, `true` or `false`, or text. An empty cell is an empty text, and an
  error for a number.
- Inputs and results are numbers, whole numbers, text and Booleans. Use a named test for lists, records and optional values.
- A table without rows, an unknown column, a missing input or a value of the wrong type is an error.

## Comparing numbers

`=` compares exactly, so `0.1 + 0.2 = 0.3` is false. State a tolerance for computed or measured numbers.

| Check that … | Holds when |
|---|---|
| *a* = *b* ± *t* | abs(a − b) ≤ t |
| *a* is within *t* of *b* | abs(a − b) ≤ t |
| *a* is within *p*% of *b* | abs(a − b) ≤ p/100 × abs(b) |
| a row with one or both tolerances | abs(a − b) ≤ max(tolerance, relative_tolerance × max(abs(a), abs(b))) |
| is_close(*a*, *b*, *t*, *r*) | abs(a − b) ≤ max(t, r × max(abs(a), abs(b))) |

- The limits are inclusive. Floating-point rounding applies to the difference itself.
- A tolerance that is negative, infinite or not a number is an error.
- Two whole numbers are compared exactly, also above 2^53, where a floating-point number would round them. A percentage counts
  as it is written, so 129 is within 29% of 100. Between numbers with decimals, the usual rounding applies.
- Two equal infinities are close. A NaN is close to nothing.
- A percentage of zero is zero, so use `±` when the expected value may be zero.
- `is_close` uses `0.0` and `1e-9` when you leave out its last two values. A function of your own with that name wins.

## Expected errors

`Check that f(0.0) raises "message".` passes when the call raises an `Error` with exactly that message. It fails when the call
succeeds, when the message differs, and when the program stops for another reason, such as a division by zero or a failed
`assert`. Several such checks can be in one test. Raise your own error with `Raise "message".` or
`stop with the error "message"`.

## Running tests

| Command | Effect |
|---|---|
| `algodown check SPEC` | checks the document, its data and its tests; runs nothing |
| `algodown test SPEC --list` | lists the tests; runs nothing |
| `algodown test SPEC` | runs the tests on the document's `language:`, or else on C |
| `algodown test SPEC --target c python javascript` | runs them on each target |
| `algodown test SPEC --filter TEXT` | runs the tests whose name contains the text |
| `algodown test SPEC --json` | writes [one JSON report](../algodown/schema/test-results-v1.schema.json) for all targets |

- Tests run in the order of the document, then the companion's, then the Output comparison, which `--filter Output` selects.
- The exit status is 0 only if every selected test passed on every target. A filter that matches nothing, a missing
  toolchain and a document error all fail.
- The JSON report has a result for each test and target, and an `errors` list for whatever kept tests from running.
- Up to 100 tests share a program. After a failure the next test starts in a new process. Tests that use native code,
  arguments or standard input always have a process of their own.
- `run` and `build` leave tests and their data out, and don't need the files that only tests read.

## Libraries and host programs

`build --library` writes a module with your functions and without your tests. Python, TypeScript, Go and Rust have library
output.

```sh
algodown/build/algodown build docs/examples/v02/statistics.md --library --target python -o algodown/build/stats
cd algodown/build/stats
python3 -c 'import observations as o; print(o.positive_mean())'
```

This prints `3.0`. Publish the document, its companion and its CSV files next to the library if others should be able to
repeat the checks.

[This host program](examples/v02/host/analyze.py) builds [a tested library](examples/v02/host/braking.md), reads a CSV file,
rejects results that can't be right, and writes a new CSV file. It starts the compiler as a separate process with a list of
arguments, so no shell interprets a file name. The same division works in other languages: the document holds the
computation, and the host holds files, networks and processes.

## Migration from 0.1

Nothing changes until you add the version line, and you don't have to migrate.

1. Run `algodown test` on the 0.1 document and keep its output.
2. Run `algodown check SPEC --as-0.2`. It reads the document as 0.2 without changing it, and lists the headings whose meaning
   would change.
3. Fix what it reports. These are the usual changes:

   | In 0.1 | In 0.2 |
   |---|---|
   | `## Tests` and `## Test: name` are documentation | They are tests. Use backticks for plain words. |
   | Steps under a subheading of Main or of a function run with it | They are documentation. Move them above the subheading. |
   | A `Function:` heading is documentation | It declares a function |
   | `## Data` holds a pipeline | It holds a dataset. Keep pipelines in 0.1. |

4. Add `algodown: 0.2` and run `algodown test` on the same targets. The output should be the same.
5. Add tests. `algodown fmt` renumbers their steps too.

Shader and `parallel_range` programs can use 0.2 headings, but not tests, datasets or library output.

## Status and limits

The [target table](targets.md#source-02-preview) has the results for each pack.

| Feature | Status |
|---|---|
| Heading ownership, expressions, equations, constants tables | Implemented and verified on 26 targets |
| Named tests, tables, CSV cases, companions, tolerances, expected errors | Implemented and verified on 26 targets |
| `--list`, `--filter`, JSON reports | Implemented and verified |
| Units: checking and conversion | Implemented with limitations: no temperature offsets, uncertainties or units in text |
| Datasets | Implemented with limitations: 256 KiB, simple column types |
| CSV data at run time | Implemented with limitations: the whole file is read into memory as text |
| External code in fences | Implemented and verified on 26 targets |
| External code in linked files | Implemented and verified on C and Python; tried on JavaScript, TypeScript, Ruby, Rust and Go |
| Library output | Implemented for Python, TypeScript, Go and Rust. The other 22 ordinary targets are planned before the 0.2 release |
| Tests in shader and `parallel_range` programs | Unsupported |
| JSON, Excel, Parquet and database sources | Unsupported; use native code or the host program |
| `## Tool:` for running separate programs | Unsupported. It was proposed, and needs a permission model first. |
| Imports between documents | Not implemented, except for companion tests. Planned before the 0.2 release |
| Handling a file that can't be read or written | Not implemented: it ends the program. Planned before the 0.2 release |
| Editor support | Not implemented. Planned for 0.3 |
| Windows | Verified on [20 targets](targets.md#source-02-preview). To repeat it, follow [these steps](../algodown/README.md#verify-source-02-on-windows) |

An object's list, dictionary or set beside a call that changes it, as in `total(b.xs, b.grow())`, works in most places. Inside
a branch of a conditional expression, a comprehension or a lambda it is an error on every target but Python:
`c can't use a list, dict or set here next to a call that changes one`. Store the call's result in a variable first.

**Differences from the original proposal.** `is within 1% of` measures the percentage from the expected value. A dataset is
part of the program and not read when it runs. Untyped data is text, and types are never guessed from the values.
