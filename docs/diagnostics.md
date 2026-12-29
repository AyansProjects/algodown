# Diagnostic gallery

Save an invalid specification under the filename shown. Run the command
from that directory with a built compiler on your path. Compare stdout
with the JSON below, replace the file with the correction and run the
same command again. The failed check exits 1. The corrected check exits 0
and prints `{"version":2,"diagnostics":[]}`.

Use [`--json=v2`](../algodown/schema/diagnostics-v2.schema.json) to get a
stable code for each diagnostic. Plain [`--json`](../algodown/schema/diagnostics-v1.schema.json)
keeps the v1 response. Both versions use one-based line numbers and Unicode
character positions. The end column is exclusive. A one-character range at
the start of a step can identify the line when no precise token is available.
A hint can be null. Review suggested edits and recheck the file after applying them.

Use the code to select a category and the message to explain the particular
failure. Several checks can share a category. Codes retain their meanings
when names, paths, wording or hints change. See the [code index](#code-index).

| Case | Code | Line | Start column |
|---|---|---:|---:|
| [Correct a misspelled name](#1-correct-a-misspelled-name) | `MDC2001` | 8 | 11 |
| [Finish a numbered step](#2-finish-a-numbered-step) | `MDC1200` | 7 | 1 |
| [Add two numbers](#3-add-two-numbers) | `MDC2002` | 8 | 1 |
| [Stay within the integer range](#4-stay-within-the-integer-range) | `MDC2003` | 7 | 1 |
| [Make an independent list](#5-make-an-independent-list) | `MDC2004` | 8 | 1 |
| [Print a set in order](#6-print-a-set-in-order) | `MDC2005` | 8 | 1 |
| [Choose a traversal order](#7-choose-a-traversal-order) | `MDC2006` | 8 | 1 |
| [Complete a fenced expression](#8-complete-a-fenced-expression) | `MDC1300` | 8 | 1 |
| [Use the current fence tag](#9-use-the-current-fence-tag) | `MDC1104` | 7 | 1 |
| [Select a numerical profile](#10-select-a-numerical-profile) | `MDC1103` | 3 | 1 |

## 1. Correct a misspelled name

**`MDC2001` · line 8, column 11** · `spelling.md`

**Invalid specification**

````markdown
---
project: spelling
---

## Main

1. Let *count* be 2.
2. Print *coutn*.
````

```sh
algodown check --json=v2 spelling.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC2001","file":"spelling.md","line":8,"col_start":11,"col_end":16,"severity":"error","message":"unknown name `coutn`","hint":"did you mean `count`?","edits":[{"line":8,"col_start":11,"col_end":16,"replacement":"count"}]}]}
```

**Correction**

Use the declared name. The suggested edit covers only the letters inside the emphasis marks.

````markdown
---
project: spelling
---

## Main

1. Let *count* be 2.
2. Print *count*.
````

## 2. Finish a numbered step

**`MDC1200` · line 7, column 1** · `period.md`

**Invalid specification**

````markdown
---
project: period
---

## Main

1. Print 42
````

```sh
algodown check --json=v2 period.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC1200","file":"period.md","line":7,"col_start":1,"col_end":2,"severity":"error","message":"in \"Print 42\": a step ends with `.` (or `:` before its own steps)","hint":null,"edits":[]}]}
```

**Correction**

End the simple step with a period.

````markdown
---
project: period
---

## Main

1. Print 42.
````

## 3. Add two numbers

**`MDC2002` · line 8, column 1** · `operands.md`

**Invalid specification**

````markdown
---
project: operands
---

## Main

1. Let *total* be 3.
2. Print *total* + "2".
````

```sh
algodown check --json=v2 operands.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC2002","file":"operands.md","line":8,"col_start":1,"col_end":2,"severity":"error","message":"`+` needs numbers, got int and str","hint":"convert with str(...)","edits":[]}]}
```

**Correction**

Remove the quotes to add two whole numbers. Converting the first operand to text would concatenate the digits.

````markdown
---
project: operands
---

## Main

1. Let *total* be 3.
2. Print *total* + 2.
````

## 4. Stay within the integer range

**`MDC2003` · line 7, column 1** · `limit.md`

**Invalid specification**

````markdown
---
project: limit
---

## Main

1. Print 9223372036854775808.
````

```sh
algodown check --json=v2 limit.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC2003","file":"limit.md","line":7,"col_start":1,"col_end":2,"severity":"error","message":"9223372036854775808 doesn't fit in a 64-bit int","hint":null,"edits":[]}]}
```

**Correction**

Use the largest signed 64-bit integer here. The original literal is one greater.

````markdown
---
project: limit
---

## Main

1. Print 9223372036854775807.
````

## 5. Make an independent list

**`MDC2004` · line 8, column 1** · `sharing.md`

**Invalid specification**

````markdown
---
project: sharing
---

## Main

1. Let *items* be [1, 2].
2. Let *other* be *items*.
````

```sh
algodown check --json=v2 sharing.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC2004","file":"sharing.md","line":8,"col_start":1,"col_end":2,"severity":"error","message":"`items` is a list[int]; storing it here would share it","hint":"write copy(items) to store a copy","edits":[]}]}
```

**Correction**

Request a copy explicitly so that later changes to one list leave the other alone.

````markdown
---
project: sharing
---

## Main

1. Let *items* be [1, 2].
2. Let *other* be a copy of *items*.
````

## 6. Print a set in order

**`MDC2005` · line 8, column 1** · `display.md`

**Invalid specification**

````markdown
---
project: display
---

## Main

1. Let *scores* be {3, 1}.
2. Print *scores*.
````

```sh
algodown check --json=v2 display.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC2005","file":"display.md","line":8,"col_start":1,"col_end":2,"severity":"error","message":"a set prints in no fixed order","hint":"print `sorted(scores)`","edits":[]}]}
```

**Correction**

Sort the members before printing so that the output has a defined order.

````markdown
---
project: display
---

## Main

1. Let *scores* be {3, 1}.
2. Print sorted(*scores*).
````

## 7. Choose a traversal order

**`MDC2006` · line 8, column 1** · `iteration.md`

**Invalid specification**

````markdown
---
project: iteration
---

## Main

1. Let *scores* be {3, 1}.
2. For *score* in *scores*:
   1. Print *score*.
````

```sh
algodown check --json=v2 iteration.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC2006","file":"iteration.md","line":8,"col_start":1,"col_end":2,"severity":"error","message":"a set has no order to loop in","hint":"loop over `sorted(scores)`","edits":[]}]}
```

**Correction**

Iterate over a sorted list of the scores.

````markdown
---
project: iteration
---

## Main

1. Let *scores* be {3, 1}.
2. For *score* in sorted(*scores*):
   1. Print *score*.
````

## 8. Complete a fenced expression

**`MDC1300` · line 8, column 1** · `syntax.md`

**Invalid specification**

````markdown
---
project: syntax
---

## Main

```algodown
print(1 + )
```
````

```sh
algodown check --json=v2 syntax.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC1300","file":"syntax.md","line":8,"col_start":1,"col_end":2,"severity":"error","message":"syntax error: invalid syntax","hint":"algodown blocks use Python syntax with type annotations","edits":[]}]}
```

**Correction**

Supply the missing right operand. The reported position marks the affected line.

````markdown
---
project: syntax
---

## Main

```algodown
print(1 + 2)
```
````

## 9. Use the current fence tag

**`MDC1104` · line 7, column 1** · `fence.md`

**Invalid specification**

````markdown
---
project: fence
---

## Main

```mdcode
print(2)
```
````

```sh
algodown check --json=v2 fence.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC1104","file":"fence.md","line":7,"col_start":1,"col_end":2,"severity":"error","message":"```mdcode is the old tag of code blocks","hint":"write ```algodown","edits":[]}]}
```

**Correction**

Label the executable block with `algodown`.

````markdown
---
project: fence
---

## Main

```algodown
print(2)
```
````

## 10. Select a numerical profile

**`MDC1103` · line 3, column 1** · `profile.md`

**Invalid specification**

````markdown
---
project: profile
profile: quick
---

## Main

1. Print 42.
````

```sh
algodown check --json=v2 profile.md
```

**Exact stdout**

```json
{"version":2,"diagnostics":[{"code":"MDC1103","file":"profile.md","line":3,"col_start":1,"col_end":2,"severity":"error","message":"unknown numerical profile `quick`","hint":"write profile: exact or profile: fast","edits":[]}]}
```

**Correction**

Choose the `exact` profile for this calculation.

````markdown
---
project: profile
profile: exact
---

## Main

1. Print 42.
````

## Code index

These identifiers are assigned by the compiler at the error site or by
the phase that rejected the input. The [v2 schema](../algodown/schema/diagnostics-v2.schema.json)
lists the accepted values. Keep a fallback for unfamiliar codes when
upgrading a client. A command-line usage error exits 2 and prints usage
on stderr. It has no diagnostic object.

| Code | Category |
|---|---|
| `MDC1001` | Input file could not be read |
| `MDC1002` | Scalar frontend rejected the input |
| `MDC1100` | Document structure or metadata |
| `MDC1101` | Missing or invalid project name |
| `MDC1102` | Unsupported source version |
| `MDC1103` | Invalid or duplicate numerical profile |
| `MDC1104` | Wrong code fence tag |
| `MDC1200` | Numbered English section could not be translated |
| `MDC1300` | Invalid syntax in a code block |
| `MDC2000` | Other language check failed |
| `MDC2001` | Unresolved name in an expression |
| `MDC2002` | Invalid operands for arithmetic |
| `MDC2003` | Integer literal outside the signed 64-bit range |
| `MDC2004` | Storing a collection would share it |
| `MDC2005` | Printing a set would expose its order |
| `MDC2006` | Iterating a set would expose its order |
| `MDC2007` | More than one Main section |
| `MDC3000` | Incompatible target or numerical profile |
| `MDC3100` | Data or unsupported section failed validation |
| `MDC3200` | Invalid platform or deployment selection |

## Reproduce the checks

From the repository root, use a built compiler and Python 3 for the gallery.
The second command also requires an installed `jsonschema` with Draft 2020-12
support.

```sh
python3 -B algodown/tests/diagnostics.py
python3.11 -B algodown/tests/diagnostics.py --schema
```

## Source 0.2 tests

Structural errors use MDC1100. Type and dimensional errors use the checker's codes. Dataset and CSV errors use MDC3100 and
name the file, line, record and column.

`test --json` has [its own schema](../algodown/schema/test-results-v1.schema.json). A failed test has one of these categories.

| `category` | The test failed because |
|---|---|
| `assertion` | a check did not hold; `check`, `expected` and `actual` show it |
| `error` | the program raised an error or stopped |
| `incomplete` | none of its checks ran |
| `output` | the program printed something other than `## Output` |
| `build` | the test's program could not be generated or compiled |

`errors` lists what kept tests from running at all, such as a type error, a missing file or toolchain, and a filter that
matches nothing. Such a run has `"success": false`.
