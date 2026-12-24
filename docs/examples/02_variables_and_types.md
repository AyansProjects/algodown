---
project: variables_and_types
---

# Variables and types

The first *Let* step gives a variable its value and type. When a value such
as an empty list leaves the type unclear, name the type in that step. A
variable keeps its type throughout the program.

| English type | Example | Fenced type |
|---|---|---|
| whole number | `42`, `-7` | `int` |
| number | `3.5`, `1e-3` | `float` |
| text | `"héllo"` | `str` |
| true or false | `true`, `false` | `bool` |
| text or nothing | `nothing` | `str \| None` |
| list of whole numbers | `[75, 82]` | `list[int]` |

Constants live in their own section and can be used anywhere.

## Constants

- `PI_APPROX: float = 3.14159`
- `GREETING: str = "Welcome"`

## Main

1. Let *count* be 3.
2. Let *price* be 2.5.
3. Let *total* be *count* × *price*.
4. Print *count*, *price*, *total*, ⌊7 / 2⌋, 7 mod 2, 2 ^ 8.
5. Let *name* be "Ada".
6. Let *message* be "{*GREETING*}, {*name*}! You owe {*total* to 2 decimal places}.".
7. Print *message*, the length of *name*, *name*.upper(), character 1 of *name*.
8. Let *is adult* be 36 ≥ 18.
9. Let *nickname*, text or nothing, be nothing.
10. If *nickname* is nothing:
    1. Set *nickname* to *name*.lower().
11. Print *is adult*, *nickname*.
12. Let *scores*, list of whole numbers, be [].
13. Append 90 to *scores*.
14. Extend *scores* with [75, 82].
15. Let *ages* be {"ada" ↦ 36, "alan" ↦ 41}.
16. Set the value for "grace" in *ages* to 85.
17. Let *tags* be {"math", "logic", "math"}.
18. Let *point* be (3, 4).
19. Let *x*, *y* be *point*.
20. Print *scores*, the value for "grace" in *ages*, the length of *tags*, sorted(*tags*), *x* + *y*.
21. Print "area of a circle of radius 2: {*PI_APPROX* × 2 × 2 to 3 decimal places}".

## Output

Expected output

```text
3 2.5 7.5 3 1 256
Welcome, Ada! You owe 7.50. 3 ADA A
True ada
[90, 75, 82] 85 2 ['logic', 'math'] 7
area of a circle of radius 2: 12.566
```
