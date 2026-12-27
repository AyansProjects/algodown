---
project: fuzz_findings
---

# Cases the differential fuzzer found

Each step below once failed to build, or printed something other than Python, in at least one language. The
differential fuzzer (`algodown/tests/fuzz/differential.sh`) found them by running generated programs on every
target and comparing the output with CPython's.

## Functions

### tally

How many entries *counts* has, counted with a loop that uses neither the key nor the value (Go rejected the
unused names).

| input  | type                            |
|--------|---------------------------------|
| counts | table from text to whole number |

Gives a whole number.

1. Let *seen* be 0.
2. For each *key*, *value* in *counts*.items():
   1. Increase *seen* by 1.
3. Return *seen*.

### trace

| input | type         |
|-------|--------------|
| value | whole number |

Gives a whole number.

1. Print "tick", *value*.
2. Return *value*.

## Main

1. Let *padded* be "  both ends \t".
2. Print "[" + *padded*.lstrip() + "]", "[" + *padded*.rstrip() + "]".
3. Print tally({"a" ↦ 1, "b" ↦ 2, "c" ↦ 3}).
4. Print abs(-11), abs(-2.5), abs(7) + 1.
5. Print the list of 0 for each *item* in [4, 5, 6].
6. Let *x* be 1.25.
7. Print int(round(*x*, 1) × 2.0), int(round(*x*, 1) × *x*), int((round(1.25, 1) × 0.001)) mod 1000.
8. Let *small* be -3.
9. Print float((*small* mod 7) + 1), min(*small*, -8), max(-8, *small*).
10. Print 0.2 < 0.1, 1 < 2, 2.5 >= 2.5.
11. Print ("" is in "жук"), ("" is in ""), ("ж" is in "жук"), ("x" is in "жук"), ("" is not in "ab").
12. Print 9.5, "pad", -14, 3 × -5, *small*.
13. Print (-0.3 + 0.5) - (-0.001 + -0.2), -max(18, -2).
14. Let *scores*, table from text to whole number, be {"b" ↦ 12 - 14}.
15. Print *scores*.get("b", 0), *scores*.get("missing", 2).
16. Print trace(9) mod (trace(4) + 1).
17. Let *offset* be 0.
18. While *offset* < 3:
   1. Print (4 is in (the list of *item* + *offset* for each *item* in [1, 2])).
   2. Increase *offset* by 1.
19. Print (trace(2) is in [trace(1), trace(2)]).
