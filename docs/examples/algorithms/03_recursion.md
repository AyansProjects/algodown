---
project: recursion
---

# Recursion

A recursive function calls itself on a smaller problem until it reaches a case it can answer directly (the
base case). Every function here has one.

## Functions

### factorial

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

> Multiply the integers from 1 through *n*. The empty product is 1.

1. If *n* = 0, return 1.
2. Return *n* × factorial(*n* - 1).

### power

| input | type |
|---|---|
| x | whole number |
| n | whole number |

Gives a whole number.

> Halve the exponent at each step. Squaring the result gives the even power in O(log n) multiplications.

1. If *n* = 0, return 1.
2. Let *half* be power(*x*, ⌊*n* / 2⌋).
3. If *n* mod 2 = 0, return *half* × *half*.
4. Return *half* × *half* × *x*.

### sum digits

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

> Peel off the last decimal digit, then sum the rest.

1. If *n* < 10, return *n*.
2. Return *n* mod 10 + sum digits(⌊*n* / 10⌋).

### reverse word

| input | type |
|---|---|
| word | text |

Gives text.

> Move the first letter to the end of the reversed suffix.

1. If the length of *word* ≤ 1, return *word*.
2. Let *tail* be items 2 to the end of *word*.
3. Return reverse word(*tail*) + item 1 of *word*.

### is palindrome

| input | type |
|---|---|
| word | text |

Gives true or false.

> Compare the outside letters, then check the word between them.

1. Let *n* be the length of *word*.
2. If *n* ≤ 1, return true.
3. If item 1 of *word* ≠ the last item of *word*, return false.
4. Let *end* be *n* - 1.
5. Return is palindrome(items 2 to *end* of *word*).

### hanoi

| input | type |
|---|---|
| n | whole number |
| source | text |
| target | text |
| spare | text |
| moves | list of text |

Gives nothing.

Changes *moves*.

> Move the top stack aside, move the largest disk, then rebuild the stack on top. The puzzle takes 2ⁿ − 1 moves.

1. If *n* = 0, return.
2. Call hanoi(*n* - 1, *source*, *spare*, *target*, *moves*).
3. Append "disk {*n*}: {*source*} -> {*target*}" to *moves*.
4. Call hanoi(*n* - 1, *spare*, *target*, *source*, *moves*).

### permutations

| input | type |
|---|---|
| word | text |

Gives a list of text.

> Choose each letter in turn as the first, then arrange the remaining letters.

1. Let *n* be the length of *word*.
2. If *n* ≤ 1, return [*word*].
3. Let *result*, list of text, be [].
4. For *i* from 1 to *n*:
   1. Let *before* be *i* - 1.
   2. Let *after* be *i* + 1.
   3. Let *other* be the first *before* items of *word* + items *after* to the end of *word*.
   4. For each *rest* in permutations(*other*):
      1. Append item *i* of *word* + *rest* to *result*.
5. Return *result*.

### subsets

| input | type |
|---|---|
| xs | list of whole numbers |

Gives a list of lists of whole numbers.

> Take every subset of the tail twice. Leave the first item out on the first pass and include it on the second.

1. If the length of *xs* = 0, return [[]].
2. Let *without* be subsets(items 2 to the end of *xs*).
3. Let *result*, list of lists of whole numbers, be [].
4. For each *part* in *without*:
   1. Append a copy of *part* to *result*.
5. For each *part* in *without*:
   1. Append [item 1 of *xs*] + *part* to *result*.
6. Return *result*.

### flatten sum

| input | type |
|---|---|
| rows | list of lists of whole numbers |

Gives a whole number.

> Add the first row to the total of the remaining rows. Their lengths can differ.

1. If the length of *rows* = 0, return 0.
2. Return sum(item 1 of *rows*) + flatten sum(items 2 to the end of *rows*).

### ackermann

| input | type |
|---|---|
| m | whole number |
| n | whole number |

Gives a whole number.

> The inner call supplies the next argument to the outer call. Use tiny inputs because the result grows very quickly.

1. If *m* = 0, return *n* + 1.
2. If *n* = 0, return ackermann(*m* - 1, 1).
3. Return ackermann(*m* - 1, ackermann(*m*, *n* - 1)).

## Main

1. Let *values*, list of whole numbers, be [].
2. For *n* from 0 to 7:
   1. Append factorial(*n*) to *values*.
3. Print "factorials:", *values*.
4. Print "2^10 =", power(2, 10), " 3^13 =", power(3, 13).
5. Print "digit sum of 98765:", sum digits(98765).
6. Print "reverse of 'recursion':", reverse word("recursion").
7. Let *words* be ["level", "rotor", "python", "a", "abba"].
8. Print "palindromes:", the list of *w* for each *w* in *words* where is palindrome(*w*).
9. Let *moves*, list of text, be [].
10. Call hanoi(3, "A", "C", "B", *moves*).
11. Print "hanoi with 3 disks:", the length of *moves*, "moves".
12. For each *move* in *moves*:
    1. Print "  " + *move*.
13. Print "permutations of abc:", permutations("abc").
14. Print "subsets of [1, 2, 3]:", subsets([1, 2, 3]).
15. Print "sum of [[1, 2], [3], [4, 5, 6]]:", flatten sum([[1, 2], [3], [4, 5, 6]]).
16. Print "ackermann(2, 3) =", ackermann(2, 3).

## Output

Expected output

```text
factorials: [1, 1, 2, 6, 24, 120, 720, 5040]
2^10 = 1024  3^13 = 1594323
digit sum of 98765: 35
reverse of 'recursion': noisrucer
palindromes: ['level', 'rotor', 'a', 'abba']
hanoi with 3 disks: 7 moves
  disk 1: A -> C
  disk 2: A -> B
  disk 1: C -> B
  disk 3: A -> C
  disk 1: B -> A
  disk 2: B -> C
  disk 1: A -> C
permutations of abc: ['abc', 'acb', 'bac', 'bca', 'cab', 'cba']
subsets of [1, 2, 3]: [[], [3], [2], [2, 3], [1], [1, 3], [1, 2], [1, 2, 3]]
sum of [[1, 2], [3], [4, 5, 6]]: 21
ackermann(2, 3) = 9
```
