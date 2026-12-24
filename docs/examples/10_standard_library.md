---
project: standard_library
use: linalg
---

# The standard library

`use: linalg` in the front matter brings in the [vector and matrix module](../language.md#standard-library). Only the functions
the program calls go into the build. This
program fits a straight line to measurements by least squares: it solves the normal equations
`(AᵀA) c = Aᵀy`.

## Main

1. Let *xs* be [0.0, 1.0, 2.0, 3.0, 4.0].
2. Let *ys* be [1.1, 2.9, 5.2, 6.8, 9.1].
3. Let *design* be the list of [1.0, *x*] for each *x* in *xs*.
4. Let *transposed* be transpose(*design*).
5. Let *coefficients* be solve(matmul(*transposed*, *design*), matvec(*transposed*, *ys*)).
6. Let *intercept* be item 1 of *coefficients*.
7. Let *slope* be item 2 of *coefficients*.
8. Print "y = {*intercept* to 3 decimal places} + {*slope* to 3 decimal places} x".
9. Let *fitted* be matvec(*design*, *coefficients*).
10. Let *residuals* be vsub(*ys*, *fitted*).
11. Print "residual norm {norm(*residuals*) to 4 decimal places}, mean of y {mean(*ys*) to 2 decimal places}".
12. Print linspace(0.0, 1.0, 5).

## Output

Expected output

```text
y = 1.040 + 1.990 x
residual norm 0.3271, mean of y 5.02
[0.0, 0.25, 0.5, 0.75, 1.0]
```
