---
project: nested_lists
---

## Main

```algodown
m = {"k": [1, 2], "j": [9]}
m["j"].append(5)
extra = [3, 4]
m["k"].extend(extra)
m["k"].insert(0, 0)
m["k"].remove(3)
last = m["k"].pop()
first = m["j"].pop(0)
m["j"].reverse()
grid = [[3, 1], [2]]
grid[0].append(7)
grid[1].insert(0, 8)
g = grid[0].pop(0)
grid[0].sort()
grid[1].clear()
print(m, last, first, grid, g, m["k"].index(2), grid[0].count(7))
```
