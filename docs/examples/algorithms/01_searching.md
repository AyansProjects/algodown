---
project: searching
---

# Searching

Each search returns a zero-based index. In the English steps, item 1 is the
first item, so index *i* refers to item *i* + 1. A failed search returns −1.

## Functions

### linear search

| input | type |
|---|---|
| xs | list of whole numbers |
| target | whole number |

Gives a whole number.

> Scan from left to right. This takes at most one comparison per item.

1. For *position* from 1 to the length of *xs*:
   1. If item *position* of *xs* = *target*, return *position* - 1.
2. Return -1.

### binary search

| input | type |
|---|---|
| xs | list of whole numbers |
| target | whole number |

Gives a whole number.

> In a sorted list, each comparison rules out half the remaining positions.
> Even a million items take at most 20 comparisons with the middle value.

1. Let *low* be 0.
2. Let *high* be the length of *xs* - 1.
3. While *low* ≤ *high*:
   1. Let *middle* be ⌊(*low* + *high*) / 2⌋.
   2. Let *value* be item (*middle* + 1) of *xs*.
   3. If *value* = *target*, return *middle*.
   4. If *value* < *target*:
      1. Set *low* to *middle* + 1.
   5. Otherwise:
      1. Set *high* to *middle* - 1.
4. Return -1.

### binary search recursive

| input | type |
|---|---|
| xs | list of whole numbers |
| target | whole number |
| low | whole number |
| high | whole number |

Gives a whole number.

> Each call searches the half that could still contain the target.

1. If *low* > *high*, return -1.
2. Let *middle* be ⌊(*low* + *high*) / 2⌋.
3. Let *value* be item (*middle* + 1) of *xs*.
4. If *value* = *target*, return *middle*.
5. If *value* < *target*:
   1. Return binary search recursive(*xs*, *target*, *middle* + 1, *high*).
6. Return binary search recursive(*xs*, *target*, *low*, *middle* - 1).

### lower bound

| input | type |
|---|---|
| xs | list of whole numbers |
| target | whole number |

Gives a whole number.

> Find the first place the target could be inserted while keeping the list
> sorted. For a repeated value, this is the index of its first occurrence.

1. Let *low* be 0.
2. Let *high* be the length of *xs*.
3. While *low* < *high*:
   1. Let *middle* be ⌊(*low* + *high*) / 2⌋.
   2. If item (*middle* + 1) of *xs* < *target*:
      1. Set *low* to *middle* + 1.
   3. Otherwise:
      1. Set *high* to *middle*.
4. Return *low*.

### count occurrences

| input | type |
|---|---|
| xs | list of whole numbers |
| target | whole number |

Gives a whole number.

> Two lower bounds give the length of a run of equal values in O(log n) time.

1. Let *start* be lower bound(*xs*, *target*).
2. If *target* = 9223372036854775807, return the length of *xs* - *start*.
3. Return lower bound(*xs*, *target* + 1) - *start*.

### integer sqrt

| input | type |
|---|---|
| n | whole number |

Gives a whole number.

> Search for the largest whole number whose square fits within a nonnegative
> input. Dividing by the candidate keeps the comparison within 64 bits.

1. Let *low* be 0.
2. Let *high* be *n*.
3. While *low* < *high*:
   1. Let *middle* be *high* - ⌊(*high* - *low*) / 2⌋.
   2. If *middle* ≤ ⌊*n* / *middle*⌋:
      1. Set *low* to *middle*.
   3. Otherwise:
      1. Set *high* to *middle* - 1.
4. Return *low*.

### peak index

| input | type |
|---|---|
| xs | list of whole numbers |

Gives a whole number.

> In a nonempty list that rises and then falls, the slope at the middle
> tells us which half contains the peak.

1. Let *low* be 0.
2. Let *high* be the length of *xs* - 1.
3. While *low* < *high*:
   1. Let *middle* be ⌊(*low* + *high*) / 2⌋.
   2. If item (*middle* + 1) of *xs* < item (*middle* + 2) of *xs*:
      1. Set *low* to *middle* + 1.
   3. Otherwise:
      1. Set *high* to *middle*.
4. Return *low*.

## Main

1. Let *data* be [3, 8, 1, 9, 4].
2. Print "linear search for 9:", linear search(*data*, 9).
3. Print "linear search for 7:", linear search(*data*, 7).
4. Let *ordered* be [2, 5, 8, 12, 16, 23, 38, 56, 72, 91].
5. Print "binary search for 23:", binary search(*ordered*, 23).
6. Print "binary search for 24:", binary search(*ordered*, 24).
7. Print "recursive search for 72:", binary search recursive(*ordered*, 72, 0, the length of *ordered* - 1).
8. Let *duplicates* be [1, 2, 2, 2, 3, 5, 5, 8].
9. Print "lower bound of 5:", lower bound(*duplicates*, 5), "of 4:", lower bound(*duplicates*, 4), "of 9:", lower bound(*duplicates*, 9).
10. Print "2 appears", count occurrences(*duplicates*, 2), "times, 7 appears", count occurrences(*duplicates*, 7), "times".
11. Print "integer square roots:", the list of integer sqrt(*n*) for each *n* in [0, 1, 15, 16, 17, 1000000].
12. Print "peak of [1, 3, 8, 12, 4, 2] is at index", peak index([1, 3, 8, 12, 4, 2]).

## Output

Expected output

```text
linear search for 9: 3
linear search for 7: -1
binary search for 23: 5
binary search for 24: -1
recursive search for 72: 8
lower bound of 5: 5 of 4: 5 of 9: 8
2 appears 3 times, 7 appears 0 times
integer square roots: [0, 1, 3, 4, 4, 1000]
peak of [1, 3, 8, 12, 4, 2] is at index 3
```
