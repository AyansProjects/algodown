---
project: functions_as_values
---

# Functions as values: closures and higher-order functions

A function can take another function as input or return one as its result.
For example, a multiplier remembers its factor even after the step that made
it has finished. The compiler checks that the remembered value stays fixed.

## Functions

### make multiplier

| input | type |
|---|---|
| factor | whole number |

Gives a function from whole number to whole number.

1. Return the function that maps *x* to *x* × *factor*.

### apply twice

| input | type |
|---|---|
| f | function from whole number to whole number |
| x | whole number |

Gives a whole number.

1. Return f(f(*x*)).

### compose

| input | type |
|---|---|
| f | function from whole number to whole number |
| g | function from whole number to whole number |

Gives a function from whole number to whole number.

1. Return the function that maps *x* to g(f(*x*)).

### keep

| input | type |
|---|---|
| xs | list of whole numbers |
| test | function from whole number to true or false |

Gives a list of whole numbers.

1. Return the list of *x* for each *x* in *xs* where test(*x*).

### square

| input | type |
|---|---|
| x | whole number |

Gives a whole number.

1. Return *x* × *x*.

## Main

1. Let *triple* be make multiplier(3).
2. Print triple(5), apply twice(*triple*, 2).
3. Let *square then triple* be compose(*square*, *triple*).
4. Print square then triple(4).
5. Let *is even*, function from whole number to true or false, be the function that maps *n* to *n* mod 2 = 0.
6. Print keep([1, 2, 3, 4, 5, 6], *is even*).
7. Let *limit* be 3.
8. Print keep([1, 2, 3, 4, 5, 6], the function that maps *n* to *n* > *limit*).
9. Let *words* be ["banana", "fig", "cherry", "kiwi"].
10. Print sorted(*words*, key = the function that maps *w* to the length of *w*), max(*words*, key = the function that maps *w* to the length of *w*).
11. Print the list of square(*n*) for each *n* from 1 to 5.

## Output

Expected output

```text
15 18
48
[2, 4, 6]
[4, 5, 6]
['fig', 'kiwi', 'banana', 'cherry'] banana
[1, 4, 9, 16, 25]
```
