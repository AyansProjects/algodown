"""Documents for v02.py: (what it checks, the document after its front matter, the outcome, more files).

The outcome is "ok" when `check` accepts it and every test passes, "fails: TEXT" when it is accepted and a test fails
with TEXT in the report, or "error: TEXT" when `check` rejects it with TEXT in the message.
"""

SQUARE = """## Function: square

| input | type |
|---|---|
| x | number |

Gives a number.

"""
DEFINED = SQUARE + "Defined by *x* × *x*.\n\n"
ONE = "## Test: one\n\n1. Check that 1 = 1.\n\n"
TABLE = "| x | expected |\n|---|---|\n| 2 | 4 |\n\n"
HALF = """## Functions

```algodown
def half(x: float) -> float:
    if x < 0:
        raise Error("negative")
    return x / 2.0
```

"""


# Under a test, none of these would run, whatever stands around the words.
SKIPPED = [
    "- [x] Check that 1 = 2.", "* [ ] Check that 1 = 2.", "+ [X] check that 1 = 2", "- **Check that 1 = 2.**", "- **Check** that 1 = 2.",
    "- *Check that* 1 = 2.", "- __Check that 1 = 2.__", "- ~~Check that 1 = 2.~~", "- `Check that 1 = 2.`", "- Check\n  that 1 = 2.",
    "- Check  that 1 = 2.", "- ✅ Check that 1 = 2.", "- ☐ Check that 1 = 2.", "- [Check that 1 = 2.](x.md)", "- 1. **Check that 1 = 2.**",
    "- Cases\n  - [x] Check that 1 = 2.", "- Cases\n  **Check that 1 = 2.**", "- **assert 1 == 2**", "- [x] Assert that 1 = 2.",
    "assert 1 == 2", "**Check that 1 = 2.**", "[x] Check that 1 = 2.", "Check\nthat 1 = 2.", "✅ Check that 1 = 2.", "Words here.\n**Check that 1 = 2.**",
    "> Check that 1 = 2.", "> **Check that 1 = 2.**", "> - [x] Check that 1 = 2.", "> 1. Check that 1 = 2.", "<b>Check that 1 = 2.</b>",
    "<div>\nCheck that 1 = 2.\n</div>", "### Check that 1 = 2", "### **Check that** 1 = 2",
    "- [x] **assert** 1 == 2", "- `assert` 1 == 2", "**assert**(1 == 2)", "- [x] Check\u00a0that 1 = 2.", "Check\u202f\u2009that 1 = 2.",
    "- Check&nbsp;that 1 = 2.", "&check; Check that 1 = 2.", "- <b>Check</b> that 1 = 2.", "- Check <b>that</b> 1 = 2.",
    "1\\. Check that 1 = 2.", "2: Check that 1 = 2.", "a) Check that 1 = 2.", "- a. Check that 1 = 2.", "(iii) Check that 1 = 2.", "![x](y.png) Check that 1 = 2.",
    "Check that 1 = 2.\n---", "Check that 1 = 2.\n===", "## Check that 1 = 2",
    "### More\n\n1. Check that 1 = 2.", "### More\n\nCheck that 1 = 2.", "### More\n\n#### Deeper\n\n- [ ] Check that 1 = 2.",
    "### More\n\n```algodown\nassert 1 == 2\n```",
]
PROSE = [
    "- This shows the first case.", "- **assert**", "- assertions are useful", "- Check: that is enough.", "e.g. check that it holds", "- a) Nothing here.", "- 24 checks that matter", "- `assert_close` is another name.", "- Checks that the sum is right.", "- Check the table that follows.", "**Note:** we check that 1 = 1.",
    "> Checking that numbers agree is hard.", "<!-- Check that 1 = 2. -->", "<!--\nCheck that 1 = 2.\n-->", "### Checks",
    "### Why\n\nThe sum is right.\n\n1. Start with one.\n2. Add one.",
    "```python\n# Check that the input is positive.\n```", "- [x] Reviewed", "- [ ]", "- ", "> ", "**", "- `", "- [x", "- <b",
]

# Text that Markdown shows as a part of a step is one, or it is an error.
BELOW = [
    ("1. Print 1.\nPrint 2.", "error: part of the step"), ("1. Print 1.\n\n## Test: a\n\n1. Check that 1 = 1.\nand 2 = 3.", "error: part of the step"),
    ("1. Print 1.\n  Print 2.", "error: part of the step"),
    ("1. Print 1.\n\tPrint 2.", "error: part of the step"), ("1. Print 1.\n\n\tPrint 2.", "error: part of the step"),
    ("1. Print 1.\nPrint 2.\n2. Print 3.", "error: part of the step"), ("1. If 1 = 1:\n\t1. Print 2.\n\t   Print 3.", "error: part of the step"),
    ("1. Print 1,\n   2.", "ok"), ("1. Print 1.\n\n2. Print 2.\n\nA note.", "ok"), ("1. Print 1.\n<!-- a note -->", "ok"),
    ("1. If 1 = 1:\n\t1. Print 2.\n\t2. Print 3.\n2. Print 4.", "ok"),
]

# A part of a whole number is exact too, for the percentage as it is written.
SHARES = [
    ("-1 is within 100% of 9007199254740995", "fails: "), ("0 is within 100% of 9007199254740993", "ok"),
    ("is_close(-1, 9007199254740995, 0.0, 1.0)", "fails: "), ("is_close(0, 9007199254740995, 0.0, 1.0)", "ok"),
    ("129 is within 29% of 100", "ok"), ("130 is within 29% of 100", "fails: "), ("71 is within 29% of 100", "ok"), ("70 is within 29% of 100", "fails: "),
    ("1003 is within 0.3% of 1000", "ok"), ("1004 is within 0.3% of 1000", "fails: "), ("157 is within 57% of 100", "ok"),
    ("9223372036854775807 is within 200% of -9223372036854775807", "ok"), ("9223372036854775807 is within 200% of -9223372036854775806", "fails: "),
    ("-9223372036854775807 is within 199.99999999999997% of 9223372036854775807", "fails: "),
    ("9223372036854775807 is within 1000000000000000000% of 1", "fails: "), ("1 is within 1e30% of 0", "fails: "),
    ("9223372036854775807 is within 1e20% of 11", "ok"), ("9223372036854775807 is within 0% of 9223372036854775807", "ok"),
    ("9223372036854775807 is within 0.00000000000000001% of 9223372036854775806", "fails: "),
    ("9223372036854775807 is within 0.00000000000000002% of 9223372036854775806", "ok"),
]

# A rule for whole numbers is exact, also where a floating-point number is not.
LARGE = [
    ("0..9007199254740992", "9007199254740993", "error: breaks the rule"), ("0..9007199254740992", "9007199254740992", "ok"),
    ("< 9007199254740992", "9007199254740991", "ok"), ("> 9007199254740992", "9007199254740993", "ok"),
    (">= -9007199254740992", "-9007199254740993", "error: breaks the rule"), ("> 0.5", "9223372036854775807", "ok"),
    ("0..9007199254740993", "1", "error: 9007199254740992"), ("0..9223372036854775807", "9223372036854775807", "ok"),
    ("0..9223372036854775807", "-1", "error: breaks the rule"), ("<= 9223372036854775807", "1", "ok"), ("< 9223372036854775807", "1", "error: leave out"),
    ("0..99999999999999999999", "1", "error: leave out"), ("<= -9223372036854775807", "0", "error: too large"),
    ("<= -9223372036854775807", "-9223372036854775807", "error: too large"), ("-9223372036854775808..-9223372036854775807", "0", "error: too large"),
    ("<= 9223372036854775807.0", "9223372036854775807", "ok"), (">= 9223372036854775807", "1", "error: leave out"),
    ("0..9007199254740995.0", "9007199254740996", "error: 9007199254740992"), ("0..9007199254740992.0", "9007199254740993", "error: breaks the rule"),
    ("<= 9007199254740995.5", "9007199254740996", "error: rounded"), ("< 0.99999999999999999999", "1", "error: rounded"),
    (">= .5", "1", "ok"), (">= .5", "0", "error: breaks the rule"), ("-.5...5", "0", "ok"), ("<= 5.", "5", "ok"), ("<= 4.5", "4", "ok"), ("<= 4.5", "5", "error: breaks the rule"), ("-1.5..1.5", "-2", "error: breaks the rule"), (">= -9223372036854775808", "-9223372036854775808", "ok"),
]


def quantity(name, inputs, result, body):
    rows = "".join(f"| {n} | {t} | {u} |\n" for n, t, u in inputs)
    unit = f" in {result}" if result else ""
    return f"## Function: {name}\n\n| input | type | unit |\n|---|---|---|\n{rows}\nGives a number{unit}.\n\n{body}\n\n"


CASES = [
    # A. Headings own what is under them.
    ("title that is a keyword", "# Functions\n\n" + DEFINED + "### Tests\n\n" + TABLE, "ok"),
    ("title Tests", "# Tests\n\n" + ONE, "ok"),
    ("prose with the names of pipeline sections", "# Lab\n\n## Environment\n\nPython 3.\n\n## API\n\nSee.\n\n" + ONE, "ok"),
    ("Main under a subject", "# P\n\n## Motion\n\n#### Main\n\n1. Print 1.\n\n" + ONE, "ok"),
    ("Main in a function", "## Function: f\n\n### Discussion\n\n#### Main\n\n1. Print 2.\n", "error: Main"),
    ("two Mains", "## Main\n\n1. Print 2.\n\n## Main\n\n1. Print 3.\n", "error: Main"),
    ("empty Main", "## Main\n\nWords.\n", "error: Main has nothing to run"),
    ("Main with a block of another language", "## Main\n\n```python\nprint(1)\n```\n", "error: Main has nothing to run"),
    ("old fence tag", "## Main\n\n```weft\nprint(1)\n```\n", "error: weft"),
    ("depth jump", "# T\n\n#### Function: f\n\nGives a number.\n\nDefined by 1.0.\n\n###### Test: a\n\nCheck that f() = 1.0.\n", "ok"),
    ("documentation inside a group's function",
     "## Functions\n\n### square\n\n| input | type |\n|---|---|\n| x | number |\n\nGives a number.\n\n1. Return *x* × *x*.\n\n"
     "#### Derivation\n\n1. Return 7.\n\n#### Examples\n\nWords.\n\n#### Tests\n\n" + TABLE, "ok"),
    ("headings in other blocks", "````markdown\n## Main\n1. Bad.\n````\n\n> ## Main\n\n- ## Main\n\n" + ONE, "ok"),
    ("heading in backticks", "## `Main`\n\n1. Bad prose.\n\n" + ONE, "ok"),
    ("spaces in a function's name", "## Function: linear search\n\nGives a number.\n\nDefined by 1.0.\n\n"
     "## Tests: linear search\n\n| expected |\n|---|\n| 1 |\n", "ok"),
    ("a function and a group's function are the same",
     "## Function: a\n\nGives a number.\n\nDefined by 1.0.\n\n## Functions\n\n### a\n\nGives a number.\n\n1. Return 2.0.\n", "error: `a`"),

    # B, C. No declared check is skipped.
    ("false step", "## Tests\n\n### Impossible\n\n1. Check that 1 = 2; otherwise stop with \"must fail\".\n", "fails: must fail"),
    ("false step without a message", "## Test: a\n\n1. Check that 1 = 2.\n", "fails: expected: 2"),
    ("false sentence", "## Test: a\n\nCheck that 1 = 2.\n", "fails: actual: 1"),
    ("false block", "## Test: a\n\n```algodown\nassert 1 == 2\n```\n", "fails: a: failed"),
    ("false function-local test", DEFINED + "### Test: a\n\nCheck that square(2.0) = 5.0.\n", "fails: square / a: failed"),
    ("false row", DEFINED + "### Tests\n\n| x | expected |\n|---|---|\n| 2 | 5 |\n", "fails: inputs: x = 2.0"),
    ("check in a bulleted list", ONE + "- Check that 1 = 2.\n", "error: bulleted list"),
    *((f"check that would be skipped: {text!r}", ONE + "\n" + text + "\n", "error: run") for text in SKIPPED),
    *((f"prose about checks: {text!r}", ONE + "\n" + text + "\n", "ok") for text in PROSE),
    ("bold check in Main", "## Main\n\n1. Print 1.\n\n**Check that 1 = 2.**\n", "error: never run"),
    ("bold check in a function", ONE + "## Function: f\n\n**Check that 1 = 2.**\n\nGives a number.\n\nDefined by 1.0.\n", "error: never run"),
    ("check in a block of another language", ONE + "```python\nassert 1 == 2\n```\n", "error: isn't run"),
    ("second check in a paragraph", "## Test: a\n\nCheck that 1 = 1.\n\nCheck that 1 = 2.\n", "error: number the steps"),
    ("check inside a paragraph", ONE + "Also:\nCheck that 1 = 2.\n", "error: inside a paragraph"),
    ("check in Main's text", "## Main\n\n1. Print 1.\n\nCheck that 1 = 2.\n", "error: not a step"),
    ("caught assertion", "## Test: a\n\n```algodown\ntry:\n    assert False\nexcept Error as e:\n    print(e.message)\nassert True\n```\n",
     "fails: a: failed"),

    # E, F, G. Rows are independent, and nothing empty passes.
    ("empty test", "## Test: a\n\nWords.\n", "error: checks nothing"),
    ("empty group", "## Tests\n\nWords.\n", "error: no tests"),
    ("unnamed test", "## Test:\n\nCheck that 1 = 1.\n", "error: name"),
    ("test without a check", "## Test: a\n\n1. Print 1.\n", "error: no checks"),
    ("table without rows", DEFINED + "### Tests\n\n| x | expected |\n|---|---|\n", "error: no rows"),
    ("loop that never runs", "## Test: a\n\n1. For each *i* from 1 to 0:\n   1. Check that *i* = 1.\n", "fails: none of the test's checks ran"),
    ("same name twice", ONE + ONE, "error: one"),
    ("same name in two groups", "## Class: A\n\n| field | type |\n|---|---|\n| x | number |\n\n### Test: v\n\nCheck that A(1.0).x = 1.0.\n\n"
     "## Class: B\n\n| field | type |\n|---|---|\n| x | number |\n\n### Test: v\n\nCheck that B(1.0).x = 1.0.\n", "ok"),
    ("table and steps in one test", DEFINED + "### Tests\n\n" + TABLE + "Check that square(1.0) = 1.0.\n", "error: not several"),

    # Tables of cases.
    ("columns in any order", HALF + "## Tests: half\n\n| expected | x |\n|---|---|\n| 1 | 2 |\n", "ok"),
    ("unknown column", HALF + "## Tests: half\n\n| x | y | expected |\n|---|---|---|\n| 2 | 1 | 1 |\n", "error: y"),
    ("missing input", HALF + "## Tests: half\n\n| expected |\n|---|\n| 1 |\n", "error: x"),
    ("no expected value", HALF + "## Tests: half\n\n| x |\n|---|\n| 1 |\n", "error: expected"),
    ("expression in a cell", HALF + "## Tests: half\n\n| x | expected |\n|---|---|\n| 1+1 | 1 |\n", "error: 1+1"),
    ("result and error together", HALF + "## Tests: half\n\n| x | expected | error |\n|---|---|---|\n| 1 | 1 | no |\n", "error: not both"),
    ("table of an unknown function", HALF + "## Tests: haf\n\n| x | expected |\n|---|---|\n| 2 | 1 |\n", "error: did you mean `half`"),
    ("inputs named like special columns",
     "## Function: f\n\n| input | type |\n|---|---|\n| case | whole number |\n| expected | whole number |\n\nGives a whole number.\n\n"
     "Defined by *case* + *expected*.\n\n### Tests\n\n| input.case | input.expected | expected |\n|---|---|---|\n| 1 | 2 | 3 |\n", "ok"),
    ("function without a result", "## Functions\n\n```algodown\ndef f(x: int) -> None:\n    print(x)\n```\n\n## Tests: f\n\n"
     "| x | expected |\n|---|---|\n| 1 | 1 |\n", "error: gives no result"),

    ("a function and a constant with one name", "## Constants\n\n- RATE: int = 2\n\n## Functions\n\n```algodown\ndef RATE() -> int:\n    return 1\n```\n",
     "error: `RATE` is already the name of a constant"),
    ("a function and a class with one name", "## Class: Item\n\n| field | type |\n|---|---|\n| n | whole number |\n\n"
     "## Functions\n\n```algodown\ndef Item(n: int) -> int:\n    return n\n```\n", "error: `Item` is already the name of a class"),
    ("a constant that is defined twice", "## Constants\n\n- RATE: int = 2\n- RATE: int = 3\n", "error: constant `RATE` is defined twice"),
    ("a constant and an enum with one name", "## Enum: LEVEL\n\n- LOW\n- HIGH\n\n## Constants\n\n- LEVEL: int = 2\n",
     "error: `LEVEL` is already the name of an enum"),

    # K. Numbers.
    ("on the limit", "## Test: a\n\n1. Check that 0.0 = 0.25 ± 0.25.\n2. Check that 99.0 is within 1% of 100.0.\n", "ok"),
    ("message after a tolerance", "## Test: a\n\n1. Check that 1.0 = 1.5 ± 0.1; otherwise stop with \"far\".\n", "fails: far"),
    ("zero tolerance", "## Test: a\n\nCheck that 0.0 = 0.01 ± 0.0.\n", "fails: tolerance"),
    ("large whole numbers that differ by one", "## Test: a\n\nCheck that 9007199254740993 = 9007199254740992 ± 0.5.\n", "fails: tolerance"),
    ("large whole numbers within one", "## Test: a\n\nCheck that 9007199254740993 = 9007199254740992 ± 1.\n", "ok"),
    ("large whole numbers and a percentage", "## Test: a\n\nCheck that 9007199254740993 is within 0% of 9007199254740992.\n", "fails: "),
    *((f"whole numbers: {text}", f"## Test: a\n\nCheck that {text}.\n", expected) for text, expected in SHARES),
    ("large whole numbers and is_close", "## Test: a\n\nCheck that is_close(9007199254740993, 9007199254740992, 0.1, 0.0).\n", "fails: difference: 1"),
    ("large whole numbers and is_close, near", "## Test: a\n\nCheck that is_close(9007199254740993, 9007199254740992).\n", "ok"),
    ("large whole numbers within a tolerance", "## Test: a\n\nCheck that 9007199254740993 is within 0.1 of 9007199254740992.\n", "fails: difference: 1"),
    ("an is_close of the document", "## Function: is close\n\n| input | type |\n|---|---|\n| a | number |\n| b | number |\n\nGives true or false.\n\n"
     "Defined by *a* = *b*.\n\n## Test: a\n\nCheck that is_close(1, 1).\n", "ok"),
    ("a power that no unit has", quantity("f", [("x", "number", "m")], "m", "Defined by *x* ^ 4294967297."), "error: out of range"),
    ("a negative power that no unit has", quantity("f", [("x", "number", "m")], "m", "Defined by *x* ^ -4294967297."), "error: out of range"),
    ("products that no unit has", quantity("f", [("x", "number", "m")], "m", "1. Let *a0* be *x*.\n" + "".join(
        f"{i + 1}. Let *a{i}* be *a{i - 1}* / (1 / *a{i - 1}*).\n" for i in range(1, 41)) + "42. Return *x*."), "error: out of range"),
    ("nested unit powers", quantity("far", [("x", "number", "(" * 8 + "m^12" + ")^12" * 8)], "m", "Defined by *x*."),
     "error: unknown unit"),
    *((f"text below a step: {text!r}", "## Main\n\n" + text + "\n", expected) for text, expected in BELOW),
    ("negative tolerance", "## Test: a\n\nCheck that 1.0 = 1.0 ± -0.1.\n", "error: can't be negative"),
    ("negative tolerance that is computed", "## Test: a\n\n1. Let *t* be -0.5.\n2. Check that 1.0 = 1.0 ± *t*.\n", "fails: zero or a positive number"),
    ("exact equality stays exact", "## Test: a\n\nCheck that 0.1 + 0.2 = 0.3.\n", "fails: actual: 0.30000000000000004"),
    ("signed zero", "## Test: a\n\nCheck that -0.0 = 0.0.\n", "ok"),
    ("the document's own is_close", "## Functions\n\n```algodown\ndef is_close(a: int, b: int) -> bool:\n    return a == b\n```\n\n"
     "## Test: a\n\n1. Check that is_close(1, 1).\n2. Check that 1.0 = 1.05 ± 0.1.\n", "ok"),

    # L. Expected errors.
    ("the right error", HALF + "## Test: a\n\n1. Check that half(-1.0) raises \"negative\".\n2. Check that half(-2.0) raises \"negative\".\n", "ok"),
    ("another error", HALF + "## Test: a\n\nCheck that half(-1.0) raises \"other\".\n", "fails: actual: 'negative'"),
    ("no error", HALF + "## Test: a\n\nCheck that half(1.0) raises \"negative\".\n", "fails: no error"),
    ("a crash is not an expected error", "## Test: a\n\n1. Let *n* be 0.\n2. Check that abs(1 mod *n*) raises \"integer modulo by zero\".\n", "fails: a: failed"),
    ("the brief's Raise step", "## Function: f\n\nGives a number.\n\n1. If true:\n   1. Raise \"no\".\n2. Return 1.0.\n\n### Test: a\n\nCheck that f() raises \"no\".\n", "ok"),

    # Definitions.
    ("equation on several lines", SQUARE + "$$\nsquare(x) = x^2\n$$\n\n### Tests\n\n" + TABLE, "ok"),
    ("equation in LaTeX", SQUARE + "$$\\text{square}(x) = \\frac{x^3}{x} \\cdot \\sqrt{1}$$\n\n### Tests\n\n" + TABLE, "ok"),
    ("equation of another function", SQUARE + "$$other(x) = x$$\n", "error: `$$square(...) = ...$$`"),
    ("two definitions", SQUARE + "Defined by *x*.\n\n1. Return *x*.\n", "error: two definitions"),
    ("explanatory equation", "$$s = vt$$\n\n" + DEFINED + "### Theory\n\n$$x = \\int y$$\n\n### Tests\n\n" + TABLE, "ok"),
    ("asterisk as multiplication", SQUARE + "Defined by *x* * 2.0.\n", "error: write × to multiply"),

    # Units.
    ("grams to kilograms", quantity("f", [("m", "number", "g")], "kg", "Defined by *m*.") + "## Test: a\n\nCheck that f(9.0) = 0.009.\n", "ok"),
    ("speed in km/h", quantity("e", [("m", "number", "g"), ("v", "number", "km/h")], "J", "Defined by 0.5 × *m* × *v*^2.").replace(": e", ": energy")
     + "## Test: a\n\nCheck that energy(2000.0, 36.0) = 100.0 ± 0.000001.\n", "ok"),
    ("root of an area", quantity("side", [("area", "number", "cm^2")], "m", "Defined by sqrt(*area*).") + "## Test: a\n\nCheck that side(10000.0) = 1.0.\n", "ok"),
    ("root with the wrong unit", quantity("side", [("area", "number", "m^2")], "s", "Defined by sqrt(*area*)."), "error: dimensions"),
    ("sum of mass and time", quantity("f", [("m", "number", "kg"), ("t", "number", "s")], "", "Defined by *m* + *t*."), "error: dimensions"),
    ("input without a unit", quantity("f", [("x", "number", "m"), ("y", "number", "")], "m", "Defined by *x* + *y*."), "error: no stated unit"),
    ("sine of a length", quantity("f", [("x", "number", "m")], "1", "Defined by sin(*x*)."), "error: dimensions"),
    ("temperature with an offset", quantity("f", [("x", "number", "°C")], "K", "Defined by *x*."), "error: use K"),
    ("unknown unit", quantity("f", [("x", "number", "furlong")], "m", "Defined by *x*."), "error: unknown unit"),
    ("unit of a text", quantity("f", [("x", "text", "m")], "m", "Defined by 1.0."), "error: only numbers"),
    ("constant with a unit", "## Constants\n\n| name | value | unit |\n|---|---|---|\n| GRAVITY | 9.81 | m/s² |\n\n"
     + quantity("w", [("m", "number", "g")], "N", "Defined by *m* × *GRAVITY*.") + "## Test: a\n\nCheck that w(1000.0) = 9.81 ± 0.000001.\n", "ok"),
    ("sum in a loop", quantity("total", [("xs", "list of numbers", "m")], "m",
     "1. Let *t* be 0.0.\n2. For each *x* in *xs*:\n   1. Increase *t* by *x* × *x*.\n3. Return *t*."), "error: dimensions"),

    # J. Data. The same rules hold for tables and files.
    ("untyped data is text", "## Data: d\n\n| id |\n|---|\n| 001 |\n\n## Test: a\n\n1. For each *r* in *d*:\n   1. Check that *r*.id = \"001\".\n", "ok"),
    ("optional value", "## Data: d\n\n| column | type |\n|---|---|\n| a | number or nothing |\n\n| a |\n|---|\n| 1 |\n| |\n\n## Test: a\n\n"
     "1. Let *n* be 0.\n2. For each *r* in *d*:\n   1. If *r*.a is nothing, increase *n* by 1.\n3. Check that *n* = 1.\n", "ok"),
    ("schema without data", "## Data: d\n\n| column | type |\n|---|---|\n| a | number |\n", "error: without data"),
    ("bad rule", "## Data: d\n\n| column | type | rule |\n|---|---|---|\n| a | number | big |\n\n| a |\n|---|\n| 1 |\n", "error: unknown rule"),
    ("rule that a value breaks", "## Data: d\n\n| column | type | rule |\n|---|---|---|\n| a | number | > 0 |\n\n| a |\n|---|\n| -1 |\n", "error: a"),
    *((f"large whole number under the rule {rule}", "## Data: d\n\n| column | type | rule |\n|---|---|---|\n| a | whole number | " + rule
       + " |\n\n| a |\n|---|\n| " + value + " |\n", expected) for rule, value, expected in LARGE),
    ("record rule that no number can hold", "## Record: R\n\n| field | type | rule |\n|---|---|---|\n| a | whole number | <= 9007199254740993 |\n",
     "error: 9007199254740992"),
    ("file that is missing", "## Data: d\n\nFrom `absent.csv`.\n", "error: absent.csv"),
    ("file outside the folder", "## Data: d\n\nFrom `../d.csv`.\n", "error: ../d.csv"),
    ("absolute path", "## Data: d\n\nFrom `/etc/hosts`.\n", "error: /etc/hosts"),
    ("fixture used by production code", "## Function: f\n\nGives a whole number.\n\nDefined by the length of *d*.\n\n## Tests\n\n### Data: d\n\n"
     "| a |\n|---|\n| 1 |\n\n### t\n\nCheck that f() = 1.\n", "error: d"),
    ("CSV data at run time", "## Test: a\n\n1. Call write_text(\"v02-run.csv\", \"a,b\\n1,2\\n\").\n2. Let *rows* be the CSV data from \"v02-run.csv\".\n"
     "3. Check that the length of *rows* = 1.\n4. Check that the value for \"b\" in item 1 of *rows* = \"2\".\n", "ok"),

    # External code.
    ("mapping table", "## External: f\n\n| input | type |\n|---|---|\n| x | number |\n\nGives a number.\n\n| language | implementation |\n|---|---|\n"
     "| Python | `f.py` |\n| C | `f.h` |\n| C | `f.c` |\n\n### Test: a\n\nCheck that f(1.0) = 2.0.\n", "ok",
     {"f.py": "def f(x):\n    return x + 1.0\n", "f.h": "double f(double x);\n", "f.c": "#include \"f.h\"\ndouble f(double x) { return x + 1.0; }\n"}),
    ("implementation that is missing", "## External: f\n\nGives a number.\n\n- python: `none.py`\n", "error: none.py"),
    ("implementation outside the folder", "## External: f\n\nGives a number.\n\n- python: `../f.py`\n", "error: ../f.py"),
    ("external without a signature", "## External: f\n\n- python: `f.py`\n", "error: typed signature", {"f.py": ""}),

    # What only the scalar generators build.
    ("scalar feature beside tests", ONE + "## Main\n\n```algodown\nt = 0\nfor i in parallel_range(0, 9):\n    t += i\nprint(t)\n```\n",
     "error: `parallel_range` can't be used together with tests"),
]

# A CSV file for `half` in HALF, and what `check` says about it ("" when it is accepted).
FILES = [
    (b"x,expected\n2,1\n", ""),
    (b"x,expected\r\n2,1\r\n", ""),
    (b"\xef\xbb\xbfx,expected\n2,1", ""),
    (b"x,expected\n2,1\n\n", ""),
    (b'case,x,expected\n"a, ""b""\nc",2,1\n', ""),
    (b"x,expected\n2e0,1.0\n", ""),
    (b"", "empty"),
    (b"x,expected\n", "no rows"),
    (b"x,x,expected\n1,2,3", "x"),
    (b"x,,expected\n1,2,3", "column"),
    (b'x,expected\n"1,0', "never closed"),
    (b"x,expected\n1,0,3", "2"),
    (b"x,expected\n1", "2"),
    (b"x,expected\n1,1+1", "1+1"),
    (b'x,expected\n1,"2"x', "quot"),
    (b'x,expected\n1,2"', "quot"),
    (b"x,expected\n\n1,2\n", "blank"),
    (b"x,expected\n1,NaN", "NaN"),
    (b"x,expected\n1,inf", "inf"),
    (b"x,expected\n1,1e999", "1e999"),
    (b"x,expected\n1,\n", "expected"),
    (b"x,expected\n\xff,1\n", "UTF-8"),
    (b"x,expected,tolerance\n2,1,-1", "negative"),
    (b'case,x,expected\n"two\nlines",1,oops', "c.csv:3"),
]
