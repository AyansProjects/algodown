---
project: search_tests
algodown: 0.2
tests_for: search.md
---

# Search invariants

## Test: Sorting preserves membership

```algodown
values = sorted([5, 1, 2, 2])
for key in values:
    pos = locate(values, key)
    assert pos > 0
    assert values[pos - 1] == key
assert locate([], 1) == 0
```
