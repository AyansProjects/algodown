# Numbered English grammar

Numbered English steps are a fixed grammar written in English form. Open-ended English is rejected.

1. Give the document a project name. Put actions under `## Main`.
2. Name variables in italics. For example, `Let *count* be 0.` introduces a whole number.
3. End an action with a period. End a block header with a colon and indent its children.

````algodown
---
project: positions
---

## Main

1. Let *items* be ["red", "blue"].
2. For *i* from 1 to 2:
   1. Print *i*, item *i* of *items*.

## Output

```text
1 red
2 blue
```
````

Read the [source grammar](../algodown/schema/grammar.md) for document structure
and [semantics](semantics.md) for values and errors. The [language](language.md#english-steps) page
pairs common phrases with fenced equivalents. The [language checks](../algodown/tests/english-grammar.sh)
run the complete examples below and compare rejected inputs with the diagnostic text.

## Reading the grammar

Quoted terminals are literal. A comma between productions means sequence,
brackets mean optional, braces mean repetition, and a vertical bar separates
choices. Whitespace separates words. A quoted comma is punctuation in the input.
Use the capitalization shown. Step verbs accept ASCII case variants. Names
retain case. Use lower case for type words, connectors and `or` between cases.

### Lines and scope

- Start the outer list at the left margin. A marker consists of ASCII digits,
  a dot or a closing parenthesis and at least one whitespace character. An
  outer list set in by one to three spaces, or a number followed directly by
  its sentence, is an error. A marker's numeric value does not change order. Indentation determines nesting. Tabs
  advance to the next multiple of four. Dedent to the enclosing level for a sibling.
- A continuation line starts with spaces and reaches the content column of
  the preceding marker. Its trimmed words join the step with a space. Blank
  lines can separate list items. An unindented prose line ends the list.
- `▷` introduces a comment through the end of the logical step. A string or
  a backtick span protects a literal comment marker.
  A comment can occupy a numbered step. Place terminal punctuation before
  a trailing comment.
- Attach `Otherwise` to an immediately preceding `If` or conditional
  alternative at the same depth. Intervening comments are allowed.
  Inline branches contain one simple action. Block alternatives allow
  `Otherwise if` with or without the comma after `Otherwise`. Inline alternatives
  require the comma. A plain alternative ends the chain.
- Pair `Try` with its following `If that fails` handler. A named handler binds an
  error with a `message` field. `Depending on` takes only indented `In case`
  blocks. Cover the enum or end with `In case anything else:`. Separate
  alternatives with commas or the word `or`.
- Range bounds are inclusive when reachable. `down to` negates the step.
  Use a positive magnitude. Omitting it means one. A loop label after
  `Go on to the next` or `Skip to the next` is descriptive text: words and
  italic names, without a condition or a second action. Both continue
  the innermost loop. They do not select an outer loop. `Stop the loop`
  breaks that loop. `Return` belongs inside a routine.

## English steps

```ebnf
steps       = step, { step } ;
step        = marker, ( comment | sentence, ".", [ comment ]
            | header, ":", [ comment ], indented(steps) ) ;
marker      = digits, ("." | ")"), whitespace ;
comment     = "▷", rest-of-line ;
sentence    = simple | "If", value, ",", simple
            | "Otherwise,", [ "if", value, "," ], simple ;
simple      = "Let", bindings, "be", values
            | "Let", variable, ",", type, ",", "be", value
            | "Set", destinations, "to", values
            | ("Increase" | "Decrease" | "Multiply"), destination, "by", value
            | "Divide", destination, "by", value, [ ", rounding down" ]
            | "Reduce", destination, "mod", value
            | "Raise", destination, "to the power", value
            | "Return", [ values ] | "Print", ( values | "an empty line" )
            | "Call", call | "Do nothing" | "Stop the loop"
            | ("Go on to the next" | "Skip to the next"), [ loop-label ]
            | "Write", value, "to the file", value
            | collection-action | error-action | code-line | double-quoted-string ;
collection-action = ("Append" | "Add"), value, "to", receiver
            | ("Remove" | "Discard"), value, "from", receiver
            | "Extend", receiver, "with", value
            | "Insert", value, "into", receiver, "at position", value
            | ("Sort" | "Reverse" | "Clear"), receiver ;
error-action = "Stop with the error", value | "Stop with", error-value
            | "Check that", value, [ "; otherwise stop with", value ] ;
header      = "If", value | "Otherwise", [ "," ], [ "if", value ]
            | "While", value | "Repeat", value, "times"
            | "For", [ "each" ], variables, iterator
            | "Try" | "If that fails", [ "with", [ "an" | "the" ], "error", variable ]
            | "Depending on", value | "In case", ( patterns | "anything else" ) ;
iterator    = "in", value | "from", value, [ "down" ], "to", value,
              [ [ "," ], "in steps of", value ] ;
patterns    = pattern, { ("," | "or"), pattern } ;
pattern     = enum-name, ".", member-name ;
variable    = "*", phrase, "*" ;
bindings    = variable, ( { ",", variable } | { "and", variable } ) ;
variables   = variable, { ("," | "and"), variable } ;
destinations = destination, { ",", destination } ;
destination = variable | field | item | lookup | assignable-code ;
receiver    = value ;
field       = "the", variable, "of", operand | primary, ".", word ;
item        = ("item" | "character"), value, [ "from the end" ], "of", operand ;
lookup      = "the value for", value, "in", operand ;
values      = value, { ",", value } ;
value       = disjunction, [ "if", disjunction, [ "," ], "otherwise", value
            | "copies of", value ] ;
disjunction = conjunction, { "or", conjunction } ;
conjunction = negation, { "and", negation } ;
negation    = "not", negation | comparison ;
comparison  = union, { comparator, union | "is", [ "not" ], "nothing" } ;
comparator  = "=" | "==" | "≠" | "!=" | "<" | "≤" | "<=" | ">" | "≥" | ">="
            | "is in" | "is not in" ;
union       = intersection, { "∪", intersection } ;
intersection = sum, { "∩", sum } ;
sum         = product, { ("+" | "-" | "−" | "∖"), product } ;
product     = unary, { ("×" | "·" | "/" | "mod"), unary } ;
unary       = ("+" | "-" | "−"), unary | power ;
power       = conversion, [ "^", unary ] ;
conversion  = operand, { "as text" | "as a whole number" | "as a number" } ;
operand     = primary | field | item | lookup | slice | tensor | input
            | "the length of", operand | ("a" | "an"), "copy of", operand
            | "the list of", value, "for each", variables, iterator, [ "where", disjunction ]
            | "the function that", ( "maps", variables, "to" | "gives" ), value
            | "⌊", value, "⌋" ;
primary     = atom, { arguments | ".", word } ;
atom        = variable | number | string | "true" | "false" | "nothing"
            | class-name | enum-name | constant-name | phrase, arguments
            | "(", [ values, [ "," ] ], ")" | collection
            | "|", intersection, "|" | inline-maths | code-expression ;
collection  = "[", [ values, [ "," ] ], "]" | "{", [ entries | values ], "}" ;
entries     = value, "↦", value, { ",", value, "↦", value } ;
call        = primary-with-final-arguments | inline-call ;
arguments   = "(", [ argument, { ",", argument }, [ "," ] ], ")" ;
argument    = [ phrase, "=" ], value ;
slice       = ("items" | "characters"), value, "to", (value | "the end"), "of", operand
            | "the last", ("item" | "character"), "of", operand
            | ("the first" | "the last" | "all but the last"), operand,
              ("items of" | "characters of"), operand | "all items of", operand ;
tensor      = "the matrix product of", operand, "and", operand
            | ("the matrix" | "the vector"), operand
            | "the sum of", operand, [ "over", ("rows" | "columns" | variable) ] ;
input       = "the next line of input" | "the program arguments"
            | "the text of the file", operand | "the file", operand, ("exists" | "does not exist") ;
type        = [ "a" | "an" ], base, [ "or nothing" ] ;
base        = scalar | ("list" | "lists" | "set" | "sets"), "of", type
            | ("table" | "tables"), "from", type, "to", type
            | ("pair" | "pairs" | "triple" | "triples" | "tuple" | "tuples"), "of", types
            | ("function" | "functions"), "from", types, "to", type
            | class-name, [ "of", types ] | "(", type, ")"
            | "vector of", dimension, "numbers"
            | "matrix of numbers with", dimension, "rows and", dimension, "columns" ;
types       = type, { ", ", type }, { " and ", type } ;
scalar      = "whole number" | "whole numbers" | "integer" | "integers"
            | "number" | "numbers" | "real number" | "real numbers" | "decimal" | "decimals"
            | "true or false" | "boolean" | "booleans" | "yes/no"
            | "text" | "texts" | "string" | "strings" | "nothing" ;
dimension   = name | variable | nonnegative-integer ;
phrase      = word, { whitespace, word } ;
loop-label  = ( word | variable ), { word | variable } ;
number      = ( digits, { "_", digits }, [ ".", [ digits ] ] | ".", digits ),
              [ ("e" | "E"), [ "+" | "-" ], digits ] ;
string      = double-quoted-string | single-quoted-string | curly-double-quoted-string ;
placeholder = "{", value, [ "to", digits, ("decimal" | "decimals"),
              [ "place" | "places" ] ], "}" ;

scalar-steps = scalar-step, { scalar-step } ;
scalar-step  = digits, ".", whitespace, ( scalar-action, "."
             | scalar-header, ":", indented(scalar-steps) ) ;
scalar-action = "Let", scalar-variable, "be", scalar-expression
             | "Set", scalar-variable, "to", scalar-expression
             | ("Increase" | "Decrease"), scalar-variable, "by", scalar-expression
             | "Print", ( "an empty line" | scalar-expression, { ",", scalar-expression } )
             | "Stop the loop" ;
scalar-header = ("If" | "While" | "Otherwise, if"), scalar-expression | "Otherwise" ;
scalar-variable = "*", word, "*" ;
```

## Names, types and destinations

A word starts with an ASCII letter or underscore followed by letters, digits
or underscores. In an italic name, whitespace separates parts and becomes
one underscore. `*max value*` names `max_value`. The words Python reserves,
such as `class`, `from` and `pass`, are not names. Use a declared name for
each class, enum, constant or member. A type name starts with an uppercase
letter. Use `Shade.GREEN` for an enum member. Use a phrase followed by
parentheses for a function, and a dot followed by a single method name for
a method. Such a phrase cannot start with `item`, `items`, `character`,
`characters`, `not`, `true`, `false` or `nothing`. A call must end with an argument list or be an inline expression
that parses as a call. A named argument uses the parameter phrase and `=`.
Use parentheses to disambiguate a comparison inside a call.

Under `## Functions`, introduce each routine with a subheading. A single
`## Function: name` can hold its own signature and steps. For methods use
the owning type's section. Supply parameters in an `input` or `inputs` table
with `type` and an optional `default` column. A non-static method gets
`self` implicitly. Write `Gives T.` for the result, defaulting to nothing.
Use `Changes *xs*.` for an input that may be modified. List several
italic names if needed. `For any type T.` and `For any types T and U.`
declare type parameters. Use `It is static.` or `It is abstract.` as
applicable. A blockquote describes the routine. Declarations can omit steps.

Use parentheses around nested types to protect inner `to`, commas or
`and`. In a function type, `from nothing` means no parameters. A dimension
is a nonnegative integer or a name, optionally italicized. See the
[delivery example](examples/17_deliveries.md) for shared dimensions.

`Let` introduces names. Write simultaneous bindings with commas or with
`and`. For `Set`, separate multiple destinations and their corresponding
values with commas. A destination must be writable. An assignable code
span can supply a name, attribute or subscript. A receiver must support
the requested operation. The grammar recognizes expressions before the
checker enforces type, scope and mutability constraints. `Stop with`
requires an error value such as `Error("message")`. The longer form
`Stop with the error` takes the message directly.

## Expressions and embedded syntax

- Follow the precedence levels in the productions from `value` down to
  `primary`. Powers associate to the right. Other binary arithmetic groups
  left. Comparisons chain. Parenthesize compound operands in phrases such
  as `the length of`. Parenthesize a conditional iterable or filter in a
  comprehension. `⌊a / b⌋` selects floor division. A floor with a different
  outer operation applies `floor`. Use `×` or `·` for multiplication.
- English item, character, insertion and maths subscript positions begin
  at one. `from the end` counts backwards. Both endpoints in an English
  slice are included. A dictionary lookup uses a key without shifting it.
  A position below one written as a number is an error, as is a negative
  number of items. A computed one is checked when the program runs: with
  `*i*` at 0, `item *i* of *xs*` stops with
  `error: assertion failed: position 0 is below 1`. The compiler leaves the
  check out where a loop shows the position is at least one. With `*k*` at 0,
  `the last *k* items of *xs*` is empty. Code such as `xs[i]` keeps Python's
  rules, so `xs[-1]` is the last item.
- Delimit strings with straight double quotes, straight single quotes or
  paired “curly” double quotes. Escape newline, carriage return, tab,
  backslash, quotes and braces with `\n`, `\r`, `\t`, `\\`, `\"`, `\'`,
  `\{` and `\}`. Double braces also give literal braces. Use a single pair
  around an expression for interpolation. A placeholder may specify up to 20
  decimal places. A whole double-quoted sentence is a string expression, so use
  `Print` to display it.
- A code expression is a fenced-language expression inside one or two
  backticks on each side. A whole code step is one line inside a single
  pair of backticks followed by the terminal period. Fenced indexing
  remains zero-based inside a code span.
- An inline maths span is a nonempty expression between dollar signs.
  The [maths parser](../algodown/core/mathtex.c) accepts decimal numbers,
  single-letter names, grouping in parentheses or braces, subscripts
  with `_`, powers with `^`, unary signs, sums, products by juxtaposition
  or `*`, `\cdot` or `\times`, division by `/` or `\frac`, remainders
  with `\mod` or `\bmod`, and comparisons with `=`, `<`, `>`, `\ne`,
  `\neq`, `\le`, `\leq`, `\ge` or `\geq`. Group multi-token subscripts
  and exponents in braces. Use `|x|`, paired `\lfloor` and `\rfloor`,
  or paired `\lceil` and `\rceil`. Write a longer name with `\mathit`,
  `\text` or `\mathrm` and a named call with `\operatorname`. In such a name
  a space, `\ ` and `\_` all give an underscore.
  Available command names are `sqrt`, `exp`, `ln`, `log`, `sin`, `cos`,
  `tan`, `arcsin`, `arccos`, `arctan`, `sinh`, `cosh`, `tanh`, `min`
  and `max`. Prefix each command with a backslash. Use parentheses for
  arguments and braces for the numerator and denominator of a fraction.
  `\sin x` is accepted, and `\sin 2x` is an error, since it reads two ways.
  Products and divisions, written or juxtaposed, group from the left, so
  `a/2b` is `(a/2)b`. Use `\frac` for a product in the denominator.
- Parentheses and other nested values go at most 200 deep, steps 90 deep and
  an expression about 1,000 operators long.

## Scalar compatibility syntax

The last productions cover a second route through the [scalar reader](../algodown/core/frontend.c).
The compiler tries it when the full grammar rejects a document. It takes
numbered steps under Main only, starting at the left margin, with one step
to a line. Use a period marker and a single italic identifier for an
assignment. Text in quotes has no placeholders. Its expressions use scalar literals,
variables, calls, tuple selections, parentheses and arithmetic, comparisons
and logical operators from the [fenced grammar](../algodown/schema/grammar.md#fenced-alternative).
The scalar reader also recognizes bare variable references, `True`, `False`,
`None` and the English spellings `true`, `false`, `=`, `≠`, `≤`, `≥`, `×`,
`mod` and `^`. Keep to the full grammar above for portable steps.

Generate with `build -o DIRECTORY` and compile the emitted C file directly.
The [English test](../algodown/tests/english-grammar.sh) checks the result
`3 1 49 14` using this exact source.

```scalar
---
project: legacy
---

## Main

1. Let *x* be 7.
2. Print *x* // 2, *x* % 2, *x* ** 2, *x* * 2.
```

## Actions and blocks in use

````algodown
---
project: steps
---

## Enum: Shade

- RED
- GREEN
- BLUE

## Functions

### announce

Gives nothing.

1. Print "done".
2. Return.

### twice

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

1. Return *n* × 2.

## Main

1. ▷ A comment does not consume an instruction.
2. Let *x*, *y* be 2, 5.
3. Set *x*, *y* to *y*, *x*.
4. Increase *x* by 1. ▷ Six
5. Decrease *x* by 2.
6. Multiply *x* by 3.
7. Divide *x* by 5, rounding down.
8. Raise *x* to the power 3.
9. Reduce *x* mod 5.
10. Let *r* be 5.0.
11. Divide *r* by 2.
12. Print *x*, *r*.
13. Let *xs*, list of whole numbers, be [].
14. Append 3 to *xs*.
15. Extend *xs* with [2, 4].
16. Insert 1 into *xs* at position 1.
17. Remove 4 from *xs*.
18. Sort *xs*.
19. Reverse *xs*.
20. Set item 1 of *xs* to 9.
21. Print *xs*.
22. Clear *xs*.
23. Let *seen* be {1, 2}.
24. Add 3 to *seen*.
25. Discard 1 from *seen*.
26. Print sorted(*seen*), the length of *xs*.
27. If false, do nothing.
28. Otherwise, if true, print twice(*x*).
29. Otherwise, do nothing.
30. While *y* > 0:
    1. Decrease *y* by 1.
    2. If *y* = 0:
       1. Stop the loop.
    3. Otherwise, if *y* > 1:
       1. Do nothing.
    4. Otherwise:
       1. Print *y*.
31. For *i* from 5 down to 1, in steps of 2:
    1. If *i* = 3, skip to the next *i*.
    2. Print *i*.
32. For each *v* in [1, 2]:
    1. If *v* = 1, go on to the next *v*.
    2. Print *v*.
33. Repeat 2 times:
    1. Do nothing.
34. Depending on Shade.GREEN:
    1. In case Shade.RED or Shade.GREEN:
       1. Print "colour".
    2. In case anything else:
       1. Do nothing.
35. Try:
    1. Stop with the error "first".
36. If that fails with error *e*:
    1. Print the *message* of *e*.
37. Try:
    1. Stop with Error("second").
38. If that fails:
    1. Print "caught".
39. Check that *x* = 3.
40. Check that *y* = 0; otherwise stop with "loop".
41. Call announce().
42. Print an empty line.
43. `print(x + y)`.

## Output

```text
3 2.5
[9, 2, 1]
[2, 3] 0
6
1
5
1
2
colour
first
caught
done

3
```
````

## Expressions in use

Run in a fresh directory with empty standard input and no program arguments.
This example writes `note.txt` in the working directory.

````algodown
---
project: phrases
---

## Main

1. Let *a* and *b* be 2, 3.
2. Let *xs* be the list of *n* ^ 2 for each *n* from 1 to 4 where *n* > 1.
3. Let *ys* be a copy of *xs*.
4. Print the first 2 items of *ys*, the last 2 items of *ys*, all but the last 1 items of *ys*.
5. Print items 2 to the end of *xs*, all items of *xs*, item 2 from the end of *xs*.
6. Let *words* be {"a" ↦ 1}.
7. Set the value for "a" in *words* to 2.
8. Print the value for "a" in *words*.
9. Let *s* be "aé😀".
10. Print character 2 of *s*, the last character of *s*, characters 1 to 2 of *s*.
11. Print |−2|, ⌊7 / 2⌋, 2 · 3, $2^3$, `xs[0]`.
12. Print 2 copies of 4, *a* if *a* < *b*, otherwise *b*.
13. Print sorted({1, 2} ∪ {3}), sorted({1, 2} ∩ {2}), sorted({1, 2} ∖ {1}).
14. Print "pi {3.14159 to 2 decimal places}", "4" as a whole number, 4 as a number, 4 as text.
15. Print the sum of the vector [1.0, 2.0].
16. Write "hi" to the file "note.txt".
17. If the file "note.txt" exists, print the text of the file "note.txt".
18. Print the file "absent.txt" does not exist.
19. Print the program arguments.
20. Let *line* be the next line of input.
21. Print *line* is nothing.

## Output

```text
[4, 9] [9, 16] [4, 9]
[9, 16] [4, 9, 16] 9
2
é 😀 aé
2 3 6 8 4
[4, 4] 2
[1, 2, 3] [2] [2]
pi 3.14 4 4.0 4
3.0
hi
True
[]
True
```
````

## Alternative spellings and continuation

````algodown
---
project: variants
---

## Main

1) "A description".
2) For *i* in [1]:
   1. Print *i*.
3) For each *j* from 1 to 3 in steps of 2:
   1. Print *j*.
4) Try:
   1. Stop with the error "a".
5) If that fails with an error *err*:
   1. Print the *message* of *err*.
6) Try:
   1. Stop with the error "b".
7) If that fails with the error *reason*:
   1. Print the *message* of *reason*.
8) If false:
   1. Do nothing.
9) Otherwise if true:
   1. Print "long",
      "line".
10) Let *max value* be 5.
11) Let *x* be -3.
12) Print $2\text{max value}$, $\mathit{max\ value}$, $\mathrm{max\_value}$, $2{x}$, $2|x|x$, $|x||x|$.
13) Print the last 0 items of [1, 2], all but the last 0 items of [1, 2].
14) Let *a*, *b* be "one, two", 'x, be y'. ▷ Punctuation in text is text.
15) Print *a*, *b*, “say "▷"”.
16) Let *n*, whole number, be -9223372036854775808.
17) Print *n*.
18) For *i* from 1 to 2:
    1. If *i* = 1, go on to the next number.
    2. Let *rows* be [[1], [2, 3]].
    3. Remove 2 from item 1 from the end of *rows*.
    4. Print *i*, *rows*.

## Output

```text
1
1
3
a
b
long line
10 5 5 -6 -18 9
[] [1, 2]
one, two x, be y say "▷"
-9223372036854775808
2 [[1], [3]]
```
````

## Rejected phrasings

For each case, use the filename after `reject` in the source fence.
Put the following six lines before the numbered input, including a blank
line after the heading. The first step is always line 7. Run `algodown check FILE`.
Each command must return 1. The diagnostic blocks include all standard error,
including hints and the final count.

```prefix
---
project: rejected
---

## Main

```

### 1. Unknown verb

```reject unknown.md
1. Shout "hello".
```

```diagnostic
unknown.md:7:1: error: don't understand the step "Shout "hello"."
  hint: steps start with Let, Set, Increase, If, While, For, Return, Print, Append, Call, ... (see the English reference)
1 error
```

### 2. Missing final period

```reject missing.md
1. Print 42
```

```diagnostic
missing.md:7:1: error: in "Print 42": a step ends with `.` (or `:` before its own steps)
1 error
```

### 3. Plain variable name

```reject letname.md
1. Let total be 0.
```

```diagnostic
letname.md:7:1: error: in "total": don't understand `total`
  hint: names of variables are written in italics: *total*
1 error
```

### 4. Wrong assignment connector

```reject setto.md
1. Set *n* equal to 2.
```

```diagnostic
setto.md:7:1: error: in "*n* equal": didn't expect `equal`
1 error
```

### 5. Wrong update connector

```reject verb.md
1. Increase *n* with 2.
```

```diagnostic
verb.md:7:1: error: in "Increase *n* with 2": write `Increase *x* by ...`
1 error
```

### 6. Call with no call expression

```reject badcall.md
1. Call 42.
```

```diagnostic
badcall.md:7:1: error: in "Call 42": `Call` is followed by a call, like `Call *b*.reset()`
1 error
```

### 7. Unmatched alternative

```reject otherwise.md
1. Otherwise, print 3.
```

```diagnostic
otherwise.md:7:1: error: `Otherwise` follows an `If` step
1 error
```

### 8. Missing indented body

```reject badbody.md
1. While true:
```

```diagnostic
badbody.md:7:1: error: in "While true:": the steps that belong to it go under it, indented
1 error
```

### 9. Wrong range delimiter

```reject range.md
1. For *i* from 1 until 3:
   1. Print *i*.
```

```diagnostic
range.md:7:1: error: in "*i* from 1 until 3": expected `to`
1 error
```

### 10. Unknown type

```reject badtype.md
1. Let *x*, a big number, be 2.
```

```diagnostic
badtype.md:7:1: error: don't understand the type `a big number`
  hint: types: whole number, number, true or false, text, list of T, set of T, table from K to V, pair of A and B, T or nothing, function from A to R, or a type's name
1 error
```

### 11. Inline condition missing a comma

```reject inline.md
1. If true then print 3.
```

```diagnostic
inline.md:7:1: error: in "If true then print 3": expected `,` and then what to do
  hint: e.g. `If *x* < 0, return 0.` or end with `:` and put the steps under it
1 error
```

### 12. Unknown conversion

```reject invalid.md
1. Print 3 as currency.
```

```diagnostic
invalid.md:7:1: error: in "3 as currency": `as` converts: `as text`, `as a whole number`, `as a number`
1 error
```

### 13. Incomplete maths

```reject math.md
1. Print $2 +$.
```

```diagnostic
math.md:7:1: error: in "$2 +$": in the maths `$2 +$`: the maths ends too early
1 error
```

### 14. Nonassignable destination

```reject badfield.md
1. Set 3 to 5.
```

```diagnostic
badfield.md:7:1: error: in "Set 3 to 5": `3` can't be set
  hint: set a name (*x*), a field (the *f* of *x*) or an item (item 1 of *xs*)
1 error
```

### 15. Condition after a loop label

```reject label.md
1. Go on to the next *i* if *i* = 2.
```

```diagnostic
label.md:7:1: error: in "Go on to the next *i* if *i* = 2": only a name follows `the next`
  hint: put a condition first: `If *i* = 2, go on to the next *i*.`
1 error
```

### 16. Position below one

```reject position.md
1. Print item 0 of [4, 5].
```

```diagnostic
position.md:7:1: error: in "item 0 of [4, 5]": `0` isn't a position: they count from 1
1 error
```

### 17. Maths subscript below one

```reject subscript.md
1. Print $a_0$.
```

```diagnostic
subscript.md:7:1: error: in "$a_0$": in the maths `$a_0$`: subscripts count from 1
1 error
```

### 18. Reserved word as a name

```reject reserved.md
1. Let *class* be 3.
```

```diagnostic
reserved.md:7:1: error: in "*class*": `*class*` is a reserved word, not a name
  hint: choose another name
1 error
```

### 19. Operator inside a name

```reject badname.md
1. Print $\mathit{a+b}$.
```

```diagnostic
badname.md:7:1: error: in "$\mathit{a+b}$": in the maths `$\mathit{a+b}$`: `a+b` can't be a name
1 error
```

### 20. Function without parentheses before a product

```reject sine.md
1. Print $\sin 2x$.
```

```diagnostic
sine.md:7:1: error: in "$\sin 2x$": in the maths `$\sin 2x$`: write what `\sin` applies to in parentheses
1 error
```

### 21. Handler without `Try`

```reject handler.md
1. If that fails:
   1. Print 1.
```

```diagnostic
handler.md:7:1: error: `If that fails` follows a `Try` step
1 error
```

### 22. Number without a space

```reject glued.md
1. Print 1.
2.Print 2.
```

```diagnostic
glued.md:8:1: error: put a space after the step's number
1 error
```

### 23. Indented outer list

```reject margin.md
 1. Print 1.
```

```diagnostic
margin.md:7:2: error: start the numbered steps at the left margin
1 error
```

### 24. Misspelled decimal places

```reject places.md
1. Print "{3.14 to two decimals}".
```

```diagnostic
places.md:7:1: error: in "3.14 to two decimals": didn't expect `to two decimals` in a placeholder
  hint: placeholders hold a value, optionally `to 2 decimal places`
1 error
```

## Keeping the grammar in sync

Run `sh algodown/tests/english-grammar.sh` after building the compiler and
C pack. It compares the grammar block with the [source grammar](../algodown/schema/grammar.md),
checks the reviewed parser revisions, runs the examples in a temporary
directory and compares the rejected phrasings byte for byte. Review the
grammar and fixtures before updating a parser fingerprint. Run
`sh algodown/tests/grammar.sh` for the broader source corpus.

## Opt-in 0.2 clauses

These work only in documents with `algodown: 0.2`.

| Step or sentence | Where |
|---|---|
| `Defined by *x* × *x*.` | a function's body, in place of steps |
| `$$name(x) = x^2$$` | the same, as an equation |
| `Gives a number in m/s².` | a signature |
| `1. Raise "message".` | any step; the same as `Stop with the error "message".` |
| `1. Let *rows* be the CSV data from "file.csv".` | any step |
| `1. Check that *a* = *b* ± 0.01.` | any check |
| `1. Check that *a* is within 0.01 of *b*.` | any check |
| `1. Check that *a* is within 1% of *b*.` | any check |
| `1. Check that f(0.0) raises "message".` | a test |
| `Check that ….` without a number | a test, as its only check |

In a test, `; otherwise stop with "message"` is optional. The
[0.2 productions](../algodown/schema/grammar.md#source-02-additions) extend the block above, and the guide defines
[tolerances](algodown-0.2.md#comparing-numbers) and [expected errors](algodown-0.2.md#expected-errors).
