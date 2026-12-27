---
project: linked_structures
---

Linked lists and trees of objects, the loops and recursion that walk them, and other code from classic
algorithms that once failed to compile or ran differently in some language.

## Constants

- INFINITY: int = 1000000000
- NULL: str = "null"

## Class: Node

A node of a linked list. This description has
more than one line, which every language must keep as a comment.

| field | type         | default |
|-------|--------------|---------|
| value | int          |         |
| next  | Node \| None | None    |

## Class: Tree

| field | type         | default |
|-------|--------------|---------|
| key   | int          |         |
| left  | Tree \| None | None    |
| right | Tree \| None | None    |

## Class: Stack

| field | type      | default |
|-------|-----------|---------|
| items | list[int] | []      |

```algodown
def push(self, x: int) -> None:
    self.items.append(x)

def pop(self) -> int:
    if len(self.items) == 0:
        raise Error("empty")
    return self.items.pop()
```

## Functions

```algodown
def walk(head: Node | None) -> list[int]:
    out: list[int] = []
    node = head
    while node is not None:
        out.append(node.value)
        node = node.next
    return out

def insert(node: Tree | None, key: int) -> Tree:
    if node is None:
        return Tree(key)
    if key < node.key:
        node.left = insert(node.left, key)
    else:
        node.right = insert(node.right, key)
    return node

def keys(node: Tree | None, out: Mut[list[int]]) -> None:
    if node is None:
        return
    keys(node.left, out)
    out.append(node.key)
    keys(node.right, out)

def split(xs: list[int]) -> tuple[list[int], dict[int, bool]]:
    small: list[int] = []
    seen: dict[int, bool] = {}
    for x in xs:
        if x < 5:
            small.append(x)
        seen[x] = True
    return small, seen

def pairs(n: int) -> list[list[int]]:
    return [[i, i * i] for i in range(n)]

def sieve(n: int) -> list[bool]:
    prime = [True for _ in range(n + 1)]
    prime[0] = False
    prime[1] = False
    for p in range(2, n + 1):
        if prime[p]:
            for m in range(p * p, n + 1, p):
                prime[m] = False
    return prime

def next_greater(xs: list[int]) -> list[int]:
    out = [-1 for _ in xs]
    waiting = Stack()
    for i in range(len(xs)):
        while len(waiting.items) > 0 and xs[waiting.items[-1]] < xs[i]:
            out[waiting.pop()] = xs[i]
        waiting.push(i)
    return out
```

## Main

```algodown
head: Node | None = None
for v in [3, 2, 1]:
    head = Node(v, head)
print(walk(head))
root: Tree | None = None
for k in [5, 2, 8, 1, 9, 3]:
    root = insert(root, k)
found: list[int] = []
keys(root, found)
print(found)
small, seen = split([7, 1, 9, 3])
print(small, seen)
print(pairs(3)[2], [str(n) for n in [10, 20]])
primes = sieve(20)
print([i for i in range(21) if primes[i]])
print(next_greater([4, 5, 2, 25, 7, 8]))
width = 3
dist = {0: 0}
for r in range(2):
    if r * width + 1 not in dist:
        dist[r * width + 1] = r
print(dist, INFINITY, NULL)
total = 0
for step in range(3):
    total += step
    print([total + y for y in [10, 20] if y != step * 10])
```
