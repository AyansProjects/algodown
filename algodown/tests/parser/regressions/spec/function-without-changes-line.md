---
project: tensor_sizes
---

# Check the sizes when a list reaches the counter

There are two shelves with three books each. Count books by colour.
A second group has one shelf with two colours. Each call binds its own
sizes. Removing a book from the original list leaves the count unchanged.

## Functions

### count by colour

| input | type |
|---|---|
| shelves | matrix of numbers with *s* rows and *colours* columns |

Gives a vector of *colours* numbers.

1. Return the sum of *shelves* over *s*.

### pair of counts

| input | type |
|---|---|
| counts | list of numbers |

Gives a vector of 2 numbers.

1. Return the vector *counts*.

### total for two

| input | type |
|---|---|
| counts | vector of 2 numbers |

Gives a number.

1. Return the sum of *counts*.

## Main

1. Let *rows* be [[2.0, 1.0, 0.0], [0.0, 2.0, 1.0]].
2. Let *shelves* be the matrix *rows*.
3. Print count by colour(*shelves*).
4. Let *small* be the matrix [[5.0, 3.0]].
5. Print count by colour(*small*).
6. Let *books* be [5.0, 3.0].
7. Let *saved* be pair of counts(*books*).
8. Set item 1 of *books* to 4.0.
9. Print total for two(*saved*).
10. Print tensor values(*saved*).
11. Print tensor rows(*small*).
12. Print the matrix [].
13. Print the matrix [[], []].

## Output

```text
[2.0, 3.0, 1.0]
[5.0, 3.0]
8.0
[5.0, 3.0]
[[5.0, 3.0]]
[]
[[], []]
```
