---
project: expressions
---

## Data: pairs

- source: `pairs.csv`

| column | type |
|---|---|
| a | number |
| b | number |

- add `nearest` = `round(a, 0)`
- add `hundreds` = `round(a * 1000 + 50, -2)`
- add `cents` = `round(b, 2)`
- add `ratio` = `a / b`
- add `remainder` = `a % b`
- add `bounded` = `clip(a, -1, 1)`
- add `score` = `abs(a) + b ** 2`
- add `between` = `0 < a < 5`
- add `either` = `a > 1 or b > 1`
- add `both` = `a > 1 and b > 1`
- add `selected` = `if_else(a > 1, a, b)`
- add `missing` = `is_null(a)`
- add `equal` = `not (a != b)`
