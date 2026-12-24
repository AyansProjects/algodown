---
project: functions
---

# Functions

Each function names its inputs in a table and describes its result in a
*Gives* sentence. The last function also says which list it changes.

## Functions

### greet

| input | type | default |
|---|---|---|
| name | text | |
| greeting | text | "Hello" |
| punctuation | text | "!" |

Gives text.

1. Return *greeting* + ", " + *name* + *punctuation*.

### min max

| input | type |
|---|---|
| xs | list of whole numbers |

Gives a pair of whole number and whole number.

> Scan a nonempty list once, keeping the smallest and largest values seen.

1. Let *low* be item 1 of *xs*.
2. Let *high* be item 1 of *xs*.
3. For each *x* in *xs*:
   1. Set *low* to min(*low*, *x*).
   2. Set *high* to max(*high*, *x*).
4. Return *low*, *high*.

### factorial

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

1. If *n* ≤ 1, return 1.
2. Return *n* × factorial(*n* - 1).

### fib

| input | type |
|---|---|
| n | whole number |

Gives a list of whole numbers.

> Each new Fibonacci number is the sum of the previous two.

1. Let *sequence* be [0, 1].
2. While the length of *sequence* < *n*:
   1. Let *next value* be the last item of *sequence* + item 2 from the end of *sequence*.
   2. Append *next value* to *sequence*.
3. Return the first *n* items of *sequence*.

### first

For any type T.

| input | type |
|---|---|
| xs | list of T |
| fallback | T |

Gives a T.

1. If the length of *xs* = 0, return *fallback*.
2. Return item 1 of *xs*.

### add bonus

| input | type |
|---|---|
| scores | list of whole numbers |
| bonus | whole number |

Changes *scores*.

Gives nothing.

1. For *i* from 1 to the length of *scores*:
   1. Increase item *i* of *scores* by *bonus*.

## Main

1. Print greet("Ada").
2. Print greet("Alan", greeting = "Hi").
3. Print greet("Grace", punctuation = "?", greeting = "Ready").
4. Let *low*, *high* be min max([4, -2, 9, 3]).
5. Print *low*, *high*.
6. Print factorial(10), fib(10).
7. Let *no names*, list of text, be [].
8. Print first([7, 8], 0), first(*no names*, "none"), first(["x"], "none").
9. Let *scores* be [70, 85].
10. Call add bonus(*scores*, 5).
11. Print *scores*.

## Output

Expected output

```text
Hello, Ada!
Hi, Alan!
Ready, Grace?
-2 9
3628800 [0, 1, 1, 2, 3, 5, 8, 13, 21, 34]
7 none x
[75, 90]
```
