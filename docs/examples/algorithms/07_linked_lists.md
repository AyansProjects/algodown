---
project: linked_lists
---

# Linked lists

Each node holds a value and a link to the next node. At the end the link
is *nothing*. Adding a new head takes one step. Reaching the fifth node
requires following four links. Check that a node exists before reading it.

## Class: Node

| field | type | default |
|---|---|---|
| value | whole number | |
| next | Node or nothing | None |

## Functions

### build chain

| input | type |
|---|---|
| xs | list of whole numbers |

Gives Node or nothing.

> Work backwards so the next link is always ready.

1. Let *head*, Node or nothing, be nothing.
2. For *i* from the length of *xs* down to 1:
   1. Set *head* to Node(item *i* of *xs*, *head*).
3. Return *head*.

### values

| input | type |
|---|---|
| head | Node or nothing |

Gives a list of whole numbers.

> Follow one link at a time and collect the values in order.

1. Let *result*, list of whole numbers, be [].
2. Let *node* be *head*.
3. While *node* is not nothing:
   1. Append the *value* of *node* to *result*.
   2. Set *node* to the *next* of *node*.
4. Return *result*.

### chain length

| input | type |
|---|---|
| head | Node or nothing |

Gives a whole number.

> Count the head and then count the rest recursively.

1. If *head* is nothing, return 0.
2. Return 1 + chain length(the *next* of *head*).

### reverse chain

| input | type |
|---|---|
| head | Node or nothing |

Gives Node or nothing.

> Save the next link before turning it around. One pass reverses the chain using constant extra space.

1. Let *previous*, Node or nothing, be nothing.
2. Let *node* be *head*.
3. While *node* is not nothing:
   1. Let *following* be the *next* of *node*.
   2. Set the *next* of *node* to *previous*.
   3. Set *previous* to *node*.
   4. Set *node* to *following*.
4. Return *previous*.

### middle

| input | type |
|---|---|
| head | Node or nothing |

Gives a whole number.

> Move one pointer twice as fast as the other. When the faster one finishes, the slower one is in the middle. For even lengths choose the earlier middle node.

1. If *head* is nothing, stop with the error "empty list".
2. Let *slow* be *head*.
3. Let *fast* be the *next* of *head*.
4. While *fast* is not nothing:
   1. Let *after* be the *next* of *fast*.
   2. If *after* is nothing, stop the loop.
   3. Set *fast* to the *next* of *after*.
   4. Let *following* be the *next* of *slow*.
   5. If *following* is not nothing, set *slow* to *following*.
5. Return the *value* of *slow*.

### remove all

| input | type |
|---|---|
| head | Node or nothing |
| wanted | whole number |

Gives Node or nothing.

> Clean the tail first. If the head also matches, the cleaned tail becomes the entire result.

1. If *head* is nothing, return nothing.
2. Let *rest* be remove all(the *next* of *head*, *wanted*).
3. If the *value* of *head* = *wanted*, return *rest*.
4. Set the *next* of *head* to *rest*.
5. Return *head*.

### merge sorted

| input | type |
|---|---|
| a | Node or nothing |
| b | Node or nothing |

Gives Node or nothing.

> Reuse the smaller head and attach the merged remainder to it. This changes the input chains.

1. If *a* is nothing, return *b*.
2. If *b* is nothing, return *a*.
3. If the *value* of *a* ≤ the *value* of *b*:
   1. Set the *next* of *a* to merge sorted(the *next* of *a*, *b*).
   2. Return *a*.
4. Set the *next* of *b* to merge sorted(*a*, the *next* of *b*).
5. Return *b*.

### kth from end

| input | type |
|---|---|
| head | Node or nothing |
| k | whole number |

Gives a whole number.

> Keep the pointers *k* nodes apart. When the front pointer reaches the end, the back pointer is on the desired node.

1. Let *front* be *head*.
2. Repeat *k* times:
   1. If *front* is nothing, stop with the error "the list is shorter than k".
   2. Set *front* to the *next* of *front*.
3. Let *back* be *head*.
4. While *front* is not nothing:
   1. Set *front* to the *next* of *front*.
   2. If *back* is not nothing, set *back* to the *next* of *back*.
5. If *back* is nothing, stop with the error "the list is shorter than k".
6. Return the *value* of *back*.

## Main

1. Let *numbers* be build chain([1, 2, 3, 4, 5]).
2. Print "list:", values(*numbers*), "length", chain length(*numbers*).
3. Print "middle:", middle(*numbers*).
4. Print "2nd from the end:", kth from end(*numbers*, 2).
5. Set *numbers* to reverse chain(*numbers*).
6. Print "reversed:", values(*numbers*).
7. Let *repeats* be build chain([3, 1, 3, 2, 3]).
8. Print "without 3:", values(remove all(*repeats*, 3)).
9. Let *left* be build chain([1, 4, 6, 9]).
10. Let *right* be build chain([2, 3, 7]).
11. Print "merged:", values(merge sorted(*left*, *right*)).
12. Try:
    1. Print kth from end(build chain([1, 2]), 5).
13. If that fails with error *e*:
    1. Print "error:", *e*.message.

## Output

Expected output

```text
list: [1, 2, 3, 4, 5] length 5
middle: 3
2nd from the end: 4
reversed: [5, 4, 3, 2, 1]
without 3: [1, 2]
merged: [1, 2, 3, 4, 6, 7, 9]
error: the list is shorter than k
```
