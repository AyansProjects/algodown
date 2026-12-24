---
project: float_printing
---

# Float printing

Every target prints a float with the fewest digits that read back as the same number, as Python's `repr` does.
Next to a power of two the gap below a float is half the gap above it, so the correctly rounded digits can miss
the number while their neighbour one unit away reads back: `2 ^ -24` prints as `5.960464477539063e-08`, not
`5.9604644775390625e-08`. The parser fuzzer's sanitizer run found the off-by-one in the compiler's version
of this rule; a check against CPython then showed that half of the targets' runtimes lacked the rule.

## Functions

### halve

| input | type         |
|-------|--------------|
| x     | number       |
| times | whole number |

Gives a number.

1. Let *y* be *x*.
2. Repeat *times* times:
   1. Set *y* to *y* / 2.0.
3. Return *y*.

## Main

1. Print halve(1.0, 24), halve(1.0, 44), halve(1.0, 97), halve(1.0, 140).
2. Print 6.189700196426902e+26, 5.316911983139664e+36, 6.386688990511104e+293, 7.120236347223045e-307.
3. Let *small* be halve(1.0, 24).
4. Print [*small*, 1.0 / 17592186044416.0], "{*small*}", *small* as text.
5. Print 1e16, 1e-05, 0.0001, 123456789012345680.0, 0.1 + 0.7, 2.0 / 3.0.
6. Print 5e-324, 2.2250738585072014e-308, 1.7976931348623157e+308.

## Output

```text
5.960464477539063e-08 5.684341886080802e-14 6.310887241768095e-30 7.174648137343064e-43
6.189700196426902e+26 5.316911983139664e+36 6.386688990511104e+293 7.120236347223045e-307
[5.960464477539063e-08, 5.684341886080802e-14] 5.960464477539063e-08 5.960464477539063e-08
1e+16 1e-05 0.0001 1.2345678901234568e+17 0.7999999999999999 0.6666666666666666
5e-324 2.2250738585072014e-308 1.7976931348623157e+308
```
