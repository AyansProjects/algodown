---
project: searching
algodown: 0.2
---

# Binary search

Return a one-based position in a sorted list, or zero when absent.
Each iteration discards at least half the remaining search interval.

## Functions

```algodown
def locate(values: list[int], key: int) -> int:
    low = 0
    high = len(values)
    while low < high:
        mid = (low + high) // 2
        if values[mid] < key:
            low = mid + 1
        else:
            high = mid
    if low < len(values) and values[low] == key:
        return low + 1
    return 0

def first(values: list[int]) -> int:
    if len(values) == 0:
        raise Error("empty input")
    return values[0]

def sample(key: int) -> int:
    return locate([1, 2, 2, 5], key)
```

## Tests: sample

| key | expected |
|---|---|
| 1 | 1 |
| 2 | 2 |
| 4 | 0 |
| 5 | 4 |

## Test: Empty input

1. Check that first([]) raises "empty input".
