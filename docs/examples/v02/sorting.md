---
project: sorting
algodown: 0.2
---

# Insertion sort

Each step takes the next value and slides it left until the values before it are no larger.

## Function: insertion sort

| input | type |
|---|---|
| values | list of whole numbers |

Gives a list of whole numbers.

1. Let *sorted values* be a copy of *values*.
2. For each *i* from 2 to the length of *sorted values*:
   1. Let *j* be *i*.
   2. While *j* > 1 and item *j* - 1 of *sorted values* > item *j* of *sorted values*:
      1. Let *smaller* be item *j* of *sorted values*.
      2. Set item *j* of *sorted values* to item *j* - 1 of *sorted values*.
      3. Set item *j* - 1 of *sorted values* to *smaller*.
      4. Decrease *j* by 1.
3. Return *sorted values*.

### Test: Small lists

1. Check that insertion_sort([]) = [].
2. Check that insertion_sort([7]) = [7].
3. Check that insertion_sort([3, 1, 2, 3, 1]) = [1, 1, 2, 3, 3].

### Test: Every order of three values

A sorted list is the same whatever order its values came in.

1. For each *a* from 1 to 3:
   1. For each *b* from 1 to 3:
      1. For each *c* from 1 to 3:
         1. Check that insertion_sort([*a*, *b*, *c*]) = insertion_sort([*c*, *a*, *b*]).

### Test: Order and length are kept

These are sampled checks and not a proof. The values come from a fixed rule, so every target sees the same list.

1. Let *values*, list of whole numbers, be [].
2. Let *seed* be 7.
3. For each *i* from 1 to 40:
   1. Set *seed* to (*seed* × 73 + 41) mod 101.
   2. Append *seed* to *values*.
4. Let *result* be insertion_sort(*values*).
5. Check that the length of *result* = the length of *values*.
6. For each *i* from 2 to the length of *result*:
   1. Check that item *i* - 1 of *result* ≤ item *i* of *result*.

### Test: The input is unchanged

1. Let *values* be [2, 1].
2. Check that insertion_sort(*values*) = [1, 2].
3. Check that *values* = [2, 1].
