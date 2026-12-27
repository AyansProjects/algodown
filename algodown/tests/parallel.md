---
project: parallel
---

## Functions

```algodown
def sum_squares(stop: int, workers: int) -> int:
    total = 11
    scale = 3
    for i in parallel_range(1, stop, threads=workers):
        total += scale * i * i
    return total
```

## Main

```algodown
print(sum_squares(10001, 3))
print(sum_squares(10001, 1))

descending = 10
for i in parallel_range(9, -1, -2):
    descending += i
print(descending)

empty = 15
for i in parallel_range(4, 4, threads=2):
    empty += i
print(empty)

edge = 0
for i in parallel_range(9223372036854775807, -9223372036854775808, -9223372036854775808):
    edge += i
print(edge)

wrapped = 9223372036854775807
for i in parallel_range(2, threads=2):
    wrapped += 1
print(wrapped)
```
