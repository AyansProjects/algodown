# The Algodown language

A spec is a UTF-8 Markdown file. Prose explains the program, headings name its parts, and numbered English steps
or fenced `algodown` blocks say what it does. Numbered English steps are a fixed grammar written in English form.
Open-ended English is rejected.

This page is the working reference. The exact rules are in the [English grammar](english-grammar.md), the
[source grammar](../algodown/schema/grammar.md) and the [program semantics](semantics.md). New here? Start with the
[tutorial](tutorial.md).

- [A document](#a-document)
- [English steps](#english-steps): [functions](#a-function), [steps](#steps), [values](#values), [types](#types)
- [Classes, records, interfaces and enums](#classes-records-interfaces-and-enums)
- [Functions, constants and native code](#functions-constants-and-native-code)
- [Fenced code](#fenced-code)
- [Built-in functions and methods](#built-in-functions-and-methods)
- [Input, arguments and files](#input-arguments-and-files)
- [Copying and sharing](#copying-and-sharing)
- [Vectors and matrices](#vectors-and-matrices)
- [Numerical profiles](#numerical-profiles)
- [Standard library](#standard-library)

## A document

Name the file with any ending you like. The examples use `.md`, which GitHub and most editors show as formatted
Markdown.

A spec starts with front matter:

```markdown
---
project: my_project      # required: lowercase letters, digits, underscores
algodown: 0.1            # optional source format
version: 1.4             # optional project metadata
language: c              # optional default target
profile: exact           # optional numerical profile
use: linalg, matlab      # optional standard library modules
---
```

| Section | Part | Purpose |
|---|---|---|
| `## Class: Name` | program | a class (reference type) |
| `## Abstract class: Name` | program | a class that can't be created, with abstract methods |
| `## Record: Name` | program | an immutable value type |
| `## Interface: Name` | program | method signatures |
| `## Enum: Name` | program | named constants |
| `## Functions` / `## Function: name` | program | functions |
| `## Host Functions` | program | functions for the C host on GLSL and HLSL |
| `## Constants` | program | named constant values |
| `## Main` | program | the statements the program runs |

Under `## Output`, put the text the program should print in a fenced block. `algodown test` compares the two. An
uncaught `Error` in Main prints `error: message` to standard error and exits with status 1.

### Source compatibility

The default is `algodown: 0.1`. Omitting the key selects 0.1. Opt in to the
[0.2 preview](algodown-0.2.md) for heading ownership, functions as equations, typed data, units and tests in the
document. `algodown check SPEC --as-0.2` shows what [migrating](algodown-0.2.md#migration-from-01) would change. The
compiler rejects repeated or unsupported versions on the declaration line. The `version` key belongs to your
project. To pin a spec, save its expected output, add `algodown: 0.1` to the front matter and run `algodown check` and
`algodown test`. Alpha releases may break compatibility.

## English steps

### A function

```markdown
## Function: gcd

| input | type         |
|-------|--------------|
| a     | whole number |
| b     | whole number |

Gives a whole number.

> Euclid's algorithm.

1. While *b* ≠ 0:
   1. Let *r* be *a* mod *b*.
   2. Set *a* to *b*.
   3. Set *b* to *r*.
2. Return *a*.
```

- The **input table** has the columns `input`, `type` and optionally `default`. A method's `self` is not listed.
- **Gives ...** is the return type; `Gives nothing.` for none.
- `Changes *xs*.` marks an input the function may change (`Mut[...]`).
- `For any type T.` makes it generic; `It is static.` and `It is abstract.` mark methods.
- A **blockquote** is the function's description (its docstring).
- The **steps** are a numbered list. A step ends with a period, or with a colon when steps of its own follow,
  indented under it.
- In `## Functions`, a class, a record, an interface or a `## Native:` section, each function is a `###`
  heading followed by the same parts. A function whose name is one of the section words (`main`,
  `functions`, `constants`) has its heading in backticks: ``### `main` ``.

Names are in *italics*; `*max value*` is the variable `max_value`. Functions and classes are called with
plain words: `is prime(*n*)`, `Point(1, 2)`, `Color.RED`. Methods are called with a dot: `*s*.upper()`.

### Steps

| English | Code |
|---|---|
| `Let *x* be 0.` | `x = 0` |
| `Let *xs*, list of whole numbers, be [].` | `xs: list[int] = []` |
| `Let *a*, *b* be 1, 2.` | `a, b = 1, 2` |
| `Set *x* to *x* + 1.` / `Set item 1 of *xs* to 5.` | `x = x + 1` / `xs[0] = 5` |
| `Increase *t* by 2.` `Decrease`, `Multiply`, `Divide` (`, rounding down` for `//=`), `Reduce *t* mod 3.`, `Raise *t* to the power 2.` | `t += 2`, `-=`, `*=`, `/=`, `//=`, `%=`, `**=` |
| `If *n* < 2, return false.` | `if n < 2: return False` |
| `If C:` … `Otherwise, if D:` … `Otherwise:` … | `if` / `elif` / `else` |
| `While C:` | `while C:` |
| `For *i* from 1 to *n*:` (both ends included), `from *n* down to 1`, `in steps of 2` | `for i in range(1, n + 1):` |
| `For each *x* in *xs*:` / `For each *k*, *v* in *d*.items():` | `for x in xs:` |
| `Repeat 3 times:` | `for _ in range(3):` |
| `Stop the loop.` / `Go on to the next *x*.` | `break` / `continue` |
| `Return *a*.` / `Return.` | `return a` / `return` |
| `Print *a*, *b*.` / `Print an empty line.` | `print(a, b)` / `print()` |
| `Append *x* to *xs*.`, `Add`, `Remove … from`, `Discard … from`, `Extend *xs* with *ys*.`, `Insert *x* into *xs* at position 1.`, `Sort *xs*.`, `Reverse *xs*.`, `Clear *xs*.` | `xs.append(x)`, … `xs.insert(0, x)` |
| `Call *acct*.deposit(5.0).` | `acct.deposit(5.0)` |
| `Write *text* to the file *path*.` | `write_text(path, text)` |
| `Check that C; otherwise stop with "..."`. | `assert C, "..."` |
| `Stop with the error "...".` | `raise Error("...")` |
| `Try:` … `If that fails with error *e*:` … | `try:` … `except Error as e:` |
| `Depending on *c*:` with `In case Color.RED:` … `In case anything else:` | `match` / `case` |
| `Do nothing.` | `pass` |
| `▷ a comment` (a step of its own, or at the end of a step) | `# a comment` |

### Values

| English | Code |
|---|---|
| `item 1 of *xs*`, `item *i* of *xs*` (items count from 1) | `xs[0]`, `xs[i - 1]` |
| `the last item of *xs*`, `item 2 from the end of *xs*` | `xs[-1]`, `xs[-2]` |
| `items 2 to 4 of *xs*` (both ends), `items 3 to the end of *xs*` | `xs[1:4]`, `xs[2:]` |
| `the first 3 items of *xs*`, `the last 3 items of *xs*`, `all but the last 2 items of *xs*` | `xs[:3]`, `xs[-3:]`, `xs[:-2]` |
| `character 1 of *s*`, `characters 2 to 4 of *s*` | `s[0]`, `s[1:4]` |
| `the value for "a" in *d*` | `d["a"]` |
| `the *price* of *item*` | `item.price` |
| `the length of *xs*` | `len(xs)` |
| `*a* × *b*`, `*a* / *b*`, `⌊*a* / *b*⌋`, `*a* mod *b*`, `*a* ^ 2`, `\|*x*\|` | `a * b`, `a / b`, `a // b`, `a % b`, `a ** 2`, `abs(x)` |
| `=`, `≠`, `<`, `≤`, `>`, `≥`, `is in`, `is not in`, `is nothing`, `is not nothing` | `==`, `!=`, …, `in`, `not in`, `is None` |
| `and`, `or`, `not` | the same |
| `*a* if C, otherwise *b*` | `a if C else b` |
| `*n* as text`, `*s* as a whole number`, `*x* as a number` | `str(n)`, `int(s)`, `float(x)` |
| `a copy of *xs*` | `copy(xs)` |
| `the function that maps *x* to *x* × 2` | `lambda x: x * 2` |
| `the list of *x* ^ 2 for each *x* in *xs* where *x* > 0` | `[x ** 2 for x in xs if x > 0]` |
| `*n* copies of 0` | `[0 for _ in range(n)]` |
| `true`, `false`, `nothing` | `True`, `False`, `None` |
| `[1, 2]`, `(1, "a")`, `{1, 2}`, `{"a" ↦ 1}` | list, tuple, set, dict |
| `"{*n*} items cost {*total* to 2 decimal places}"` (`{{` for a brace) | `f"{n} items cost {total:.2f}"` |
| `"two\nlines"`: `\n`, `\r`, `\t`, `\\`, `\"` inside quotes | the same escapes |
| `the next line of input` (nothing at the end) | `read_line()` |
| `the program arguments` | `arguments()` |
| `the text of the file *path*` | `read_text(path)` |
| `the file *path* exists`, `the file *path* does not exist` | `file_exists(path)`, `not file_exists(path)` |
| `` `xs[::2]` `` | code in backticks: the escape hatch for what has no English yet |

**Maths** goes between dollar signs, in the LaTeX people write in papers: `$\frac{a + b}{2}$`,
`$\lfloor \sqrt{n} \rfloor$`, `$x^2 + 2xy$` (each letter is a name), `$x_i$` (subscripts count from 1),
`$\mathit{rate}$` or `$\text{rate}$` for a longer name, and `\sqrt`, `\exp`, `\ln`, `\log`, `\sin`, `\cos`, `\tan`, `\min`,
`\max`, `\lceil … \rceil`, `|…|`, `\le`, `\ge`, `\ne`. Put what a function applies to in parentheses:
`$\sin(2x)$`.

### Types

| English | Code | Values |
|---|---|---|
| `whole number` | `int` | 64-bit integers |
| `number` | `float` | 64-bit floating point |
| `true or false` | `bool` | `True`, `False` |
| `text` | `str` | Unicode text; length and positions count code points |
| `list of whole numbers` | `list[int]` | a growable list |
| `table from text to number` | `dict[str, float]` | a map in insertion order; keys are `int`, `str`, `bool` or an enum |
| `set of text` | `set[str]` | distinct `int`, `str`, `bool` or enum values, without an order |
| `pair of whole number and text`, `triple of …`, `tuple of …` | `tuple[int, str]` | a fixed group of 2 to 6 values |
| `function from whole number to true or false` | `Callable[[int], bool]` | a lambda or a top-level function |
| `text or nothing` | `str \| None` | an optional value |
| `Shape`, `Stack of T` | `Shape`, `Stack[T]` | your own classes, records, interfaces and enums |

Parentheses group: `table from text to (list of numbers)`. Field tables accept both spellings. `int` converts to
`float` where a float is expected, and a subclass converts to its base class or interfaces.

## Classes, records, interfaces and enums

### Classes

````markdown
## Class: Account extends Base implements Printable, Comparable

| field    | type        | default | rule     |
|----------|-------------|---------|----------|
| owner    | str         |         | required |
| balance  | float       | 0.0     | >= 0     |
| _history | list[float] | []      |          |
````

followed by an ` ```algodown ` block of methods. The header can carry type parameters (`Box[T]`), one base class
(`extends`) and interfaces (`implements`).

- **Fields**: the table's `field` (or `name`) and `type` columns are required; `default` is a literal or a
  constant; `rule` is checked when an object is created and raises an `Error` (`required` means a non-empty
  str). Field names are lowercase; a leading `_` makes a field private to the class and its subclasses.
- **Constructor**: positional, fields without a default first (inherited fields before own ones), then fields
  with a default. `def __post_init__(self)` runs after the fields and rules.
- **Methods** take `self` first; parameters need types; the return type defaults to `None`.
  `@static` makes a static method (called as `Account.open(...)`), `@abstract` with a body of `...` an
  abstract one (only in abstract classes). A method with the same name as a base-class method overrides it
  and must have the same parameter and return types. `super().method(...)` calls the base implementation.
- **Generic methods** declare their own type parameters: `def map[R](self, f: Callable[[T], R]) -> Box[R]`.
  They are allowed only where the call can't go through a base type: not in an interface or abstract class,
  not in a class that has subclasses, and not overriding. (C++, Rust and Go can't dispatch a generic method
  at run time.) Write a generic function, `def describe[R](s: Shape, ...) -> R`, instead.
- **Special methods**: `__str__(self) -> str` (printing), `__eq__(self, other) -> bool` (`==`), `__lt__`,
  `__le__`, `__gt__`, `__ge__` (comparisons), `__add__`, `__sub__`, `__mul__`, `__truediv__` (operators).
  Without `__eq__`, objects of a class compare by identity; without `__str__` they print as
  `Name(field=value, ...)`.

An **abstract class** can't be created and may declare `@abstract` methods, which every concrete subclass implements.

A **record** is a value: its fields can't change after creation, `==` compares fields, and it can't extend or be
extended. It can implement interfaces. Use records for points, money, keys and results.

### Interfaces

Method signatures only, written as `def name(self, x: int) -> str: ...` in an ` ```algodown ` block or as list
items `- name(x: int) -> str` (where `self` is implied). An interface can `extend` other interfaces.
Classes and records implement it, and a value of the class can be used wherever the interface is expected.

````algodown
---
project: interfaces
---

## Interface: Named

- name() -> str

## Interface: Priced extends Named

- price(qty: int) -> float

## Record: Item implements Priced

| field | type  |
|-------|-------|
| title | str   |
| unit  | float |

```algodown
def name(self) -> str:
    return self.title

def price(self, qty: int) -> float:
    return self.unit * qty
```

## Functions

```algodown
def quote(p: Priced, qty: int) -> str:
    return f"{qty} x {p.name()} = {p.price(qty):.2f}"
```

## Main

```algodown
print(quote(Item("pen", 1.25), 4))
```
````

```output
4 x pen = 5.00
```

### Enums

````markdown
## Enum: Color

- RED
- GREEN = 5
- BLUE
````

Members are names, optionally with an int value (otherwise 0, 1, ... continuing from the previous one).
They're used as `Color.RED`, printed as `Color.RED`, and matched with `match`. `c.name` is the member's name as
text (`"RED"`) and `c.value` its number.

## Functions, constants and native code

`## Functions` holds several functions, and `## Function: name` holds one with its prose. A generic function declares
type parameters: `def first[T](xs: list[T]) -> T | None`.

**Default values and keyword arguments.** A parameter can have a default, `def area(w: float, h: float = 1.0)`,
and any call (of a function, method, static method or constructor) can name its arguments:
`area(2.0, h=3.0)`, `Point(x=1, y=2)`. Apply these rules when writing a call.

- a default is a literal, a constant or an enum member; for a list or dict write `xs: list[int] | None = None`
  and create it inside (Python would share one list between calls);
- `Mut[...]` parameters have no default;
- an override must keep the defaults of the method it overrides (the call's defaults come from the type it is
  called through);
- keyword arguments that call functions must come in parameter order (languages evaluate arguments in
  different orders);
- built-ins (`print`, `round`, `sorted`, ...) take positional arguments only.

````algodown
---
project: defaults
---

## Enum: Mode

- FAST
- SAFE

## Record: Box

| field | type  | default   |
|-------|-------|-----------|
| label | str   |           |
| scale | float | 1.0       |
| mode  | Mode  | Mode.SAFE |

## Functions

```algodown
def area(w: float, h: float = 1.0, unit: str = "m2") -> str:
    return f"{w * h} {unit}"
```

## Main

```algodown
print(area(2.0), area(2.0, 3.0), area(2.0, unit="ft2"), area(h=4.0, w=1.5))
b = Box("crate", mode=Mode.FAST)
print(b.scale, b.mode, Box(label="tin", scale=0.5).scale)
```
````

```output
2.0 m2 6.0 m2 2.0 ft2 6.0 m2
1.0 Mode.FAST 0.5
```

### Constants

````markdown
## Constants

- PI: float = 3.141592653589793
- GREETING: str = "hello"
````

Names are `UPPER_CASE`; values are literals or built from other constants.

### Native code

Functions written directly in a target language: an old library you aren't converting yet, a hand-tuned
routine, or code the importer couldn't translate. The algodown block declares them (`...` for a body); the
other blocks, tagged with a language, implement them; list items link files instead.

````markdown
## Native: legacy

`checksum` is the version every billing system already uses.

```algodown
def checksum(text: str) -> int: ...
```

```python
def checksum(text: str) -> int:
    total = 0
    for ch in text:
        total = (total * 31 + ord(ch)) % 1000003
    return total
```

```rust
pub fn checksum(text: &str) -> i64 {
    let mut total: i64 = 0;
    for ch in text.chars() { total = (total * 31 + ch as i64) % 1000003; }
    total
}
```

- c: `legacy/checksum.h`
- c: `legacy/checksum.c`
````

- Tags: `python`, `c`, `cpp`, `rust`, `typescript`, `java`, `go`, `csharp`, `swift` (and `py`, `c++`, `rs`,
  `ts`, `cs`). Building for a language the section doesn't implement is an error whose hint shows the exact
  signatures to write in that language.
- Native functions take and return any type except function values; they can't be generic, take `Mut[...]`
  or have defaults. Algodown code calls them like any other function.
- Linked files are paths inside the spec's folder. A symbolic link or junction may point to another place in that
  folder, but building stops if it leads outside. They are copied into the build (Python keeps the folder
  path, other languages get the file next to the generated code). The first file of a language is the one
  the generated code imports or `#include`s; more C and C++ files are compiled along with it.
- In Java, C# and Go, `import`/`using` lines at the top of a block move to the top of the generated file.
- A native function can't be called `main` or `run` outside Python (those are the entry points there).
- Algodown can't check what native code does: keeping the languages' versions in agreement is up to you.

Read the [security model](security-model.md) before you run someone else's native code.

## Fenced code

Algodown is also a statically typed subset of Python syntax, written in ` ```algodown ` blocks. Use one notation per
section.

### Variables

The first assignment declares a variable: `x = 1` (type inferred) or `xs: list[int] = []` (annotated; needed
for empty literals and `None`). Variable names are lowercase. Parameters can be reassigned, except lists and
dicts. `_` names a value the code doesn't use (`for _ in range(3)`) and can't be read. A loop's or a
comprehension's variable must be a new name, not one that already exists where the loop is.

**Loop variables.** A loop gets its own variable: `for i in range(3):` can't reuse a variable `i` that already
exists, because Python would leave the loop's last value in it and the other languages wouldn't. Use a new
name and copy it inside the loop (`for i_i in range(3):` then `i = i_i`) if you need it afterwards.

### Statements

| Statement | Notes |
|---|---|
| `x = e`, `x: T = e`, `obj.field = e`, `xs[i] = e`, `d[k] = e` | assignment |
| `x += e` (also `-=`, `*=`, `/=`, `//=`, `%=`, `**=`) | |
| `if c:` / `elif c:` / `else:` | `c` must be a `bool` |
| `while c:` | |
| `a, b = t` | unpack a tuple (one name per item) |
| `for x in xs:` | over a list, a str (code points) or a dict (keys) |
| `for a, b in pairs:` | over a list of tuples |
| `for k, v in d.items():` / `d.keys()` / `d.values()` | |
| `for i in range(stop)`, `range(start, stop)`, `range(start, stop, step)` | |
| `break`, `continue`, `return e`, `pass` | |
| `assert c, "message"` | a failed assert stops the program |
| `raise Error("message")` | an error the caller can catch |
| `try:` ... `except Error as e:` ... | `e.message`; one handler; no `else`/`finally`; no `return`/`break`/`continue` inside the `try` body |
| `match v:` with `case Color.RED:`, `case Color.A \| Color.B:`, `case _:` | on enums; must cover every member or have `case _` |

### Expressions

- Literals: `1`, `2.5`, `1e-9`, `"text"`, `'text'`, `True`, `False`, `None`, `[1, 2]`, `{"a": 1}`, `{1, 2}`
  (a set; `set()` is the empty one), `(1, "a")` (a tuple).
- f-strings: `f"{name} is {age}"`, with `{x:.2f}` for fixed decimals (at most 20).
- Arithmetic: `+ - * / // % **`; `str + str`, `str * int`, `list + list`.
- Comparisons: `== != < <= > >=` (chains like `0 <= x < 10`), `in`, `not in`, `x is None`, `x is not None`.
- Logic: `and`, `or`, `not`; conditional `a if c else b`.
- Access: `obj.field`, `xs[i]` (negative counts from the end), `xs[a:b]`, `s[i]`, `d[k]`, `Color.RED`.
- Calls: `f(x)`, `obj.method(x)`, `Class(args)`, `Class.static(x)`, `super().method(x)`, and calls of function
  values: `f(x)` for a variable, `self.on_click(x)` for a field, `ops["add"](a, b)`.
- Lambdas: `lambda x: x * 2`, `lambda a, b: a + b`, `lambda: "hi"`; their type comes from where they go (a typed
  variable, a parameter, a field, a list or dict with typed items).
- Tuples: `t[0]` (the index is a constant); `==` and `!=` only. Sets: `x in s`, `a | b`, `a & b`, `a - b`.
- List comprehensions: `[f(x) for x in xs if x > 0]` (one `for`, at most one `if`; over a list, str or
  `range`).
- **Narrowing**: after `if x is not None:` (or `if x is None: return ...`), and inside
  `while x is not None:`, `x` has type `T` instead of `T | None`, until `x` is assigned again. Only variables
  are narrowed; to use a field such as `node.next`, copy it into a variable and check that.

### Tuples, sets and function values

A tuple groups a few values without naming them; a set holds distinct values; a `Callable` holds a function.
Functions are values: pass `double` where a `Callable[[int], int]` is expected, or write a lambda.

````algodown
---
project: functional
---

## Record: City

| field      | type  |
|------------|-------|
| name       | str   |
| population | int   |

## Functions

```algodown
def double(x: int) -> int:
    return x * 2

def apply_all(xs: list[int], f: Callable[[int], int]) -> list[int]:
    return [f(x) for x in xs]

def adder(n: int) -> Callable[[int], int]:
    return lambda x: x + n

def min_max(xs: list[int]) -> tuple[int, int]:
    return min(xs), max(xs)
```

## Main

```algodown
print(apply_all([1, 2, 3], double), apply_all([1, 2, 3], adder(10)))
low, high = min_max([4, 9, 1])
print(low, high)
seen = {"a", "b"}
seen.add("c")
print(sorted(seen), "b" in seen, sorted(seen - {"a"}))
cities = [City("Lyon", 513), City("Oslo", 709), City("Graz", 291)]
by_size = sorted(cities, key=lambda c: c.population, reverse=True)
print([c.name for c in by_size], min(cities, key=lambda c: c.name).name)
for name, pop in [(c.name, c.population) for c in cities]:
    print(name, pop)
```
````

```output
[2, 4, 6] [11, 12, 13]
1 9
['a', 'b', 'c'] True ['b', 'c']
['Oslo', 'Lyon', 'Graz'] Graz
Lyon 513
Oslo 709
Graz 291
```

Not in the language (the checker says so): `*args`, `**kwargs`, nested functions, `global`, `with`, `del`,
imports, bitwise operators, `is` other than with `None`, truthiness (`if xs:`).

**Function values.** Some languages copy the variables a lambda uses, others share them, and Python reads them
when the lambda runs. So a lambda may only use variables that never change after they are set, not set inside
a loop that also makes the lambda, and not `self` (copy a field into a variable first). To collect results from
a lambda, keep them in an object: objects have reference semantics. Function values can't raise errors, be
printed or compared, and can't be the type argument of a generic (`Box[Callable[...]]`).

## Built-in functions and methods

| Function | Meaning |
|---|---|
| `print(a, b, ...)` | print values separated by spaces (strings as they are, other values as `repr`) |
| `parallel sum(*readings*, 4)` | add adjacent pairs of numbers repeatedly using up to four workers. C and C++ only. See [a reproducible parallel sum](#a-reproducible-parallel-sum). |
| `len(x)` | length of a str (code points), list or dict |
| `utf8_byte(text, offset)` | UTF-8 byte at a zero-based offset, as an int, or `-1` outside the string (standalone CPU targets) |
| `utf8_char(code)` | UTF-8 string for a Unicode scalar, or empty for zero, a surrogate, or an out-of-range value (standalone CPU targets) |
| `fail(message)` | Terminates with status 1 and a diagnostic on stderr. It type-checks as `str` in expressions such as `return fail(message)` (standalone CPU targets). |
| `str(x)` | text of any value |
| `repr(x)` | text of a value as `print` shows it inside a list (strings in quotes) |
| `int(x)` | from float (toward zero), bool or str: digits with an optional sign, such as `-42` ([text rules](semantics.md#numbers)) |
| `float(x)` | from int or str: `2.5`, `-7`, `3.5e2`; not `nan`, `inf`, `.5` or `1,000` ([text rules](semantics.md#numbers)) |
| `abs(x)` | absolute value |
| `min(xs)`, `max(xs)`, `min(a, b, ...)`, `max(a, b, ...)` | of numbers or strs |
| `min(xs, key=f)`, `max(xs, key=f)` | the first item with the smallest / largest `f(item)` |
| `sum(xs)` | add numbers left to right, starting at `0` for integers or `0.0` for floats |
| `sorted(xs)` | a sorted copy of a list or set of numbers or strings. Text uses Unicode code-point order. |
| `sorted(xs, key=f, reverse=True)` | sorted by `f(item)` (an int, float or str), largest first with `reverse`; stable |
| `set(xs)`, `set()` | a set of a list's items; an empty set |
| `round(x)` | to the nearest int, halves to even (`round(2.5) == 2`) |
| `round(x, n)` | to n decimals, as a float |
| `copy(x)` | a copy of a list, dict or set (all the way down; objects inside are shared) |
| `sqrt(x)`, `floor(x)`, `ceil(x)` | square root (a float); `floor` and `ceil` give an int |
| `exp(x)`, `log(x)`, `log2(x)`, `log10(x)`, `sin(x)`, `cos(x)`, `tan(x)`, `asin(x)`, `acos(x)`, `atan(x)`, `atan2(y, x)`, `sinh(x)`, `cosh(x)`, `tanh(x)` | floats; see the [standard library](#standard-library) |
| `range(...)` | only in `for` loops and comprehensions |
| `read_line()` | the next line of standard input, without its `\n` or `\r\n`; `None` at the end (CPU targets) |
| `arguments()` | the words after the program's name, a `list[str]` (CPU targets) |
| `read_text(path)` | the whole file, exactly as stored (CPU targets) |
| `write_text(path, text)` | creates or replaces the file with exactly `text`; a statement (CPU targets) |
| `file_exists(path)` | true for a regular file, not a folder (CPU targets) |

**str**: `s.upper()`, `s.lower()`, `s.strip()`, `s.lstrip()`, `s.rstrip()`, `s.startswith(p)`,
`s.endswith(p)`, `s.find(sub)` (index or -1), `s.count(sub)`, `s.replace(old, new)`, `s.split()` (on
whitespace), `s.split(sep)`, `sep.join(items)`.

**list**: `xs.append(x)`, `xs.extend(ys)`, `xs.insert(i, x)`, `xs.pop()`, `xs.pop(i)`, `xs.clear()`,
`xs.reverse()`, `xs.sort()` (numbers or strs), `xs.sort(key=f, reverse=True)`, `xs.index(x)`, `xs.count(x)`,
`xs.remove(x)`.

**dict**: `d.get(k, default)`, `d.keys()`, `d.values()`, `d.pop(k)`, `d.clear()`, and `d.items()` in
`for k, v in d.items():`.

**set**: `s.add(x)`, `s.remove(x)` (stops the program if missing), `s.discard(x)`, `s.clear()`,
`s.update(t)`, `s.union(t)`, `s.intersection(t)`, `s.difference(t)`, `s.issubset(t)`, `s.issuperset(t)`,
`s.isdisjoint(t)`; `len(s)`, `x in s`, `sorted(s)`, `min(s)`, `max(s)`, `sum(s)` (ints).

## Input, arguments and files

| In English | In code | Gives |
|---|---|---|
| `the next line of input` | `read_line()` | `str \| None` |
| `the program arguments` | `arguments()` | `list[str]` |
| `the text of the file *path*` | `read_text(path)` | `str` |
| `Write *text* to the file *path*.` | `write_text(path, text)` | nothing (a statement) |
| `the file *path* exists` | `file_exists(path)` | `bool` |

- Input, arguments and files are UTF-8. Paths are relative to the folder the program runs in, and `/` separates
  folders on every system.
- `read_line()` flushes printed output first, so a prompt shows. It drops the line end, `\n` or `\r\n`, and gives
  nothing at the end of the input.
- A file that can't be read or written stops the program with `error: can't read PATH` or `error: can't write PATH`
  and status 1. An `Error` handler can't catch it, so check with `file_exists` first.
- `algodown run SPEC -- ARG ...` passes the words after `--` to the program.
- On Windows, some languages print `\r\n` and others `\n`. `algodown test` accepts either.
- In GLSL and HLSL programs, keep these calls in the C host.

Some targets differ at the edges. The [known issues](known-issues.md) list each one.

## Copying and sharing

**Objects and values.** Instances of classes are references: assigning one shares it, and a change through
one name is seen through the other. Records, lists and dicts are values. Because most languages share lists
by reference and some copy them, Algodown never lets a list or dict be shared implicitly:

- storing an existing list in another variable, a field or a constructor argument needs `copy(xs)`; returning
  a local list is fine, returning a field needs `copy`;
- a function may change its caller's list or dict only through a `Mut[...]` parameter, and must be given a
  variable or field for it: `def fill(xs: Mut[list[int]]) -> None`;
- a list changed by a call can't also be read in the same statement (`print(xs, xs.pop())`);
- `self` can't be returned, stored or passed on.

````algodown
---
project: sharing
---

## Class: Bag

| field | type      | default |
|-------|-----------|---------|
| items | list[str] | []      |

```algodown
def add(self, item: str) -> None:
    self.items.append(item)
```

## Functions

```algodown
def add_twice(xs: Mut[list[str]], x: str) -> None:
    xs.append(x)
    xs.append(x)
```

## Main

```algodown
a = Bag()
b = a
b.add("apple")
print(len(a.items))
names = ["x"]
saved = copy(names)
add_twice(names, "y")
print(names, saved)
```
````

```output
1
['x', 'y', 'y'] ['x']
```

## Vectors and matrices

Name the dimensions in the input table. In `matrix of numbers with *shops* rows and *items* columns`, each row is a
shop. Using a name twice says that two sizes must match, and the compiler checks it.
[How many jars and bottles?](examples/17_deliveries.md) is a complete example.

| English | Code |
|---|---|
| `matrix of numbers with *m* rows and *n* columns` | `Matrix[m, n]` |
| `vector of *n* numbers` | `Vector[n]` |
| `the matrix *rows*`, `the vector *counts*` | `matrix(rows)`, `vector(counts)` |
| `the matrix product of *a* and *b*` | `matrix_product(a, b)` |
| `the sum of *a* over rows`, `… over columns`, `… over *shops*` | `tensor_sum(a, 0)`, `tensor_sum(a, -1)`, `tensor_sum(a, "shops")` |
| `map each(*v*, the function that maps *x* to *x* × *x*)` | `map_each(v, lambda x: x * x)` |
| `tensor values(*v*)`, `tensor rows(*m*)` | `tensor_values(v)`, `tensor_rows(m)`: fresh lists |

- A sum removes the dimension it adds up. Summing a vector gives a number.
- Construction copies the values. All rows must have the same length. A size known when compiling is checked then,
  and any other when the program runs.
- An empty vector sums to positive zero. `zero matrix(0, 3)` keeps three columns.
- Each dot product starts at positive zero, multiplies in order along the shared dimension and rounds each product
  before adding it.
- The function given to `map each` is one expression with one numeric input.
- Vectors and matrices need a CPU target and the `exact` profile. Broadcasting, batching and direct comparison are
  not supported.

## Numerical profiles

The `exact` profile is the default. It reproduces the written sequence of binary64 operations, so every target
prints the same bytes. It does not promise exact real arithmetic. On C and C++ you can choose `profile: fast` in the
front matter, or `--profile fast` for one command, when small numerical differences are acceptable.

### When the two profiles differ

For `*a* × *b* + *c*` with 1.0000000000000002, 0.9999999999999998 and -1.0:

| Profile | Result | What happened |
|---|---|---|
| exact | `0.0` | The product rounded to 1 before subtracting 1. |
| fast | `-4.930380657631324e-32` | A fused multiply-add kept the small difference until the final rounding. |

`fast` may fuse a product followed by an addition in your own code, and it uses the platform's maths functions in
these ranges. Outside them it uses the same portable routines as `exact`. Neither profile enables `-ffast-math`.

| Function | Range |
|---|---|
| `sin`, `cos` | −1 to 1 radians |
| `exp` | −700 to 700 |
| `log` | 0.5 to 2 |

### Accuracy checks

The [numerical suite](../algodown/tests/profiles.sh) checks sample inputs against these limits. A unit in the last
place (ULP) is the spacing between adjacent binary64 numbers. A composed program has no fixed guarantee.

| Operation | Acceptance criterion |
|---|---|
| Native elementary function | At most 4 ULPs from an independently rounded value in the ranges above |
| Fused multiply-add | At most 1 ULP from a single correctly rounded operation |
| Finite sum with representable absolute magnitude and intermediate results | Absolute error at most ceil(log₂(max(2, n))) × ulp(sum of absolute inputs) |

### A reproducible parallel sum

`Let *total* be parallel sum(*readings*, 4).` adds a list of numbers in pairs, using up to four workers. The fenced
form is `parallel_sum(readings, 4)`. It needs C or C++.

1. Pair neighbours from the left and add the two values in each pair.
2. Carry an unpaired final value forward.
3. Finish the whole level before starting the next.
4. Repeat until one value remains.

The pairs do not depend on the number of workers, so neither does the answer.
[Does the order of addition matter?](examples/16_numerical_profiles.md) traces one. The default build runs serially.
Set `ALGODOWN_OPENMP=1` for `run` or `test` to use an OpenMP compiler.

### Parallel integer loops

In a fenced block on C and C++, `parallel_range` splits an integer sum between threads:

```algodown
total = 0
for i in parallel_range(1, 10001, threads=4):
    total += i * i
print(total)
```

It takes the same bounds as `range`. The body must be one `total += term` that uses integers, `+`, `-` and `*`.
Generate the program with `build -o DIRECTORY` and compile it with `-fopenmp`. Any other build runs the loop serially.

## Standard library

Name modules in the front matter, as in `use: linalg, matlab`, then call their functions like your own. Only the
functions a program calls go into the build. A function your spec defines wins over a library function of the same
name. The modules are [Algodown specs themselves](../algodown/stdlib/).

**Elementary functions** need no `use:`. In the `exact` profile, `exp`, `log`, `log2`, `log10`, `sin`, `cos`, `tan`,
`asin`, `acos`, `atan`, `atan2`, `sinh`, `cosh`, `tanh` and `**` on floats use one portable implementation on every
target. Correct rounding on every input is not established.

### `use: science`

Documents with `algodown: 0.2` have these without `use:`.

| Function | Result |
|---|---|
| `is_close(a, b, absolute_tolerance=0.0, relative_tolerance=1e-9)` | whether two numbers are close; see [comparing numbers](algodown-0.2.md#comparing-numbers) |
| `read_csv(path)` | the records of a CSV file, each a dictionary from column name to text; raises an `Error` for a malformed file |

### `use: linalg`

A vector here is a list of numbers and a matrix a list of rows. Functions leave their inputs unchanged. Indexes
start at 0.

| Function | Result |
|---|---|
| `zeros_vec(n)`, `ones_vec(n)` | a vector of n zeros / ones |
| `zeros_mat(rows, cols)`, `ones_mat(rows, cols)` | a matrix of zeros / ones |
| `eye(n)` | the n-by-n identity matrix |
| `linspace(a, b, n)` | n evenly spaced values from a to b (the last is exactly b) |
| `vadd(a, b)`, `vsub(a, b)`, `vmul(a, b)`, `vdiv(a, b)` | element-wise +, -, *, / of two vectors |
| `vneg(a)`, `vscale(a, s)`, `vshift(a, s)`, `vpow(a, p)` | -a, a*s, a+s, a**p element by element |
| `madd(a, b)`, `msub(a, b)`, `mmul(a, b)`, `mscale(a, s)` | element-wise +, -, * of two matrices; a matrix times s |
| `dot(a, b)` | the dot product |
| `norm(a)` | the Euclidean length |
| `column(m, j)` | column j of a matrix |
| `transpose(m)` | the transpose |
| `matvec(m, v)`, `vecmat(v, m)` | matrix times vector; row vector times matrix |
| `matmul(a, b)` | the matrix product |
| `outer(a, b)` | the outer product |
| `solve(a, b)` | x with a x = b (Gaussian elimination with partial pivoting); raises `Error("matrix is singular")` |
| `cumsum(a)`, `prod(a)`, `mean(a)` | running sums, product, mean |

### `use: matlab`

Helpers for porting MATLAB by hand.

| Function | Result |
|---|---|
| `mround(x)` | MATLAB `round`: halves go away from zero (the language's `round` goes to even) |
| `rem(a, b)` | MATLAB `rem`: the remainder has the sign of a (the language's `%` is MATLAB's `mod`) |
| `colon(start, step, stop)` | MATLAB `start:step:stop` as a list |
| `argmax(a)`, `argmin(a)` | `[m, i] = max(a)` / `min(a)`: the value and its 1-based position, as a tuple |
| `drop_zeros(s)` | `"1.2500"` -> `"1.25"`, `"3.000"` -> `"3"` |
| `pad(s, width)` | s right-aligned in width characters (printf `%5d`) |
| `disp_num(x)`, `disp_vec(a)` | a number / vector the way MATLAB's `disp` shows it |

## Not in this release

Data documents (`## Data`), deployment with `runs on:` or `build --deploy`, `## Model` and `## API` sections, remote data sources, notebooks, `rpc`, `mcp`, managed environments, automatic
conversion of fenced code into English, direct GPU dispatch and NPU execution.
