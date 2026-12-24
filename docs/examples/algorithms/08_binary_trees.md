---
project: binary_trees
---

# Binary trees

Each key is larger than every key to its left and smaller than every key
to its right. A lookup follows one path from the root, taking O(log n)
comparisons in a balanced tree. In the example, look for 45 by visiting
50, then 30, then 40 and finally 45.

```text
             50
           /    \
         30      70
        /  \    /  \
      20   40  60   80
          /  \   \
         35  45   65
```

A child can be *nothing*. Give the child a name before checking it so the
compiler knows which value you are about to follow.

## Class: Tree

| field | type | default |
|---|---|---|
| key | whole number | |
| left | Tree or nothing | None |
| right | Tree or nothing | None |

## Functions

### insert

| input | type |
|---|---|
| node | Tree or nothing |
| key | whole number |

Gives Tree.

> Follow the comparison until an empty spot appears. An existing key needs no change.

1. If *node* is nothing, return Tree(*key*).
2. If *key* < the *key* of *node*:
   1. Set the *left* of *node* to insert(the *left* of *node*, *key*).
3. Otherwise, if *key* > the *key* of *node*:
   1. Set the *right* of *node* to insert(the *right* of *node*, *key*).
4. Return *node*.

### contains

| input | type |
|---|---|
| node | Tree or nothing |
| key | whole number |

Gives true or false.

> Rule out an entire subtree at each step.

1. Let *current* be *node*.
2. While *current* is not nothing:
   1. If *key* = the *key* of *current*, return true.
   2. Set *current* to *current*.left if *key* < *current*.key, otherwise *current*.right.
3. Return false.

### inorder

| input | type |
|---|---|
| node | Tree or nothing |
| result | list of whole numbers |

Gives nothing.

Changes *result*.

> Visit the key between the two subtrees to get sorted order.

1. If *node* is nothing, return.
2. Call inorder(the *left* of *node*, *result*).
3. Append the *key* of *node* to *result*.
4. Call inorder(the *right* of *node*, *result*).

### preorder

| input | type |
|---|---|
| node | Tree or nothing |
| result | list of whole numbers |

Gives nothing.

Changes *result*.

> Visit the parent before its children, as when copying a tree.

1. If *node* is nothing, return.
2. Append the *key* of *node* to *result*.
3. Call preorder(the *left* of *node*, *result*).
4. Call preorder(the *right* of *node*, *result*).

### postorder

| input | type |
|---|---|
| node | Tree or nothing |
| result | list of whole numbers |

Gives nothing.

Changes *result*.

> Visit the children before the parent, as when deleting a tree.

1. If *node* is nothing, return.
2. Call postorder(the *left* of *node*, *result*).
3. Call postorder(the *right* of *node*, *result*).
4. Append the *key* of *node* to *result*.

### level order

| input | type |
|---|---|
| root | Tree or nothing |

Gives a list of lists of whole numbers.

> Visit one level at a time. Its children form the next level.

1. Let *levels*, list of lists of whole numbers, be [].
2. If *root* is nothing, return *levels*.
3. Let *current*, list of Tree, be [*root*].
4. While the length of *current* > 0:
   1. Let *keys*, list of whole numbers, be [].
   2. Let *below*, list of Tree, be [].
   3. For each *node* in *current*:
      1. Append the *key* of *node* to *keys*.
      2. Let *left* be the *left* of *node*.
      3. If *left* is not nothing, append *left* to *below*.
      4. Let *right* be the *right* of *node*.
      5. If *right* is not nothing, append *right* to *below*.
   4. Append a copy of *keys* to *levels*.
   5. Set *current* to a copy of *below*.
5. Return *levels*.

### height

| input | type |
|---|---|
| node | Tree or nothing |

Gives a whole number.

> Count the nodes on the longest path from the root to a leaf.

1. If *node* is nothing, return 0.
2. Return 1 + max(height(the *left* of *node*), height(the *right* of *node*)).

### minimum

| input | type |
|---|---|
| node | Tree |

Gives a whole number.

> Keep going left until no smaller key remains.

1. Let *current* be *node*.
2. Let *left* be the *left* of *node*.
3. While *left* is not nothing:
   1. Set *current* to *left*.
   2. Set *left* to the *left* of *left*.
4. Return the *key* of *current*.

### count leaves

| input | type |
|---|---|
| node | Tree or nothing |

Gives a whole number.

> A leaf has no children.

1. If *node* is nothing, return 0.
2. If *node*.left is nothing and *node*.right is nothing, return 1.
3. Return count leaves(*node*.left) + count leaves(*node*.right).

### is search tree

| input | type |
|---|---|
| node | Tree or nothing |
| low | whole number |
| high | whole number |

Gives true or false.

> Keep the bounds set by every ancestor. In the last example, 6 is smaller than its parent 15 but violates the lower bound of 10.

1. If *node* is nothing, return true.
2. Let *key* be the *key* of *node*.
3. If *key* ≤ *low* or *key* ≥ *high*, return false.
4. Return is search tree(*node*.left, *low*, *key*) and is search tree(*node*.right, *key*, *high*).

### lowest common ancestor

| input | type |
|---|---|
| root | Tree |
| a | whole number |
| b | whole number |

Gives a whole number.

> Given two keys in the tree, follow their shared path until they split or one key is reached.

1. Let *current* be *root*.
2. While true:
   1. Let *left* be the *left* of *current*.
   2. Let *right* be the *right* of *current*.
   3. Let *key* be the *key* of *current*.
   4. If *a* < *key* and *b* < *key* and *left* is not nothing:
      1. Set *current* to *left*.
   5. Otherwise, if *a* > *key* and *b* > *key* and *right* is not nothing:
      1. Set *current* to *right*.
   6. Otherwise:
      1. Return *key*.

## Main

1. Let *root*, Tree or nothing, be nothing.
2. For each *key* in [50, 30, 70, 20, 40, 60, 80, 35, 45, 65]:
   1. Set *root* to insert(*root*, *key*).
3. If *root* is not nothing:
   1. Let *order*, list of whole numbers, be [].
   2. Call inorder(*root*, *order*).
   3. Print "in order:   ", *order*.
   4. Clear *order*.
   5. Call preorder(*root*, *order*).
   6. Print "pre order:  ", *order*.
   7. Clear *order*.
   8. Call postorder(*root*, *order*).
   9. Print "post order: ", *order*.
   10. Print "by level:   ", level order(*root*).
   11. Print "height", height(*root*), "leaves", count leaves(*root*), "minimum", minimum(*root*).
   12. Print "contains 45?", contains(*root*, 45), " contains 55?", contains(*root*, 55).
   13. Print "is a search tree?", is search tree(*root*, -1000000, 1000000).
   14. Print "common ancestor of 35 and 45:", lowest common ancestor(*root*, 35, 45).
   15. Print "common ancestor of 20 and 45:", lowest common ancestor(*root*, 20, 45).
   16. Print "common ancestor of 35 and 65:", lowest common ancestor(*root*, 35, 65).
   17. Let *bad* be Tree(10, Tree(5), Tree(15, Tree(6), Tree(20))).
   18. Print "is the bad tree a search tree?", is search tree(*bad*, -1000000, 1000000).

## Output

Expected output

```text
in order:    [20, 30, 35, 40, 45, 50, 60, 65, 70, 80]
pre order:   [50, 30, 20, 40, 35, 45, 70, 60, 65, 80]
post order:  [20, 35, 45, 40, 30, 65, 60, 80, 70, 50]
by level:    [[50], [30, 70], [20, 40, 60, 80], [35, 45, 65]]
height 4 leaves 5 minimum 20
contains 45? True  contains 55? False
is a search tree? True
common ancestor of 35 and 45: 40
common ancestor of 20 and 45: 30
common ancestor of 35 and 65: 50
is the bad tree a search tree? False
```
