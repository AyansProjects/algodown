# Program semantics

1. Choose a [target](../README.md#target-tiers) and start with the default `exact` profile.
2. Guard an increment before adding one if you want to handle overflow yourself.
3. Put the expected answer under `## Output`. Run the same specification and compare the bytes for each target.

These rules govern programs in the alpha. They apply equally to [numbered English](english-grammar.md)
and fenced code after translation. The [executable fixture](#executable-fixture) and
[negative cases](../algodown/tests/semantics.sh) are part of the contract. The fixture
passed locally on macOS, Windows and, for C, Linux, with GNU Octave or MATLAB for `matlab`.

The [additional C checks](../algodown/tests/semantics.sh) cover combining
marks, tuple equality, class references inside copied lists, user-defined
equality, optional narrowing in the alternative branch and fatal faults.

## Numbers

**Integers.** A whole number ranges from −9,223,372,036,854,775,808 through
9,223,372,036,854,775,807 inclusive. An out-of-range literal is an error.
In a Tier 1 full-language program, each evaluated integer addition, subtraction,
multiplication, floor division, power, negation and absolute value must fit.
This includes intermediate results and augmented assignments. On overflow,
stop with status 1 and report `error: integer overflow` on standard error.
Do not produce a value or enter an `Error` handler. To recover, check the
operands first and raise an explicit `Error` as in `bump` below.

For integer `sum`, start at zero and check each addition in list order.
Sum sets in ascending order so that the same intermediate values are checked.
Negating the minimum integer or floor-dividing it by −1 overflows. Its
remainder modulo −1 is zero. See the [boundary probe](#overflow-probe).

Keep constant declarations and conversions within range. This runtime rule
covers the full-language backends. For scalar-only generation, native code
and other tiers, keep all arithmetic in range as well.

**Floating-point sums.** For `sum` on a list of floats, begin with positive
`0.0` and add each element from left to right, rounding after each addition.
An empty list returns `0.0`. For `[1e16, 1.0, -1e16]` the first addition of
a unit is lost to rounding, so the result is `0.0`. Use the separate
[pairwise operation](language.md#a-reproducible-parallel-sum)
when you want adjacent pairs added first.

**Mixed comparisons.** When comparing an integer and a float, convert the
integer to binary64 first. For example, `9007199254740993 == 9007199254740992.0`
is true because the conversion loses the low bit. Two integers are compared
directly. Keep both operands as integers for identifiers and exact counts.

**Division.** `/` produces a binary64 quotient. `//` takes the floor, and
`%` gives the corresponding remainder. For integers with nonzero divisor
`b`, write `a = b × (a // b) + (a % b)`. A nonzero remainder has the
sign of the divisor. For example, −7 divided by 2 gives floor −4 and remainder 1.
A zero divisor, including either sign of floating zero, is fatal for
division, floor division and remainder. An `Error` handler cannot resume it.

**Floating point.** A number is IEEE 754 binary64 with 53 significant bits
for normal values. Round to nearest with ties to even. Preserve signed zero.
Positive and negative zero compare equal. In ordinary binary64 arithmetic
finite overflow gives signed infinity. Subtracting an infinity from itself
gives NaN. NaN compares unequal even to itself and makes ordered comparisons
false. Use `inf`, `-inf` and `nan` for their printed forms. Do not rely on
a NaN payload. The explicit zero-divisor rule takes priority over floating
arithmetic. Library domain errors such as `log(-1.0)` stop execution.
See the [floating-point cases](../algodown/conformance/floating_point.md).

**Numbers from text.** `int(text)` and `float(text)` (`as a whole number`,
`as a number`) read a number written as school mathematics writes it, the
same on every target. A whole number is an optional `+` or `-` and the digits
0 to 9: `42`, `-7`, `+3`. A number may add a decimal point with digits on
both sides, and standard form as calculators show it: `2.5`, `-0.75`,
`3.5e2`, `1E-9`. Spaces, tabs and line breaks around the number are ignored.
Anything else stops the program: `nan`, `inf` and `infinity` (not numbers),
`.5` and `5.` (write `0.5` and `5`), `1,000` and `1 000` (a separator reads
differently across countries), programming forms such as `1_000` and `0x10`,
and other scripts' digits. So does a whole number outside the 64-bit range
or a number too large for binary64. A number too small for binary64 rounds
toward zero. The checker rejects such text when it is written in the spec.
Data pipelines read `int` and `number` fields of a CSV file by the same rule
on every engine, so `4.0` in an `int` column stops the pipeline at its row;
an empty field is still a missing value.

## Text and collections

**Strings.** Source and text interchange use UTF-8. A string is a sequence
of Unicode code points. Length and positions count those points, including
each combining mark separately. The string `aé😀` has length 3. English
`character 2` and fenced index `[1]` both select `é`. Fenced negative indices
count back from the end, starting at −1. English ranges include the final
position. Fenced slices exclude the upper bound. See the
[English fixture](english-grammar.md#expressions-in-use) and [I/O fixture](../algodown/conformance/input_output.md).

**Text order and display.** Compare strings lexicographically by Unicode
code point, with the shorter string first when one is a prefix. This rule
also applies to sorting, minimum, maximum and text keys. For example,
fullwidth A (U+FF21) sorts before 😀 (U+1F600). There is no locale-specific
collation or normalization.

Printing a string directly gives its text. For `repr` and strings inside
containers, use single quotes unless only a double quote avoids escaping.
Escape backslash, the chosen quote, newline, carriage return and tab.
Private-use characters such as U+E000 remain literal. See the
[executable boundary cases](../algodown/tests/portable_values.md).

**Order.** Lists and tuples preserve element order. Dictionaries traverse
keys in insertion order. Updating an existing key keeps its position.
Sorting is stable, so equal keys preserve input order. `min` and `max` return
the first of equal values and replace a value only with one that is strictly
less (or greater). So `min(-0.0, 0.0)` is `-0.0` and NaN never replaces a
value. Sets contain distinct
members with no observable iteration order. Direct printing or iteration
is a checker error. Sort a set to obtain an ordered list.

**Copying and aliasing.** A class variable refers to an object. Assigning
it to another name shares the object. Records have value semantics.
Do not implicitly share a mutable list or dictionary by assigning it to
another name. Use `copy` to obtain independent container storage. Copying
a container does not clone class instances. A function must declare a
parameter it changes with `Changes` or `Mut[...]`. The caller sees those
changes. See [nested copies](../algodown/conformance/regressions.md)
and [linked objects](../algodown/conformance/linked_structures.md).

**Equality.** Compare numbers by numeric value, strings by code-point
sequence and booleans by truth value. Lists and tuples must have the same
length and equal corresponding elements. Records compare fields by value.
Dictionaries compare key/value associations independent of insertion order.
Sets compare membership. Class equality defaults to identity. If the
type defines an accepted equality operator, use that operator.
See [operator cases](../algodown/conformance/generic_calls_and_operators.md).

## Control and failures

**Evaluation order.** Execute steps in document order. Evaluate operands
and supplied positional arguments from left to right, once each.
`and` stops at a false operand and `or` stops at a true operand.
A conditional evaluates the condition first and only the selected branch.
Chained comparisons stop on failure and evaluate a shared operand once.
In the fixture, the digits accumulated by `mark` must be `1236`.
See the [evaluation order cases](../algodown/conformance/evaluation_order.md).

An operand keeps the value it had when it was read: in `f(c.n, c.next())`,
a change that `next` makes to `n` does not reach the first argument. A list,
dictionary or set is the exception, because the operand is the container
itself: in `f(b.xs, b.grow())`, `f` sees what `grow` added. Outside Python,
a 0.2 document can't write such a call inside a branch of a conditional
expression, a comprehension or a lambda; the error asks for a variable.
See the [cases with reads](../algodown/conformance/evaluation_state.md) and
[cases with one object](../algodown/conformance/shared_state.md).

**Assignment.** An assignment evaluates its value, then the object and index
of its target, once each. `+=` and its relatives evaluate the target first and
use the value it had then. See the
[assignment cases](../algodown/conformance/assignment_order.md). A loop's
variable may be given a new value, which lasts until the next step. See the
[loop variable cases](../algodown/conformance/loop_variables.md).

**Range loops.** `for i in range(start, stop, step)` evaluates its bounds once,
in that order, before the first step. A zero step stops the program with
`error: range() step must not be zero`. A new value given to `i` in the body
lasts until the next step, which takes the range's next value. Changing a
variable used as a bound does not change the range. A range near the end of
int64 ends where Python's does: no step wraps around. See the
[range loop cases](../algodown/conformance/range_loops.md) and the
[cases at the int64 limits](../algodown/conformance/range_limits.md).

**Error propagation.** A raised `Error` abandons the current computation
and propagates through calls to the nearest enclosing handler. Run that
handler once, then resume after the whole construct. An uncaught `Error`
must report its message on standard error and exit with status 1.
Fatal faults, including integer overflow, division by zero, failed assertions, invalid indices
and absent keys, bypass these handlers and stop the program.
See [nested handlers](../algodown/conformance/try_and_constants.md).

**Optionals.** An optional is either absent (`nothing` or `None`) or a value
of its declared type. Test presence before using the underlying type.
The true branch of `x is not None` and false branch of `x is None` establish
presence for the local name. A reassignment invalidates the old proof.
Do not infer a general right-operand narrowing rule for compound conditions.
The compiler rejects `x is not None and x > 0` for an optional integer parameter.

## Numerical profiles

Use `exact` when omitted. A single valid CLI override selects the profile
for that invocation. In exact mode, binary64 multiplication and addition
round separately. Preserve the written order of an ordinary summation loop.
The name describes the sequence of operations, without promising exact real
arithmetic. Compare ordinary test output byte for byte in either profile.
See the [rounding example](language.md#when-the-two-profiles-differ)
and the [numerical test suite](../algodown/tests/profiles.sh).

## Permitted differences

| Targets | Permitted difference and limit |
|---|---|
| `c`, `cpp` full backends | Only these accept `fast`. They may fuse eligible products and additions and use native `sin` and `cos` on [−1, 1], `exp` on [−700, 700] and `log` on [0.5, 2]. The [sample acceptance limits](language.md#accuracy-checks) are 4 ULP for these native functions and 1 ULP for a fused operation. No tolerance applies to ordinary stdout. |
| `go`, `java`, `javascript`, `matlab`, `python`, `rust`, `typescript` | Require `exact`. Reject `fast`. Scalar generators also require `exact`. |
| `python` | A division by zero is reported in the words of the Python that runs the program, such as `error: division by zero`. The other Tier 1 targets (`c`, `go`, `java`, `javascript`, `matlab`, `rust`, `typescript`) report `integer modulo by zero`. All must stop with status 1 and no computed result. |

No other difference in defined program behavior is permitted. An unlisted
difference is a bug and blocks release if observed in a flagship example. Target
availability and target-specific native code are separate from these rules.

### Overflow probe

Run `a = 9223372036854775807` followed by `print(a + 1)`. Every
Tier 1 target must stop with status 1, empty stdout and `error: integer overflow`.
The endpoint cases also require valid
results at both limits, including `(-2) ** 63` and the minimum modulo −1.

## Executable fixture

The first two lines of expected output check both limits and the guard.
The remaining lines test floor arithmetic, rounding, nonfinite values,
Unicode, order, equality, copying, evaluation, identity, optionals and
stable sorting. The companion script separately checks the out-of-range
literal, invalid sharing, set restrictions, reassignment, uncaught errors,
overflow, zero divisors and profile selection.

````algodown
---
project: behavior
---

## Class: Counter

| field | type | default |
|---|---|---|
| n | int | 0 |

```algodown
def mark(self, digit: int) -> int:
    self.n = self.n * 10 + digit
    return digit
```

## Record: Point

| field | type |
|---|---|
| x | int |

## Functions

```algodown
def bump(x: int) -> int:
    if x == 9223372036854775807:
        raise Error("overflow")
    return x + 1

def add_one(xs: Mut[list[int]]) -> None:
    xs.append(1)

def read(x: int | None) -> int:
    if x is not None:
        return x + 1
    return 0
```

## Main

```algodown
hi = 9223372036854775807
lo = -hi - 1
print(lo, bump(hi - 1))
try:
    print(bump(hi))
except Error as e:
    print(e.message)
print(-7 // 2, -7 % 2, 7 / 2)
big = float("9007199254740992.0")
print(big + 1.0 == big, 0.1 + 0.2, -0.0 == 0.0)
huge = float("1e308")
infinity = huge * huge
bad = infinity - infinity
print(infinity, -infinity, bad, bad == bad, bad < 0.0)
s = "aé😀"
print(len(s), s[1], s[-1], s[1:3])
d = {"z": 2, "a": 0}
d["z"] = 5
for k in d:
    print(k, d[k])
print(sorted({3, 1, 3}), [2, 1] == [1, 2], Point(2) == Point(2))
print({"a": 1, "b": 2} == {"b": 2, "a": 1}, {2, 1} == {1, 2})
xs = [3]
saved = copy(xs)
add_one(xs)
print(xs, saved)
a = Counter()
b = a
print(a.mark(1), a.mark(2))
print(0 < a.mark(3) < 4)
print(False and a.mark(4) > 0, True or a.mark(5) > 0)
print(a.mark(6) if True else a.mark(7))
print(b.n, a == b, a == Counter())
print(read(None), read(4))
print(sorted(["ba", "ab", "ff"], key=lambda t: len(t)))
```

## Output

```text
-9223372036854775808 9223372036854775807
overflow
-4 1 3.5
True 0.30000000000000004 True
inf -inf nan False False
3 é 😀 é😀
z 5
a 0
[1, 3] False True
True True
[3, 1] [3]
1 2
True
False True
6
1236 True False
0 5
['ba', 'ab', 'ff']
```
````

With the compiler and packs built, run from the repository root.

```sh
sh algodown/tests/semantics.sh --tier1
sh algodown/tests/profiles.sh
```

## Source 0.2

These rules apply only to documents with `algodown: 0.2`. The compiler turns equations, unit factors, datasets and tests into
the same typed operations as other code, so all full-language packs share their meaning.

- A unit conversion multiplies or divides a `number` once, by a factor or by its reciprocal, with ordinary rounding.
- Each use of a dataset gives a new list, in the order of the rows.
- A comparison with a tolerance evaluates each operand once. [Comparing numbers](algodown-0.2.md#comparing-numbers) has the
  formulas.
- Tests run in document order. A test passes when it ends normally and at least one of its checks ran. A failed check stops
  the process, so no `except` can catch it. The next test starts in a new process.
- Tests that passed may share a process. Algodown programs have no global variables, so one test can't change another's
  values. Tests with native code, arguments or standard input never share one.
- `## Output` is compared with a separate run of Main.
