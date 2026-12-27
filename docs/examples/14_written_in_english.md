---
project: written_in_english
---

# Written in English

The same language, without code blocks: a function is a table of inputs, the sentence *Gives ...*, and numbered
steps; a step that ends with a colon has its own steps under it. Names are in *italics*, items count from 1,
and maths can be written as maths, `$\lfloor \sqrt{n} \rfloor$`. The checker turns each step into the same
program a fenced block gives, and its errors point at the step. Run this
example with the C pack as follows.

```sh
algodown run docs/examples/14_written_in_english.md --target c -o algodown/build/examples/english
```

[Count even numbers](15_count_even.md) is a shorter English quick start.

## Record: Item

| field  | type         | rule |
|--------|--------------|------|
| name   | text         |      |
| price  | number       | >= 0 |
| amount | whole number | >= 0 |

### total

Gives a number.

1. Return the *price* of *self* × the *amount* of *self*.

## Enum: Size

- SMALL
- LARGE

## Functions

### gcd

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

### is prime

| input | type         |
|-------|--------------|
| n     | whole number |

Gives true or false.

1. If *n* < 2, return false.
2. For *d* from 2 to $\lfloor \sqrt{n} \rfloor$:
   1. If *n* mod *d* = 0, return false.
3. Return true.

### primes up to

| input | type         |
|-------|--------------|
| n     | whole number |

Gives a list of whole numbers.

1. Return the list of *k* for each *k* from 2 to *n* where is prime(*k*).

### add bonus

| input  | type                  |
|--------|-----------------------|
| scores | list of whole numbers |
| bonus  | whole number          |

Changes *scores*.

Gives nothing.

1. For *i* from 1 to the length of *scores*:
   1. Increase item *i* of *scores* by *bonus*. ▷ items count from 1

### size of

| input | type   |
|-------|--------|
| item  | Item   |

Gives a Size.

1. If the *amount* of *item* > 10, return Size.LARGE.
2. Return Size.SMALL.

### describe

| input | type |
|-------|------|
| size  | Size |

Gives text.

1. Depending on *size*:
   1. In case Size.SMALL:
      1. Return "a few".
   2. In case Size.LARGE:
      1. Return "a lot".

### checked price

| input | type   |
|-------|--------|
| price | number |

Gives a number.

1. If *price* < 0, stop with the error "a price can't be negative".
2. Return *price*.

## Main

1. Print gcd(84, 36), is prime(97), primes up to(30).
2. Let *scores* be [10, 20, 30].
3. Call add bonus(*scores*, 5).
4. Print *scores*, the first 2 items of *scores*, the last item of *scores*.
5. Let *basket* be [Item("pen", 1.5, 4), Item("paper", 0.25, 40)].
6. Let *sum*, number, be 0.0.
7. For each *it* in *basket*:
   1. Increase *sum* by *it*.total().
   2. Print "{the *name* of *it*}: {describe(size of(*it*))}".
8. Print "total {*sum* to 2 decimal places}".
9. Let *stock* be {"pen" ↦ 4, "paper" ↦ 40}.
10. Increase the value for "pen" in *stock* by 1.
11. Print the value for "pen" in *stock*, "ink" is in *stock*.
12. Let *x* be $\frac{3 + 5}{2}$.
13. Print *x*, ⌊17 / 5⌋, 17 mod 5, 2 ^ 10, |-3|.
14. Repeat 2 times:
    1. Print "hello".
15. Try:
    1. Print checked price(-1.0).
16. If that fails with error *e*:
    1. Print "stopped:", the *message* of *e*.

## Output

Expected output

```text
12 True [2, 3, 5, 7, 11, 13, 17, 19, 23, 29]
[15, 25, 35] [15, 25] 35
pen: a few
paper: a lot
total 16.00
5 False
4.0 3 2 1024 3
hello
hello
stopped: a price can't be negative
```
