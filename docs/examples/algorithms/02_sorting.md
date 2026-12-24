---
project: sorting
---

# Sorting

Try the same nine numbers with six sorting algorithms. Watch where the two
14s land. Each result gets a fresh list except for quick sort, which changes
the copy we give it. Positions start at 1.

## Functions

### swap

| input | type |
|---|---|
| xs | list of whole numbers |
| i | whole number |
| j | whole number |

Changes *xs*.

Gives nothing.

1. Let *saved* be item *i* of *xs*.
2. Set item *i* of *xs* to item *j* of *xs*.
3. Set item *j* of *xs* to *saved*.

### bubble sort

| input | type |
|---|---|
| items | list of whole numbers |

Gives a list of whole numbers.

> Each pass moves the largest remaining value to the right. A sorted list needs only one pass. The worst case takes O(n²) comparisons.

1. Let *xs* be a copy of *items*.
2. For *end* from the length of *xs* down to 2:
   1. Let *swapped* be false.
   2. For *j* from 1 to *end* - 1:
      1. Let *next* be *j* + 1.
      2. If item *j* of *xs* > item *next* of *xs*:
         1. Call swap(*xs*, *j*, *next*).
         2. Set *swapped* to true.
   3. If not *swapped*, stop the loop.
3. Return *xs*.

### selection sort

| input | type |
|---|---|
| items | list of whole numbers |

Gives a list of whole numbers.

> Pick the smallest remaining value for each position. This takes O(n²) comparisons even on sorted data.

1. Let *xs* be a copy of *items*.
2. For *i* from 1 to the length of *xs*:
   1. Let *smallest* be *i*.
   2. For *j* from *i* + 1 to the length of *xs*:
      1. If item *j* of *xs* < item *smallest* of *xs*:
         1. Set *smallest* to *j*.
   3. Call swap(*xs*, *i*, *smallest*).
3. Return *xs*.

### insertion sort

| input | type |
|---|---|
| items | list of whole numbers |

Gives a list of whole numbers.

> Slide each new value into place among its predecessors. The work ranges from O(n) to O(n²).

1. Let *xs* be a copy of *items*.
2. For *i* from 2 to the length of *xs*:
   1. Let *key* be item *i* of *xs*.
   2. Let *j* be *i*.
   3. While *j* > 1:
      1. Let *previous* be *j* - 1.
      2. If item *previous* of *xs* ≤ *key*, stop the loop.
      3. Set item *j* of *xs* to item *previous* of *xs*.
      4. Decrease *j* by 1.
   4. Set item *j* of *xs* to *key*.
3. Return *xs*.

### merge

| input | type |
|---|---|
| left | list of whole numbers |
| right | list of whole numbers |

Gives a list of whole numbers.

> Take the smaller front item. The left side wins ties so equal items keep their original order.

1. Let *result*, list of whole numbers, be [].
2. Let *i*, *j* be 1, 1.
3. While *i* ≤ the length of *left* and *j* ≤ the length of *right*:
   1. If item *i* of *left* ≤ item *j* of *right*:
      1. Append item *i* of *left* to *result*.
      2. Increase *i* by 1.
   2. Otherwise:
      1. Append item *j* of *right* to *result*.
      2. Increase *j* by 1.
4. Extend *result* with items *i* to the end of *left*.
5. Extend *result* with items *j* to the end of *right*.
6. Return *result*.

### merge sort

| input | type |
|---|---|
| xs | list of whole numbers |

Gives a list of whole numbers.

> Halve the list until each piece is sorted, then merge the pieces. This takes O(n log n) time.

1. Let *n* be the length of *xs*.
2. If *n* ≤ 1, return a copy of *xs*.
3. Let *mid* be ⌊*n* / 2⌋.
4. Let *start* be *mid* + 1.
5. Let *left* be merge sort(the first *mid* items of *xs*).
6. Let *right* be merge sort(items *start* to the end of *xs*).
7. Return merge(*left*, *right*).

### partition

| input | type |
|---|---|
| xs | list of whole numbers |
| lo | whole number |
| hi | whole number |

Changes *xs*.

Gives a whole number.

> Use the last value as the pivot. Move every smaller value to its left and return the pivot's final position.

1. Let *pivot* be item *hi* of *xs*.
2. Let *i* be *lo*.
3. For *j* from *lo* to *hi* - 1:
   1. If item *j* of *xs* < *pivot*:
      1. Call swap(*xs*, *i*, *j*).
      2. Increase *i* by 1.
4. Call swap(*xs*, *i*, *hi*).
5. Return *i*.

### quick sort

| input | type |
|---|---|
| xs | list of whole numbers |
| lo | whole number |
| hi | whole number |

Changes *xs*.

Gives nothing.

> Sort the two sides independently. This takes O(n log n) time on average and O(n²) when the pivot always lands at an end.

1. If *lo* < *hi*:
   1. Let *p* be partition(*xs*, *lo*, *hi*).
   2. Call quick sort(*xs*, *lo*, *p* - 1).
   3. Call quick sort(*xs*, *p* + 1, *hi*).

### counting sort

| input | type |
|---|---|
| xs | list of whole numbers |
| maximum | whole number |

Gives a list of whole numbers.

> Count values from 0 to the maximum k. Value 0 goes in the first slot. This takes O(n + k) time.

1. Let *size* be *maximum* + 1.
2. Let *counts* be *size* copies of 0.
3. For each *x* in *xs*:
   1. Let *slot* be *x* + 1.
   2. Increase item *slot* of *counts* by 1.
4. Let *result*, list of whole numbers, be [].
5. For *value* from 0 to *maximum*:
   1. Let *position* be *value* + 1.
   2. Repeat item *position* of *counts* times:
      1. Append *value* to *result*.
6. Return *result*.

## Main

1. Let *data* be [29, 10, 14, 37, 13, 5, 88, 14, 1].
2. Print "input:         ", *data*.
3. Print "bubble sort:   ", bubble sort(*data*).
4. Print "selection sort:", selection sort(*data*).
5. Print "insertion sort:", insertion sort(*data*).
6. Print "merge sort:    ", merge sort(*data*).
7. Let *working* be a copy of *data*.
8. Call quick sort(*working*, 1, the length of *data*).
9. Print "quick sort:    ", *working*.
10. Print "counting sort: ", counting sort(*data*, 88).
11. Print "built-in:      ", sorted(*data*).
12. Print "unchanged:     ", *data*.

## Output

Expected output

```text
input:          [29, 10, 14, 37, 13, 5, 88, 14, 1]
bubble sort:    [1, 5, 10, 13, 14, 14, 29, 37, 88]
selection sort: [1, 5, 10, 13, 14, 14, 29, 37, 88]
insertion sort: [1, 5, 10, 13, 14, 14, 29, 37, 88]
merge sort:     [1, 5, 10, 13, 14, 14, 29, 37, 88]
quick sort:     [1, 5, 10, 13, 14, 14, 29, 37, 88]
counting sort:  [1, 5, 10, 13, 14, 14, 29, 37, 88]
built-in:       [1, 5, 10, 13, 14, 14, 29, 37, 88]
unchanged:      [29, 10, 14, 37, 13, 5, 88, 14, 1]
```
