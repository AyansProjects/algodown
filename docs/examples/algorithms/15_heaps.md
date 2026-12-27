---
project: heaps
---

# Heaps and priority queues

A binary min-heap keeps the smallest item at the top. It lives in a plain list: the children of index `i` are
at `2i + 1` and `2i + 2`. Adding and removing take `O(log n)`, because an item only moves along one path.

## Class: MinHeap

| field | type      | default |
|-------|-----------|---------|
| items | list[int] | []      |

```algodown
def push(self, x: int) -> None:
    self.items.append(x)
    i = len(self.items) - 1
    while i > 0:
        parent = (i - 1) // 2
        if self.items[parent] <= self.items[i]:
            break
        self.swap(i, parent)
        i = parent

def pop(self) -> int:
    if len(self.items) == 0:
        raise Error("pop from an empty heap")
    top = self.items[0]
    last = self.items.pop()
    if len(self.items) > 0:
        self.items[0] = last
        self.sift_down(0)
    return top

def peek(self) -> int:
    return self.items[0]

def size(self) -> int:
    return len(self.items)

def sift_down(self, start: int) -> None:
    i = start
    n = len(self.items)
    while True:
        smallest = i
        for child in [2 * i + 1, 2 * i + 2]:
            if child < n and self.items[child] < self.items[smallest]:
                smallest = child
        if smallest == i:
            return
        self.swap(i, smallest)
        i = smallest

def swap(self, a: int, b: int) -> None:
    tmp = self.items[a]
    self.items[a] = self.items[b]
    self.items[b] = tmp
```

## Function: heap_sort

Push everything, pop everything: `O(n log n)`.

```algodown
def heap_sort(xs: list[int]) -> list[int]:
    heap = MinHeap()
    for x in xs:
        heap.push(x)
    return [heap.pop() for _ in range(len(xs))]
```

## Function: k_largest

The `k` largest items with a heap of size `k`: the smallest of the current top `k` sits on top, ready to be
replaced. `O(n log k)`, and it works on a stream too long to keep.

```algodown
def k_largest(xs: list[int], k: int) -> list[int]:
    heap = MinHeap()
    for x in xs:
        if heap.size() < k:
            heap.push(x)
        elif x > heap.peek():
            heap.pop()
            heap.push(x)
    out = [heap.pop() for _ in range(heap.size())]
    out.reverse()
    return out
```

## Function: running_median

The median of a stream after each new number, with two heaps: the lower half (stored negated, so the min-heap
acts as a max-heap) and the upper half, kept within one item of each other.

```algodown
def running_median(xs: list[int]) -> list[float]:
    lower = MinHeap()
    upper = MinHeap()
    out: list[float] = []
    for x in xs:
        if lower.size() == 0 or x <= -lower.peek():
            lower.push(-x)
        else:
            upper.push(x)
        if lower.size() > upper.size() + 1:
            upper.push(-lower.pop())
        elif upper.size() > lower.size():
            lower.push(-upper.pop())
        if lower.size() > upper.size():
            out.append(float(-lower.peek()))
        else:
            out.append((-lower.peek() + upper.peek()) / 2)
    return out
```

## Function: merge_sorted_lists

Merge several sorted lists: a heap holds the next item of each list, encoded as `value * 100 + list number`
so the heap of ints can say which list it came from.

```algodown
def merge_sorted_lists(lists: list[list[int]]) -> list[int]:
    heap = MinHeap()
    next_index = [0 for _ in lists]
    for k in range(len(lists)):
        if len(lists[k]) > 0:
            heap.push(lists[k][0] * 100 + k)
    out: list[int] = []
    while heap.size() > 0:
        code = heap.pop()
        k = code % 100
        out.append(code // 100)
        next_index[k] += 1
        if next_index[k] < len(lists[k]):
            heap.push(lists[k][next_index[k]] * 100 + k)
    return out
```

## Main

```algodown
heap = MinHeap()
for x in [5, 3, 8, 1, 9, 2]:
    heap.push(x)
print("heap list:", heap.items, "top:", heap.peek())
print("heap sort:", heap_sort([29, 10, 14, 37, 13, 5, 88, 14, 1]))
print("3 largest:", k_largest([7, 10, 4, 3, 20, 15, 11], 3))
print("running medians:", running_median([5, 15, 1, 3, 8, 7, 9, 10]))
print("merged:", merge_sorted_lists([[1, 4, 7], [2, 5, 8], [0, 3, 6, 9]]))
try:
    MinHeap().pop()
except Error as e:
    print("error:", e.message)
```

## Output

Expected output

```text
heap list: [1, 3, 2, 5, 9, 8] top: 1
heap sort: [1, 5, 10, 13, 14, 14, 29, 37, 88]
3 largest: [20, 15, 11]
running medians: [5.0, 10.0, 5.0, 4.0, 5.0, 6.0, 7.0, 7.5]
merged: [0, 1, 2, 3, 4, 5, 6, 7, 8, 9]
error: pop from an empty heap
```
