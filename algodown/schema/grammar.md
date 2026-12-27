# Markdown source grammar

Write a UTF-8 document with a project name. Its file name can have any
ending, normally `.md`. Use headings for definitions and
numbered steps for actions. The checker resolves names, checks types and
reports the source line for each failure. This file covers the standalone
C compiler. The [language](../../docs/language.md) page introduces it with examples.

## A complete document

````mdcode
---
project: count_matches
language: c
---

## Functions

### count matches

| input | type |
|---|---|
| values | list of whole numbers |
| wanted | whole number |

Gives a whole number.

1. Let *count* be 0.
2. For each *value* in *values*:
   1. If *value* = *wanted*, increase *count* by 1.
3. Return *count*.

## Main

1. Print count matches([2, 4, 2], 2).

## Output

```text
2
```
````

## Document structure

In these productions, quotes mark literals, `[ ]` an optional part and
`{ }` repetition. Each heading, front matter entry, table row and step
starts on its own line. Follow CommonMark block rules with pipe tables.
Use a deeper heading for each member. Core section names are case
insensitive. A new core heading always starts a section. A prose heading
at the same or shallower level closes one.

```ebnf
document   = front, { prose | section }, [ output ] ;
front      = "---", { entry }, "---" ;
entry      = ("project:", project | ("algodown:" | "mdcode:"), "0.1"
           | "language:", target-id
           | "profile:", ("exact" | "fast")
           | ("runs on:" | "runs_on:"), platform
           | "use:", names | other-key, ":", metadata), [ " #", comment ] ;
project    = lowercase-or-underscore, { lowercase-or-underscore | digit } ;
section    = heading("Main"), ( steps | statements )
           | heading("Function:", name), ( signature, steps | definition )
           | heading("Functions"), ( member, { member } | definitions )
           | heading("Constants"), { bullet(name, ":", annotation, "=", expression) }
           | heading(object, ":", header), [ fields ], { member | definitions }
           | heading("Enum:", name), bullet(name), { bullet(name) }
           | heading("Native:", name), ( declarations | definitions ), { binding }
           | heading("Host Functions"), definitions
           | heading("Data:", name), source, schema, { instruction } ;
source     = bullet("source:", code-span(relative-csv-path)) ;
schema     = table("column", "type", [ "rule" ]) ;
instruction = numbered-or-bullet( "Fill", column, "with", literal
            | ("Keep" | "Drop"), "rows where", data-expression
            | "Add", column, "=", data-expression
            | "Drop columns", column, { ",", column } ) ;
column     = code-span(name) ;
platform   = "any" | "desktop" | "server" | "container" | "kubernetes"
           | "browser" | "raspberry-pi" | "esp32" ;
object     = "Class" | "Abstract class" | "Record" | "Interface" ;
header     = name, [ "[", names, "]" ], [ "extends", name ], [ "implements", names ] ;
member     = subheading(phrase), signature, [ steps ] ;
signature  = [ inputs ], { attribute }, [ quote(description) ] ;
attribute  = "Gives", type, "." | "Changes", variable, { "and", variable }, "." | "For any type", names, "."
           | "It is static." | "It is abstract." ;
inputs     = table("input", "type", [ "default" ]) ;
fields     = table("field", "type", [ "default" ], [ "rule" ]) ;
output     = heading("Output"), { prose }, fence("text" | "output" | "", literal-lines) ;
```

Supply one `project` entry matching `[a-z_][a-z0-9_]*`. Omit `algodown` or
set it once to `0.1` under the [source compatibility rules](../../docs/language.md#source-compatibility).
`mdcode` is its older name. Use only one of them.
Use `language` to select a default target and `use` for standard library modules.
Supply at most one [numerical profile](../../docs/language.md#numerical-profiles).
It defaults to `exact`. Only full C and C++ support `fast`.
`heading` and `subheading` stand for Markdown headings, conventionally
`##` and `###`. Tables have a separator row. A function heading may use
spaces between words. Write the same phrase in calls. A method receives
*self* implicitly. A declaration has no body. A native binding is a fence
tagged with a target or a linked source file as described in the
[language](../../docs/language.md#native-code) page. Host Functions and
`parallel_range` belong to the scalar generator path. Model, API, Environment and
Webhook sections remain planned. The compiler still
reads `runs on`, but deployment is [not in this release](../../docs/language.md#not-in-this-release).

## Tables and instructions

Data documents are [not in this release](../../docs/language.md#not-in-this-release).
This is the form that the compiler still reads.

Use Data sections in their own document. The compiler checks the column
table and each instruction in order. Write expressions and literals in
backticks. Instruction verbs are case-insensitive. A final full stop is
optional. The [meter test](../tests/data/meters/spec.md) includes
the CSV and expected output. Here is a shorter example for checking.

````mdcode
---
project: buildings
---

## Data: readings

- source: `readings.csv`

| column | type | rule |
|---|---|---|
| meter | text | required |
| people | int | >= 0 |
| kwh | number | |

1. Keep rows where `kwh < 400`.
2. Add `per_person` = `kwh / people`.
````

An empty field is missing. Arithmetic and comparisons with a missing value give a missing value.

## English steps

The following productions use their own namespace. Their lexical rules,
context restrictions, examples and exact diagnostics are in the
[numbered English grammar](../../docs/english-grammar.md). Use one-based
positions in English. A simple step ends with a period. A block header
ends with a colon and requires indented steps.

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

See the [program semantics](../../docs/semantics.md) and
[shape rules](../../docs/language.md#vectors-and-matrices) for type and target constraints.

## Fenced alternative

Use one notation per executable section. A fence tagged `mdcode` contains
definitions under Functions and statements under Main. A different target
tag belongs under Native. Code indentation matters. Parameters and return
types use annotations. The supported syntax follows these productions,
with the expression grammar in [pyparse.c](../core/pyparse.c) and the
typing rules on the [language](../../docs/language.md#fenced-code) page.

```ebnf
definitions = fence("mdcode", definition, { definition }) ;
statements  = fence("mdcode", suite) ;
definition  = { decorator }, "def", name, [ "[", names, "]" ], "(", [ parameters ], ")",
              "->", annotation, ":", ( "..." | suite ) ;
parameters  = parameter, { ",", parameter } ;
parameter   = name, ":", annotation, [ "=", expression ] | "/" | "*" ;
suite       = statement, { statement } ;
statement   = assignment | primary | "return", [ expressions ] | "pass" | "break" | "continue"
            | "raise", expression | "assert", expression, [ ",", expression ]
            | conditional | while-loop | for-loop | try-except | match-cases ;
assignment  = target, [ ":", annotation ], "=", expression | target, update-op, expression ;
conditional = "if", expression, ":", block, { "elif", expression, ":", block }, [ "else", ":", block ] ;
while-loop  = "while", expression, ":", block ;
for-loop    = "for", names, "in", expression, ":", block ;
try-except  = "try", ":", block, "except", "Error", "as", name, ":", block ;
match-cases = "match", expression, ":", indented( { "case", pattern, ":", block } ) ;
block       = indented(suite) ;
annotation  = name, [ "[", annotations, "]" ], [ "|", "None" ]
            | "Vector[", size, "]" | "Matrix[", size, ",", size, "]"
            | "Callable[[", [ annotations ], "],", annotation, "]" ;
size        = name | nonnegative-integer ;
annotations = annotation, { ",", annotation } ;
expression  = "lambda", [ names ], ":", expression | disjunction, [ "if", disjunction, "else", expression ] ;
disjunction = conjunction, { "or", conjunction } ;
conjunction = negation, { "and", negation } ;
negation    = "not", negation | sum, { comparison, sum } ;
comparison  = "==" | "!=" | "<" | "<=" | ">" | ">=" | "in" | "not in" | "is" | "is not" ;
sum         = product, { ("+" | "-"), product } ;
product     = factor, { ("*" | "/" | "//" | "%"), factor } ;
factor      = ("+" | "-"), factor | primary, [ "**", factor ] ;
primary     = atom, { ".", name | "(", [ arguments ], ")" | "[", subscript, "]" } ;
subscript   = expression | [ expression ], ":", [ expression ] ;
arguments   = argument, { ",", argument }, [ "," ] ;
argument    = [ name, "=" ], expression ;
atom        = name | number | string | formatted-string | "True" | "False" | "None"
            | "(", expressions, ")" | "[", [ expressions ], "]" | "{", [ entries ], "}"
            | "[", expression, "for", names, "in", disjunction, [ "if", disjunction ], "]" ;
entries     = expression, ":", expression, { ",", expression, ":", expression } | expressions ;
expressions = expression, { ",", expression }, [ "," ] ;
names       = name, { ",", name } ;
```

A fenced index starts at 0. A slice and `range` exclude the upper bound.
The compiler checks a typed subset of Python syntax. It never evaluates
the fence with a Python interpreter.

````mdcode
---
project: count_matches
---

## Main

```mdcode
count = 0
for value in [2, 4, 2]:
    if value == 2:
        count += 1
print(count)
```
````

## Checking the grammar

Run `sh algodown/tests/grammar.sh` after building the compiler. It checks all three
documents above, every spec in docs/examples and every conformance fixture.
Three larger project examples request remote Spark sources and must
produce the documented rejection. The [negative corpus](../tests/parser/reject/) covers
invalid steps, types, maths, names and fences.
Run `sh algodown/tests/english-grammar.sh` with the C pack to compare the
English productions, parser revision, runnable examples and rejections.
